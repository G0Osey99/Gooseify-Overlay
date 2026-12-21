#include "game/game.h"

#include <jni.h>

#include <atomic>
#include <cstdio>
#include <deque>
#include <mutex>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <iterator>
#include <map>
#include <regex>
#include <unordered_map>
#include <unordered_set>

#include <windows.h>

#include "config.h"
#include "game/autoplay.h"
#include "game/chat.h"
#include "game/jvm.h"
#include "game/mappings.h"
#include "notify.h"
#include "stats/hypixel.h"
#include "stats/session.h"
#include "util/crash.h"
#include "util/log.h"

namespace goose::game {

namespace {
using namespace map;

// Resolved handles. Classes are global refs; IDs stay valid while the class is loaded.
jclass g_cls[ClsCount]{};
jmethodID g_meth[MethCount]{};
jfieldID g_fld[FldCount]{};
jclass g_list = nullptr;
jmethodID g_listSize = nullptr, g_listGet = nullptr, g_listRemove = nullptr;
jmethodID g_collToArray = nullptr;
bool g_resolved = false;
std::atomic<bool> g_chatReadable{false};

jobject g_mc = nullptr;          // global ref to the Minecraft singleton
jobject g_menuScreen = nullptr;  // global ref to the screen we opened for the menu, if any
int g_framebuffer = -1;

// Chat polling state: newest line counter we've handled, and the lines at that counter.
bool g_chatPrimed = false;
int g_lastCounter = -1;
std::vector<jobject> g_seenAtLast;

std::mutex g_queueMu;
std::deque<std::string> g_printQueue;
std::deque<std::string> g_sendQueue;  // lines to send as the player (guarded by g_queueMu)
ULONGLONG g_lastSend = 0;
std::atomic<int> g_screenRequest{0};  // 0 none, 1 open, 2 close

// Every JNI call into the game must leave no exception pending, or it would surface in game code.
bool Failed(JNIEnv* env) {
    if (!env->ExceptionCheck()) return false;
    env->ExceptionClear();
    return true;
}

bool Has(Meth m) { return g_meth[m] != nullptr; }
std::string JavaString(JNIEnv* env, jstring s);  // defined below
bool Has(Fld f) { return g_fld[f] != nullptr; }

// A descriptor written with MCP class names, rewritten with Notch names for vanilla.
// "Lnet/minecraft/client/Minecraft;" becomes "Lave;"; java and authlib classes stay as they are.
std::string NotchDesc(const char* desc) {
    std::string out;
    for (const char* p = desc; *p;) {
        if (*p != 'L') {
            out += *p++;
            continue;
        }
        const char* end = std::strchr(p, ';');
        if (!end) return desc;
        const std::string cls(p + 1, end);
        std::string renamed = cls;
        for (const auto& r : kNotchDescClasses)
            if (cls == r.mcp) renamed = r.notch;
        out += 'L' + renamed + ';';
        p = end + 1;
    }
    return out;
}

void Resolve(JNIEnv* env) {
    g_resolved = true;
    const jvm::Naming naming = jvm::Probe().naming;
    const bool srg = naming == jvm::Naming::McpSrg;
    const bool notch = naming == jvm::Naming::Notch;
    if (naming != jvm::Naming::Mcp && !srg && !notch) {
        GLOG("game layer: naming scheme '%s' has no mapping table yet", jvm::Name(naming));
        return;
    }
    auto memberName = [&](const MemberName& m) { return notch ? m.notch : srg ? m.srg : m.mcp; };
    auto memberDesc = [&](const MemberName& m) { return notch ? NotchDesc(m.desc) : std::string(m.desc); };

    for (int i = 0; i < ClsCount; ++i) {
        if (jclass c = jvm::LoadGameClass(env, notch ? kClasses[i].notch : kClasses[i].mcp)) {
            g_cls[i] = static_cast<jclass>(env->NewGlobalRef(c));
            env->DeleteLocalRef(c);
        }
    }
    for (int i = 0; i < MethCount; ++i) {
        const auto& m = kMethods[i];
        if (!g_cls[m.owner]) continue;
        const std::string desc = memberDesc(m);
        g_meth[i] = m.isStatic ? env->GetStaticMethodID(g_cls[m.owner], memberName(m), desc.c_str())
                               : env->GetMethodID(g_cls[m.owner], memberName(m), desc.c_str());
        if (Failed(env)) g_meth[i] = nullptr;
    }
    for (int i = 0; i < FldCount; ++i) {
        const auto& f = kFields[i];
        if (!g_cls[f.owner]) continue;
        g_fld[i] = env->GetFieldID(g_cls[f.owner], memberName(f), memberDesc(f).c_str());
        if (Failed(env)) g_fld[i] = nullptr;
    }

    jclass list = env->FindClass("java/util/List");
    g_list = static_cast<jclass>(env->NewGlobalRef(list));
    g_listSize = env->GetMethodID(list, "size", "()I");
    g_listGet = env->GetMethodID(list, "get", "(I)Ljava/lang/Object;");
    g_listRemove = env->GetMethodID(list, "remove", "(Ljava/lang/Object;)Z");
    if (Failed(env)) g_listRemove = nullptr;
    env->DeleteLocalRef(list);
    jclass coll = env->FindClass("java/util/Collection");
    g_collToArray = env->GetMethodID(coll, "toArray", "()[Ljava/lang/Object;");
    env->DeleteLocalRef(coll);

    int ok = 0, total = ClsCount + MethCount + FldCount;
    for (auto c : g_cls) ok += c != nullptr;
    for (auto m : g_meth) ok += m != nullptr;
    for (auto f : g_fld) ok += f != nullptr;
    GLOG("game layer: %d/%d mappings resolved (%s names)", ok, total, notch ? "Notch" : srg ? "SRG" : "MCP");
    for (int i = 0; i < MethCount; ++i) if (!g_meth[i]) GLOG("  missing %s", kMethods[i].label);
    for (int i = 0; i < FldCount; ++i) if (!g_fld[i]) GLOG("  missing %s", kFields[i].label);

    if (Has(getMinecraft)) {
        jobject mc = env->CallStaticObjectMethod(g_cls[Minecraft], g_meth[getMinecraft]);
        if (!Failed(env) && mc) g_mc = env->NewGlobalRef(mc);
    }

    if (g_mc && Has(getSession) && Has(getUsername)) {
        jobject session = env->CallObjectMethod(g_mc, g_meth[getSession]);
        if (!Failed(env) && session) {
            auto name = static_cast<jstring>(env->CallObjectMethod(session, g_meth[getUsername]));
            if (!Failed(env) && name) session::SetSelf(JavaString(env, name));
        }
    }

    g_chatReadable = g_mc && Has(ingameGUI) && Has(getChatGUI) && Has(chatLines) && Has(getChatComponent) &&
                     Has(getUpdatedCounter) && Has(getUnformattedText);
    if (g_chatReadable) chat::SetSource(chat::Source::Game);
}

std::string JavaString(JNIEnv* env, jstring s) {
    if (!s) return {};
    const char* utf = env->GetStringUTFChars(s, nullptr);  // modified UTF-8; same as UTF-8 for chat text
    std::string out = utf ? utf : "";
    if (utf) env->ReleaseStringUTFChars(s, utf);
    return out;
}

// Hypixel's hub NPCs are fake players with version-2 UUIDs; real accounts are version 4. Only
// trusted in hubs: in pregame and games, made-up profiles (scrambled names, maybe nicks) belong
// to real players, and hiding those would hide exactly the ones worth seeing.
bool IsNpcProfile(JNIEnv* env, jobject profile) {
    if (chat::CurrentPlace() != chat::Place::Hub) return false;
    if (!profile || !Has(profileId) || !Has(uuidVersion)) return false;
    jobject id = env->CallObjectMethod(profile, g_meth[profileId]);
    if (Failed(env) || !id) return false;
    const int version = env->CallIntMethod(id, g_meth[uuidVersion]);
    env->DeleteLocalRef(id);
    return !Failed(env) && version == 2;
}

jobject ChatGui(JNIEnv* env) {
    jobject gui = env->GetObjectField(g_mc, g_fld[ingameGUI]);
    if (Failed(env) || !gui) return nullptr;
    jobject chatGui = env->CallObjectMethod(gui, g_meth[getChatGUI]);
    return Failed(env) ? nullptr : chatGui;
}

bool SeenAtLast(JNIEnv* env, jobject line) {
    for (jobject seen : g_seenAtLast)
        if (env->IsSameObject(seen, line)) return true;
    return false;
}

// New chat lines are inserted at index 0 of GuiNewChat.chatLines, each stamped with the HUD tick
// it arrived on. We walk from the newest line until we reach ones we've already handled.
const char* FkdrColor(double v);  // defined with the tab list code

// ---- Chat tags ---------------------------------------------------------------------------
// Player chat lines get a coloured [FKDR] (or [NICK]) in front. Lines from players we haven't
// looked up yet wait here until their stats arrive.
struct PendingTag {
    jobject line;  // global ref to the ChatLine
    std::string name;
    ULONGLONG expires;
};
std::vector<PendingTag> g_pendingTags;
ULONGLONG g_lastTagPass = 0;
constexpr ULONGLONG kTagWaitMs = 20'000;
constexpr size_t kMaxPendingTags = 100;

bool TagsSupported() {
    return g_fld[lineString] && g_fld[scrollPos] && Has(refreshChat) && Has(appendSibling) &&
           Has(newChatComponentText) && Has(getChatComponent);
}

// The sender of a player chat line, or "" for anything else.
// Covers "[150✫] [MVP+] Name: hi", "Party > [VIP] Name: hi", "Guild > Name [TAG]: hi", "From [MVP+] Name: hi".
std::string ChatSender(const std::string& plain) {
    static const std::regex re(
        R"(^(?:(?:Party|Guild|Officer) > |From |To )?((?:\[[^\]]+\] )*)([A-Za-z0-9_]{1,16})(?: \[[^\]]+\])?: )");
    std::smatch m;
    if (!std::regex_search(plain, m, re)) return {};
    if (m[1].str().find("[NPC]") != std::string::npos) return {};
    // Server lines shaped like chat ("ONLINE: a, b" from /who, "Tip: ...").
    static const std::unordered_set<std::string> kServerWords = {"ONLINE", "Tip", "TIP", "Note", "NOTE", "Warning",
                                                                 "WARNING", "Hint", "Reminder", "Objective"};
    if (m[1].length() == 0 && kServerWords.count(m[2].str())) return {};
    return m[2].str();
}

void ConsiderForTag(JNIEnv* env, jobject line, const std::string& text) {
    if (!Cfg().chatTags || !TagsSupported() || g_pendingTags.size() >= kMaxPendingTags) return;
    const std::string name = ChatSender(chat::StripColors(text));
    if (name.empty()) return;
    stats::Request(name);
    g_pendingTags.push_back({env->NewGlobalRef(line), name, GetTickCount64() + kTagWaitMs});
}

std::string ChatTag(const stats::BedwarsStats& s) {
    const std::string dark = "\xC2\xA7" "8";
    if (s.state == stats::State::Nicked) return dark + "[" + "\xC2\xA7" "c" "NICK" + dark + "] " + "\xC2\xA7" "r";
    char fkdr[32];
    snprintf(fkdr, sizeof fkdr, "%.2f", s.Fkdr());
    return dark + "[" + FkdrColor(s.Fkdr()) + fkdr + dark + "] " + "\xC2\xA7" "r";
}

void DropTag(JNIEnv* env, PendingTag& p) {
    env->DeleteGlobalRef(p.line);
    p.line = nullptr;
}

void ApplyTags(JNIEnv* env) {
    if (g_pendingTags.empty()) return;
    const ULONGLONG now = GetTickCount64();
    if (now - g_lastTagPass < 250) return;
    g_lastTagPass = now;

    jobject chatGui = ChatGui(env);
    if (!chatGui) return;
    // Re-wrapping chat jumps it back to the bottom, so wait while you're scrolled up.
    const jint scroll = env->GetIntField(chatGui, g_fld[scrollPos]);
    if (Failed(env)) return;
    const bool canApply = scroll == 0;

    std::vector<std::string> names;
    for (const auto& p : g_pendingTags) names.push_back(p.name);
    const auto snaps = stats::Snapshot(names);

    int applied = 0;
    for (size_t i = 0; i < g_pendingTags.size(); ++i) {
        auto& p = g_pendingTags[i];
        const auto& s = snaps[i];
        const bool ready = s.state == stats::State::Ok || s.state == stats::State::Nicked;
        if (!ready) {
            if (s.state == stats::State::Error || s.state == stats::State::NoKey || now > p.expires) DropTag(env, p);
            continue;
        }
        if (!canApply) {
            if (now > p.expires + 60'000) DropTag(env, p);  // scrolled up for over a minute: give up
            continue;
        }
        jobject original = env->GetObjectField(p.line, g_fld[lineString]);
        if (!Failed(env) && original) {
            jstring jtag = env->NewStringUTF(ChatTag(s).c_str());
            jobject tagged = env->NewObject(g_cls[ChatComponentText], g_meth[newChatComponentText], jtag);
            if (!Failed(env) && tagged) {
                env->CallObjectMethod(tagged, g_meth[appendSibling], original);  // returns itself
                if (!Failed(env)) {
                    env->SetObjectField(p.line, g_fld[lineString], tagged);
                    if (!Failed(env)) ++applied;
                }
                env->DeleteLocalRef(tagged);
            }
            env->DeleteLocalRef(jtag);
        }
        if (original) env->DeleteLocalRef(original);
        DropTag(env, p);
    }
    std::erase_if(g_pendingTags, [](const PendingTag& p) { return !p.line; });

    if (applied) {
        env->CallVoidMethod(chatGui, g_meth[refreshChat]);  // re-wrap the lines we changed
        Failed(env);
    }
}

void ClearPendingTags(JNIEnv* env) {
    for (auto& p : g_pendingTags) DropTag(env, p);
    g_pendingTags.clear();
}

void PollChat(JNIEnv* env) {
    jobject chatGui = ChatGui(env);
    if (!chatGui) return;
    jobject lines = env->GetObjectField(chatGui, g_fld[chatLines]);
    if (Failed(env) || !lines) return;
    const int n = env->CallIntMethod(lines, g_listSize);
    if (Failed(env) || n <= 0) return;

    std::vector<std::pair<std::string, int>> fresh;  // (text, tick), newest first
    std::vector<jobject> hide;                       // global refs: answers to Gooseify's own /locraw
    int newest = -1;
    for (int i = 0; i < n; ++i) {
        jobject line = env->CallObjectMethod(lines, g_listGet, i);
        if (Failed(env) || !line) break;
        const int counter = env->CallIntMethod(line, g_meth[getUpdatedCounter]);
        if (Failed(env)) break;
        if (i == 0) newest = counter;
        if (counter < g_lastCounter || (counter == g_lastCounter && SeenAtLast(env, line))) {
            env->DeleteLocalRef(line);
            break;
        }
        if (g_chatPrimed) {
            jobject comp = env->CallObjectMethod(line, g_meth[getChatComponent]);
            if (!Failed(env) && comp) {
                auto text = static_cast<jstring>(env->CallObjectMethod(comp, g_meth[getUnformattedText]));
                if (!Failed(env)) {
                    std::string s = JavaString(env, text);
                    if (g_listRemove && autoplay::OnLocraw(chat::StripColors(s))) {
                        hide.push_back(env->NewGlobalRef(line));  // Gooseify asked; you didn't
                    } else {
                        fresh.emplace_back(std::move(s), counter);
                        // A tagging failure must never stop chat from being read (/who, kills, game end).
                        crash::Guard("chat tags", [&] { ConsiderForTag(env, line, fresh.back().first); });
                    }
                }
                if (text) env->DeleteLocalRef(text);
                env->DeleteLocalRef(comp);
            }
        }
        env->DeleteLocalRef(line);
    }

    if (newest >= 0 && (newest != g_lastCounter || !fresh.empty() || !g_chatPrimed)) {
        // Remember every line stamped with the newest counter, so we don't handle them twice.
        for (jobject r : g_seenAtLast) env->DeleteGlobalRef(r);
        g_seenAtLast.clear();
        for (int i = 0; i < n; ++i) {
            jobject line = env->CallObjectMethod(lines, g_listGet, i);
            if (Failed(env) || !line) break;
            const int counter = env->CallIntMethod(line, g_meth[getUpdatedCounter]);
            if (Failed(env) || counter != newest) {
                env->DeleteLocalRef(line);
                break;
            }
            g_seenAtLast.push_back(env->NewGlobalRef(line));
            env->DeleteLocalRef(line);
        }
        g_lastCounter = newest;
    }
    g_chatPrimed = true;  // lines already in chat when we loaded are history, not news

    if (!hide.empty()) {
        for (jobject line : hide) {
            env->CallBooleanMethod(lines, g_listRemove, line);
            Failed(env);
            env->DeleteGlobalRef(line);
        }
        if (Has(refreshChat)) {  // rebuild the wrapped lines the game draws from
            env->CallVoidMethod(chatGui, g_meth[refreshChat]);
            Failed(env);
        }
    }

    for (auto it = fresh.rbegin(); it != fresh.rend(); ++it) chat::OnMessage(it->first, it->second);  // oldest first
    chat::EndBatch();  // every line of the ticks seen so far is in: close join groups
}

void PrintQueued(JNIEnv* env) {
    std::deque<std::string> queue;
    {
        std::lock_guard lock(g_queueMu);
        queue.swap(g_printQueue);
    }
    if (queue.empty() || !Has(newChatComponentText) || !Has(printChatMessage)) return;
    jobject chatGui = ChatGui(env);
    if (!chatGui) return;
    for (const auto& msg : queue) {
        std::string text = "\xC2\xA7" "6[Gooseify] \xC2\xA7" "r" + msg;  // §6 gold prefix, §r reset
        jstring js = env->NewStringUTF(text.c_str());
        jobject comp = env->NewObject(g_cls[ChatComponentText], g_meth[newChatComponentText], js);
        if (!Failed(env) && comp) {
            env->CallVoidMethod(chatGui, g_meth[printChatMessage], comp);
            Failed(env);
            env->DeleteLocalRef(comp);
        }
        env->DeleteLocalRef(js);
    }
}

// Lines Gooseify sends as you (AutoGG, /play, /locraw), one a second at most.
void SendQueued(JNIEnv* env) {
    const ULONGLONG now = GetTickCount64();
    if (now - g_lastSend < 1000 || !Has(sendChatMessage) || !g_fld[thePlayer]) return;
    std::string msg;
    {
        std::lock_guard lock(g_queueMu);
        if (g_sendQueue.empty()) return;
        msg = std::move(g_sendQueue.front());
        g_sendQueue.pop_front();
    }
    jobject player = env->GetObjectField(g_mc, g_fld[thePlayer]);
    if (Failed(env) || !player) return;  // not in a world: dropped
    jstring js = env->NewStringUTF(msg.c_str());
    env->CallVoidMethod(player, g_meth[sendChatMessage], js);
    if (!Failed(env)) GLOG("sent: %s", msg.c_str());
    env->DeleteLocalRef(js);
    env->DeleteLocalRef(player);
    g_lastSend = now;
}

void HandleScreenRequest(JNIEnv* env) {
    const int req = g_screenRequest.exchange(0);
    if (!req || !Has(displayGuiScreen) || !Has(currentScreen)) return;
    jobject current = env->GetObjectField(g_mc, g_fld[currentScreen]);
    if (Failed(env)) return;

    if (req == 1 && !current && Has(newGuiScreen)) {
        // In game with the mouse grabbed: open a blank screen so the game lets go of the cursor.
        jobject screen = env->NewObject(g_cls[GuiScreen], g_meth[newGuiScreen]);
        if (!Failed(env) && screen) {
            env->CallVoidMethod(g_mc, g_meth[displayGuiScreen], screen);
            if (!Failed(env)) g_menuScreen = env->NewGlobalRef(screen);
        }
    } else if (req == 2 && g_menuScreen) {
        if (current && env->IsSameObject(current, g_menuScreen)) {
            env->CallVoidMethod(g_mc, g_meth[displayGuiScreen], static_cast<jobject>(nullptr));  // back to the game, mouse grabbed again
            Failed(env);
        }
        env->DeleteGlobalRef(g_menuScreen);
        g_menuScreen = nullptr;
    }
}

void ReadFramebuffer(JNIEnv* env) {
    g_framebuffer = -1;
    if (!Has(getFramebuffer) || !Has(framebufferObject)) return;
    jobject fb = env->CallObjectMethod(g_mc, g_meth[getFramebuffer]);
    if (Failed(env) || !fb) return;
    g_framebuffer = env->GetIntField(fb, g_fld[framebufferObject]);
    if (Failed(env)) g_framebuffer = -1;
}
// ---- Stats in the tab list -------------------------------------------------------------
// The tab list shows NetworkPlayerInfo.getDisplayName() when it isn't null, otherwise the
// team-formatted name. We set our own display name (team formatting + stats) and remember it,
// so we only ever overwrite or clear names we set ourselves.
struct TabEntry {
    jobject info = nullptr;  // global ref
    jobject comp = nullptr;  // global ref to the component we set
    std::string text;
};
std::unordered_map<std::string, TabEntry> g_tab;
ULONGLONG g_lastTabUpdate = 0;

const char* FkdrColor(double v) {
    return v < 1 ? "\xC2\xA7" "7" : v < 3 ? "\xC2\xA7" "f" : v < 5 ? "\xC2\xA7" "e" : v < 10 ? "\xC2\xA7" "6" : "\xC2\xA7" "c";
}

const char* StarColor(double s) {
    return s < 100 ? "\xC2\xA7" "7" : s < 300 ? "\xC2\xA7" "f" : s < 500 ? "\xC2\xA7" "6" : s < 1000 ? "\xC2\xA7" "b" : "\xC2\xA7" "d";
}

std::string TabText(const stats::BedwarsStats& s, const std::string& formattedName) {
    const std::string gray = "\xC2\xA7" "7", reset = "\xC2\xA7" "r";
    if (s.state == stats::State::Nicked) return formattedName + " " + "\xC2\xA7" "c" "NICK";
    char fkdr[32];
    snprintf(fkdr, sizeof fkdr, "%.2f", s.Fkdr());
    return gray + "[" + StarColor(s.stars) + std::to_string((int)s.stars) + "\xE2\x9C\xAB" + gray + "] " + reset +
           formattedName + " " + FkdrColor(s.Fkdr()) + fkdr;  // U+272B is Hypixel's star glyph
}

void ReleaseTab(JNIEnv* env, TabEntry& e, bool clearName) {
    if (clearName && Has(getDisplayName) && Has(setDisplayName)) {
        jobject cur = env->CallObjectMethod(e.info, g_meth[getDisplayName]);
        if (!Failed(env) && cur && env->IsSameObject(cur, e.comp)) {
            env->CallVoidMethod(e.info, g_meth[setDisplayName], static_cast<jobject>(nullptr));
            Failed(env);
        }
        if (cur) env->DeleteLocalRef(cur);
    }
    env->DeleteGlobalRef(e.info);
    env->DeleteGlobalRef(e.comp);
    e = {};
}

void ClearTab(JNIEnv* env) {
    for (auto& [name, e] : g_tab) ReleaseTab(env, e, true);
    g_tab.clear();
}

bool TabSupported() {
    return Has(getNetHandler) && Has(getPlayerInfoMap) && Has(getGameProfile) && Has(profileName) &&
           Has(getPlayerTeam) && Has(getDisplayName) && Has(setDisplayName) && Has(formatPlayerName) &&
           Has(newChatComponentText) && g_collToArray;
}

void UpdateTab(JNIEnv* env) {
    if (!TabSupported()) return;
    if (Cfg().tabMode != 1) {
        if (!g_tab.empty()) ClearTab(env);
        return;
    }
    const ULONGLONG now = GetTickCount64();
    if (now - g_lastTabUpdate < 500) return;
    g_lastTabUpdate = now;

    jobject net = env->CallObjectMethod(g_mc, g_meth[getNetHandler]);
    if (Failed(env) || !net) {  // not connected: the old entries belong to a world that's gone
        for (auto& [name, e] : g_tab) ReleaseTab(env, e, false);
        g_tab.clear();
        return;
    }
    jobject infos = env->CallObjectMethod(net, g_meth[getPlayerInfoMap]);
    if (Failed(env) || !infos) return;
    auto arr = static_cast<jobjectArray>(env->CallObjectMethod(infos, g_collToArray));
    if (Failed(env) || !arr) return;
    const jsize n = env->GetArrayLength(arr);
    if (env->PushLocalFrame(n * 6 + 16) != JNI_OK) {
        Failed(env);
        return;
    }

    std::vector<jobject> players;
    std::vector<std::string> names;
    for (jsize i = 0; i < n; ++i) {
        jobject info = env->GetObjectArrayElement(arr, i);
        jobject profile = info ? env->CallObjectMethod(info, g_meth[getGameProfile]) : nullptr;
        if (Failed(env) || !profile) continue;
        auto jname = static_cast<jstring>(env->CallObjectMethod(profile, g_meth[profileName]));
        if (Failed(env) || !jname) continue;
        players.push_back(info);
        names.push_back(JavaString(env, jname));
    }

    const auto snaps = stats::Snapshot(names);  // one lock for the whole list
    std::unordered_set<std::string> seen;
    for (size_t i = 0; i < players.size(); ++i) {
        const auto& s = snaps[i];
        if (s.state != stats::State::Ok && s.state != stats::State::Nicked) continue;
        jobject info = players[i];
        auto it = g_tab.find(names[i]);
        if (it != g_tab.end() && !env->IsSameObject(it->second.info, info)) {  // same name, new tab entry
            ReleaseTab(env, it->second, false);
            g_tab.erase(it);
            it = g_tab.end();
        }

        // Leave names alone if something else (the server, another mod) set a display name.
        jobject cur = env->CallObjectMethod(info, g_meth[getDisplayName]);
        if (Failed(env)) continue;
        if (cur && (it == g_tab.end() || !env->IsSameObject(cur, it->second.comp))) continue;

        jobject team = env->CallObjectMethod(info, g_meth[getPlayerTeam]);
        if (Failed(env)) continue;
        jstring plain = env->NewStringUTF(names[i].c_str());
        auto formatted = static_cast<jstring>(
            env->CallStaticObjectMethod(g_cls[ScorePlayerTeam], g_meth[formatPlayerName], team, plain));
        if (Failed(env)) continue;
        const std::string text = TabText(s, JavaString(env, formatted));
        seen.insert(names[i]);
        if (it != g_tab.end() && it->second.text == text) continue;  // unchanged

        jstring jtext = env->NewStringUTF(text.c_str());
        jobject comp = env->NewObject(g_cls[ChatComponentText], g_meth[newChatComponentText], jtext);
        if (Failed(env) || !comp) continue;
        env->CallVoidMethod(info, g_meth[setDisplayName], comp);
        if (Failed(env)) continue;

        TabEntry& e = g_tab[names[i]];
        if (e.info) {
            env->DeleteGlobalRef(e.info);
            env->DeleteGlobalRef(e.comp);
        }
        e.info = env->NewGlobalRef(info);
        e.comp = env->NewGlobalRef(comp);
        e.text = text;
    }

    // Players who left the tab list: drop our refs (their entries are gone, nothing to clear).
    for (auto it = g_tab.begin(); it != g_tab.end();) {
        if (seen.count(it->first)) {
            ++it;
        } else {
            ReleaseTab(env, it->second, true);
            it = g_tab.erase(it);
        }
    }
    env->PopLocalFrame(nullptr);
}

// ---- Hub, pregame or game: read from the sidebar -------------------------------------------
ULONGLONG g_lastPlaceCheck = 0;

bool PlaceSupported() {
    return g_fld[theWorld] && Has(getScoreboard) && Has(getObjectiveInDisplaySlot) && Has(getSortedScores) &&
           Has(getPlayersTeam) && Has(scorePlayerName) && Has(formatPlayerName) && g_collToArray;
}

// The sidebar's lines as shown (team prefix + name + suffix), colour codes removed. Empty if none.
std::vector<std::string> SidebarLines(JNIEnv* env) {
    std::vector<std::string> lines;
    jobject world = env->GetObjectField(g_mc, g_fld[theWorld]);
    if (Failed(env) || !world) return lines;
    jobject board = env->CallObjectMethod(world, g_meth[getScoreboard]);
    if (Failed(env) || !board) return lines;
    jobject objective = env->CallObjectMethod(board, g_meth[getObjectiveInDisplaySlot], 1);  // 1: sidebar
    if (Failed(env) || !objective) return lines;
    jobject scores = env->CallObjectMethod(board, g_meth[getSortedScores], objective);
    if (Failed(env) || !scores) return lines;
    auto arr = static_cast<jobjectArray>(env->CallObjectMethod(scores, g_collToArray));
    if (Failed(env) || !arr) return lines;
    const jsize n = env->GetArrayLength(arr);
    for (jsize i = 0; i < n && i < 20; ++i) {
        if (env->PushLocalFrame(8) != JNI_OK) break;
        jobject score = env->GetObjectArrayElement(arr, i);
        auto name = score ? static_cast<jstring>(env->CallObjectMethod(score, g_meth[scorePlayerName])) : nullptr;
        if (!Failed(env) && name) {
            jobject team = env->CallObjectMethod(board, g_meth[getPlayersTeam], name);
            if (!Failed(env)) {
                auto shown = static_cast<jstring>(
                    env->CallStaticObjectMethod(g_cls[ScorePlayerTeam], g_meth[formatPlayerName], team, name));
                if (!Failed(env) && shown) {
                    // Hypixel splits each line around a placeholder symbol (prefix + symbol + suffix),
                    // e.g. "12/21/26 m1" + symbol + "5R". Keep plain ASCII so the pieces join up.
                    std::string s = chat::StripColors(JavaString(env, shown));
                    std::erase_if(s, [](char c) { return (unsigned char)c >= 0x80; });
                    lines.push_back(std::move(s));
                }
            }
        }
        env->PopLocalFrame(nullptr);
    }
    return lines;
}

// Player names in the tab list (real Minecraft names only).
std::vector<std::string> TabNames(JNIEnv* env) {
    std::vector<std::string> names;
    if (!Has(getNetHandler) || !Has(getPlayerInfoMap) || !Has(getGameProfile) || !Has(profileName)) return names;
    jobject net = env->CallObjectMethod(g_mc, g_meth[getNetHandler]);
    if (Failed(env) || !net) return names;
    jobject infos = env->CallObjectMethod(net, g_meth[getPlayerInfoMap]);
    if (Failed(env) || !infos) return names;
    auto arr = static_cast<jobjectArray>(env->CallObjectMethod(infos, g_collToArray));
    if (Failed(env) || !arr) return names;
    const jsize n = env->GetArrayLength(arr);
    for (jsize i = 0; i < n; ++i) {
        if (env->PushLocalFrame(8) != JNI_OK) break;
        jobject info = env->GetObjectArrayElement(arr, i);
        jobject profile = info ? env->CallObjectMethod(info, g_meth[getGameProfile]) : nullptr;
        if (Failed(env)) profile = nullptr;
        if (IsNpcProfile(env, profile)) {  // never worth a lookup
            env->PopLocalFrame(nullptr);
            continue;
        }
        auto jname = profile ? static_cast<jstring>(env->CallObjectMethod(profile, g_meth[profileName])) : nullptr;
        if (!Failed(env) && jname) {
            std::string s = JavaString(env, jname);
            const bool valid = !s.empty() && s.size() <= 16 &&
                               std::all_of(s.begin(), s.end(), [](char c) { return std::isalnum((unsigned char)c) || c == '_'; });
            if (valid) names.push_back(std::move(s));
        }
        env->PopLocalFrame(nullptr);
    }
    std::sort(names.begin(), names.end());  // stable order, so an unchanged list compares equal
    return names;
}

void UpdatePlace(JNIEnv* env) {
    if (!PlaceSupported()) return;
    const ULONGLONG now = GetTickCount64();
    if (now - g_lastPlaceCheck < 1000) return;
    g_lastPlaceCheck = now;

    static const std::regex team(R"(^[A-Z] (Red|Blue|Green|Yellow|Aqua|White|Pink|Gray): )");
    static const std::regex serverId(R"(^\d\d/\d\d/\d\d\s+([A-Za-z0-9]+))");
    const auto lines = SidebarLines(env);
    bool teams = false, players = false, map = false;
    std::string id;
    for (const auto& l : lines) {
        std::smatch m;
        if (std::regex_search(l, team)) teams = true;
        if (l.rfind("Players: ", 0) == 0) players = true;
        if (l.rfind("Map: ", 0) == 0) map = true;
        if (id.empty() && std::regex_search(l, m, serverId)) id = m[1].str();
    }
    const chat::Place place = lines.empty()       ? chat::Place::Unknown
                              : teams             ? chat::Place::Game
                              : players && map    ? chat::Place::Pregame
                                                  : chat::Place::Hub;
    chat::SetPlace(place, id);
    // For a moment after the game starts the tab list still holds the scrambled pregame names
    // (random 10-character names); wait for the real ones before using it.
    // Once none of the names the game started with is left (yours isn't scrambled, so one may stay),
    // the list is the real one; 3 s in, it's used regardless.
    static ULONGLONG gameSince = 0;
    static std::vector<std::string> startNames;  // sorted, as TabNames returns them
    if (place != chat::Place::Game) {
        gameSince = 0;
        startNames.clear();
    } else {
        auto names = TabNames(env);
        if (!gameSince) {
            gameSince = now;
            startNames = names;
        }
        // Your own name is never scrambled; every other starting name must be gone, and the new list
        // about as long as the old one (not caught halfway through the swap).
        const std::string self = session::Self();
        size_t same = 0;
        for (const auto& n : names)
            if (n != self) same += std::binary_search(startNames.begin(), startNames.end(), n);
        const bool swapped = startNames.size() >= 2 && same == 0 && names.size() + 1 >= startNames.size();
        if (now - gameSince >= 3000 || swapped) chat::SetPlayersFromTab(names);
    }
}

// ---- Gooseify's own tab list -----------------------------------------------------------------
// While the tab key is held we read the player list and the UI draws it. The game's own list is
// hidden by clearing the key binding's "pressed" flag: the game only sets it on key events, and
// only draws its list while it reads as pressed. This works the same on any client.
TabList g_tabList;
ULONGLONG g_lastTabRead = 0;
// Every entry the game itself would list, NPCs included, for sizing the cover over its own list.
struct GameRow {
    std::string formatted;
    int health = -1;
};
std::vector<GameRow> g_gameRows;

// While Gooseify's list is in use and no screen is open, the player-list key is unbound, so neither
// the game nor a client that draws its own list (Lunar) ever sees it held; Gooseify watches the
// physical key itself. The game saves options.txt from screens, from F3 combos and possibly on
// exit, so the binding is put back while a screen is open, while F3 is held, once the game stops
// running or its window is closing, and on unload. As a last resort the real code is kept in
// Gooseify's config, and the next load repairs a binding that was saved unbound.
bool g_tabKeyUnbound = false;
std::atomic<bool> g_closing{false};  // window closing: the game may save options on its way out
int g_tabKeyCode = 0;  // the real binding while unbound

bool CanUnbindTabKey() { return Has(setKeyCode) && Has(resetKeyBindings) && g_cls[KeyBinding]; }

// True once the binding has the code (the key -> binding lookup is rebuilt too).
bool SetTabKey(JNIEnv* env, jobject bind, int code) {
    Failed(env);  // nothing may be pending before the call
    env->CallVoidMethod(bind, g_meth[setKeyCode], code);
    if (Failed(env)) return false;
    env->CallStaticVoidMethod(g_cls[KeyBinding], g_meth[resetKeyBindings]);
    Failed(env);  // the code is set either way; a stale lookup only affects key events
    return true;
}

// Only marked restored once it worked; otherwise it's tried again next frame.
void RestoreTabKey(JNIEnv* env, jobject bind) {
    if (!g_tabKeyUnbound) return;
    if (!SetTabKey(env, bind, g_tabKeyCode)) return;
    g_tabKeyUnbound = false;
    GLOG("tab key: binding restored (%d)", g_tabKeyCode);
}

// Remember the real code in Gooseify's config (written only when it changes).
void RememberTabKey(int code) {
    if (Cfg().tabKeyUnboundFrom == code) return;
    Cfg().tabKeyUnboundFrom = code;
    SaveConfig();
}

// Once per load: if a previous session's unbound key got saved (the binding reads 0 and the config
// remembers a real code), put the code back and save options.txt with it.
void RepairTabKey(JNIEnv* env, jobject bind) {
    static bool checked = false;
    if (checked) return;
    checked = true;
    const int remembered = Cfg().tabKeyUnboundFrom;
    if (remembered == 0) return;
    const int now = env->CallIntMethod(bind, g_meth[getKeyCode]);
    if (Failed(env)) return;
    if (now == 0 && SetTabKey(env, bind, remembered)) {
        GLOG("tab key: was saved unbound; restored to %d", remembered);
        if (Has(saveOptions) && g_fld[gameSettings]) {
            jobject settings = env->GetObjectField(g_mc, g_fld[gameSettings]);
            if (!Failed(env) && settings) {
                env->CallVoidMethod(settings, g_meth[saveOptions]);
                Failed(env);
            }
        }
    }
    RememberTabKey(0);
}

void RestoreTabKey(JNIEnv* env) {
    if (!g_tabKeyUnbound || !g_mc || !g_fld[gameSettings] || !g_fld[keyBindPlayerList]) return;
    jobject settings = env->GetObjectField(g_mc, g_fld[gameSettings]);
    jobject bind = !Failed(env) && settings ? env->GetObjectField(settings, g_fld[keyBindPlayerList]) : nullptr;
    if (!Failed(env) && bind) RestoreTabKey(env, bind);
}

bool CustomTabSupported() {
    return Has(getNetHandler) && Has(getPlayerInfoMap) && Has(getGameProfile) && Has(profileName) &&
           Has(getPlayerTeam) && Has(formatPlayerName) && Has(getKeyCode) && g_fld[gameSettings] &&
           g_fld[keyBindPlayerList] && g_fld[keyPressed] && g_fld[currentScreen] && g_fld[theWorld] && g_collToArray;
}

// LWJGL 2 key codes are DirectInput scan codes; mouse buttons are -100 and up.
int VirtualKey(int code) {
    if (code < 0) {
        switch (code + 100) {
            case 0: return VK_LBUTTON;
            case 1: return VK_RBUTTON;
            case 2: return VK_MBUTTON;
            case 3: return VK_XBUTTON1;
            case 4: return VK_XBUTTON2;
        }
        return 0;
    }
    if (code == 0) return 0;
    const UINT scan = (code & 0x80) ? (0xE000u | (code & 0x7F)) : (UINT)code;
    return (int)MapVirtualKeyW(scan, MAPVK_VSC_TO_VK_EX);
}

bool GameInFront() {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}

std::string Formatted(JNIEnv* env, jobject comp) {
    if (!comp || !Has(getFormattedText)) return {};
    auto s = static_cast<jstring>(env->CallObjectMethod(comp, g_meth[getFormattedText]));
    if (Failed(env) || !s) return {};
    return JavaString(env, s);
}

void ReadTabList(JNIEnv* env, jobject world) {
    jobject net = env->CallObjectMethod(g_mc, g_meth[getNetHandler]);
    if (Failed(env) || !net) return;
    jobject infos = env->CallObjectMethod(net, g_meth[getPlayerInfoMap]);
    if (Failed(env) || !infos) return;
    auto arr = static_cast<jobjectArray>(env->CallObjectMethod(infos, g_collToArray));
    if (Failed(env) || !arr) return;
    const jsize n = (std::min)(env->GetArrayLength(arr), (jsize)80);  // the game shows at most 80
    if (env->PushLocalFrame(n * 12 + 32) != JNI_OK) {
        Failed(env);
        return;
    }

    jobject board = Has(getScoreboard) ? env->CallObjectMethod(world, g_meth[getScoreboard]) : nullptr;
    if (Failed(env)) board = nullptr;
    jobject listObjective = board && Has(getObjectiveInDisplaySlot)
                                ? env->CallObjectMethod(board, g_meth[getObjectiveInDisplaySlot], 0)  // 0: tab list
                                : nullptr;
    if (Failed(env)) listObjective = nullptr;
    jobject textures = Has(getTextureManager) ? env->CallObjectMethod(g_mc, g_meth[getTextureManager]) : nullptr;
    if (Failed(env)) textures = nullptr;

    struct Row {
        TabPlayer p;
        std::string team;
    };
    std::vector<Row> rows;
    int hidden = 0;
    g_gameRows.clear();
    for (jsize i = 0; i < n; ++i) {
        jobject info = env->GetObjectArrayElement(arr, i);
        jobject profile = info ? env->CallObjectMethod(info, g_meth[getGameProfile]) : nullptr;
        if (Failed(env) || !profile) continue;
        auto jname = static_cast<jstring>(env->CallObjectMethod(profile, g_meth[profileName]));
        if (Failed(env) || !jname) continue;
        Row r;
        r.p.name = JavaString(env, jname);

        jobject team = env->CallObjectMethod(info, g_meth[getPlayerTeam]);
        if (Failed(env)) team = nullptr;
        if (team && Has(getRegisteredName)) {
            auto t = static_cast<jstring>(env->CallObjectMethod(team, g_meth[getRegisteredName]));
            if (!Failed(env) && t) r.team = JavaString(env, t);
        }
        // What the game would show: the server's display name if it set one, else the team-formatted name.
        jobject shown = Has(getDisplayName) ? env->CallObjectMethod(info, g_meth[getDisplayName]) : nullptr;
        if (Failed(env)) shown = nullptr;
        if (shown) r.p.formatted = Formatted(env, shown);
        if (r.p.formatted.empty()) {
            auto f = static_cast<jstring>(
                env->CallStaticObjectMethod(g_cls[ScorePlayerTeam], g_meth[formatPlayerName], team, jname));
            r.p.formatted = !Failed(env) && f ? JavaString(env, f) : r.p.name;
        }
        // Hypixel's NPCs: "[NPC] Name" (from their team), or a version-2 UUID. The game still lists
        // them, so they count towards the cover's size.
        if (chat::StripColors(r.p.formatted).rfind("[NPC]", 0) == 0 || IsNpcProfile(env, profile)) {
            ++hidden;
            g_gameRows.push_back({r.p.formatted, -1});
            continue;
        }
        if (Has(getResponseTime)) {
            r.p.ping = env->CallIntMethod(info, g_meth[getResponseTime]);
            if (Failed(env)) r.p.ping = 0;
        }
        if (listObjective && Has(getValueFromObjective) && Has(getScorePoints)) {
            jobject score = env->CallObjectMethod(board, g_meth[getValueFromObjective], jname, listObjective);
            if (!Failed(env) && score) {
                r.p.health = env->CallIntMethod(score, g_meth[getScorePoints]);
                if (Failed(env)) r.p.health = -1;
            }
        }
        // Asking for the skin also starts loading it; until then the game hands back the default skin.
        if (textures && Has(getLocationSkin) && Has(getTexture) && Has(getGlTextureId)) {
            jobject loc = env->CallObjectMethod(info, g_meth[getLocationSkin]);
            jobject tex = !Failed(env) && loc ? env->CallObjectMethod(textures, g_meth[getTexture], loc) : nullptr;
            if (!Failed(env) && tex) {
                const int id = env->CallIntMethod(tex, g_meth[getGlTextureId]);
                if (!Failed(env) && id > 0) r.p.skin = (unsigned)id;
            }
        }
        g_gameRows.push_back({r.p.formatted, r.p.health});
        rows.push_back(std::move(r));
    }
    static int lastHidden = -1;
    static ULONGLONG lastHiddenLog = 0;
    if (hidden != lastHidden && GetTickCount64() - lastHiddenLog > 60000) {  // at most once a minute
        lastHidden = hidden;
        lastHiddenLog = GetTickCount64();
        GLOG("tab list: %d NPCs hidden, %d players shown", hidden, (int)rows.size());
    }
    std::stable_sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) {
        return a.team != b.team ? a.team < b.team : a.p.name < b.p.name;  // the game's order
    });
    g_tabList.players.clear();
    for (auto& r : rows) g_tabList.players.push_back(std::move(r.p));

    g_tabList.header.clear();
    g_tabList.footer.clear();
    jobject gui = env->GetObjectField(g_mc, g_fld[ingameGUI]);
    jobject overlay = !Failed(env) && gui && Has(getTabList) ? env->CallObjectMethod(gui, g_meth[getTabList]) : nullptr;
    if (!Failed(env) && overlay) {
        if (g_fld[tabHeader]) {
            jobject h = env->GetObjectField(overlay, g_fld[tabHeader]);
            if (!Failed(env)) g_tabList.header = Formatted(env, h);
        }
        if (g_fld[tabFooter]) {
            jobject f = env->GetObjectField(overlay, g_fld[tabFooter]);
            if (!Failed(env)) g_tabList.footer = Formatted(env, f);
        }
    }
    env->PopLocalFrame(nullptr);
}

// Works out where the game draws its own list, following GuiPlayerTabOverlay.renderPlayerlist:
// columns of up to 20 rows, each row head + name + score + 13, header and footer lines above and
// below, centred at the top. Widths come from the game's font; the GUI scale as ScaledResolution does.
void ComputeCover(JNIEnv* env, jobject settings) {
    TabList& t = g_tabList;
    t.coverLeft = t.coverTop = t.coverRight = t.coverBottom = 0;
    if (g_tabKeyUnbound) return;  // no client sees the key, so nothing to cover
    if (!Has(getStringWidth) || !g_fld[fontRendererObj] || !g_fld[guiScale] || !g_fld[displayWidth] ||
        !g_fld[displayHeight] || g_gameRows.empty())
        return;
    jobject font = env->GetObjectField(g_mc, g_fld[fontRendererObj]);
    if (Failed(env) || !font) return;
    const int dw = env->GetIntField(g_mc, g_fld[displayWidth]);
    const int dh = env->GetIntField(g_mc, g_fld[displayHeight]);
    int setting = env->GetIntField(settings, g_fld[guiScale]);
    if (Failed(env) || dw <= 0 || dh <= 0) return;
    if (setting == 0) setting = 1000;
    int scale = 1;
    while (scale < setting && dw / (scale + 1) >= 320 && dh / (scale + 1) >= 240) ++scale;
    const int width = dw / scale;

    auto textWidth = [&](const std::string& s) {
        jstring js = env->NewStringUTF(s.c_str());
        const int w = js ? env->CallIntMethod(font, g_meth[getStringWidth], js) : 0;
        if (js) env->DeleteLocalRef(js);
        return Failed(env) ? 0 : w;
    };
    int nameW = 0, scoreW = 0;
    for (const auto& p : g_gameRows) {
        nameW = (std::max)(nameW, textWidth(p.formatted));
        if (p.health >= 0) scoreW = (std::max)(scoreW, textWidth(" " + std::to_string(p.health)));
    }
    const int count = (int)g_gameRows.size();
    int columns = 1, rows = count;
    while (rows > 20) {
        ++columns;
        rows = (count + columns - 1) / columns;
    }
    // +12 for the badge some clients (Lunar) put in front of each name.
    const int colW = (std::min)(columns * (9 + nameW + scoreW + 13 + 12), width - 50) / columns;
    int boxW = colW * columns + (columns - 1) * 5;
    auto lines = [&](const std::string& text) {
        int n = 0;
        size_t start = 0;
        while (!text.empty() && start <= text.size()) {
            size_t end = text.find('\n', start);
            if (end == std::string::npos) end = text.size();
            boxW = (std::max)(boxW, textWidth(text.substr(start, end - start)));
            ++n;
            start = end + 1;
        }
        return n;
    };
    const int headerLines = lines(t.header), footerLines = lines(t.footer);
    int bottom = 10;
    if (headerLines) bottom += headerLines * 9 + 1;
    bottom += rows * 9;
    if (footerLines) bottom += 1 + footerLines * 9;
    t.coverLeft = (float)((width / 2 - boxW / 2 - 1) * scale);
    t.coverRight = (float)((width / 2 + boxW / 2 + 1) * scale);
    t.coverTop = (float)(9 * scale);
    t.coverBottom = (float)(bottom * scale);
}

// The list is also read in the background about once a second, so it's ready the moment the key
// goes down (and skins have started loading); while the key is held it's refreshed 10 times a second.
void UpdateCustomTab(JNIEnv* env) {
    const bool wasVisible = g_tabList.visible;
    g_tabList.visible = false;
    if (!CustomTabSupported()) return;
    jobject settings = env->GetObjectField(g_mc, g_fld[gameSettings]);
    if (Failed(env) || !settings) return;
    jobject bind = env->GetObjectField(settings, g_fld[keyBindPlayerList]);
    if (Failed(env) || !bind) return;
    jobject world = env->GetObjectField(g_mc, g_fld[theWorld]);
    if (Failed(env)) world = nullptr;
    jobject screen = env->GetObjectField(g_mc, g_fld[currentScreen]);
    if (Failed(env)) screen = nullptr;

    if (CanUnbindTabKey()) RepairTabKey(env, bind);

    // Unbind while in a world with no screen open and Gooseify's list chosen; otherwise put it back.
    bool running = true;
    if (g_fld[mcRunning]) {
        running = env->GetBooleanField(g_mc, g_fld[mcRunning]) != JNI_FALSE;
        if (Failed(env)) running = true;
    }
    const bool f3 = (GetAsyncKeyState(VK_F3) & 0x8000) != 0;  // F3 combos can save options.txt
    const bool unbind = Cfg().tabMode == 2 && world && !screen && !f3 && running && !g_closing && CanUnbindTabKey();
    if (!unbind) {
        RestoreTabKey(env, bind);
    } else if (!g_tabKeyUnbound) {
        const int code = env->CallIntMethod(bind, g_meth[getKeyCode]);
        if (!Failed(env) && code == 0) RememberTabKey(0);  // the player chose no key: don't "repair" that later
        if (!Failed(env) && code != 0) {  // already unbound by the player: nothing to watch
            RememberTabKey(code);  // before the binding changes, so a crash can't lose it
            g_tabKeyCode = code;
            if (SetTabKey(env, bind, 0)) {
                g_tabKeyUnbound = true;
                // Its release would now map to nothing, so don't leave it marked as held.
                env->SetBooleanField(bind, g_fld[keyPressed], JNI_FALSE);
                Failed(env);
                GLOG("tab key: unbound while Gooseify's list is in use (was %d)", code);
            }
        }
    }

    if (Cfg().tabMode != 2) return;
    if (!world) {
        g_tabList.players.clear();  // no world: whatever we had belongs to the last one
        g_gameRows.clear();
        return;
    }
    const ULONGLONG now = GetTickCount64();
    auto read = [&] {
        g_lastTabRead = now;
        ReadTabList(env, world);
        ComputeCover(env, settings);
    };

    const int code = g_tabKeyUnbound ? g_tabKeyCode : env->CallIntMethod(bind, g_meth[getKeyCode]);
    if (Failed(env)) return;
    const int vk = VirtualKey(code);
    // The game doesn't show its list over a screen either.
    const bool held = vk && (GetAsyncKeyState(vk) & 0x8000) && GameInFront() && !screen;
    if (!held) {
        if (now - g_lastTabRead >= 1000) read();  // background read
        return;
    }

    if (env->GetBooleanField(bind, g_fld[keyPressed])) env->SetBooleanField(bind, g_fld[keyPressed], JNI_FALSE);
    if (Failed(env)) return;
    g_tabList.visible = true;
    // Just pressed with a recent background read: show that now, refresh on a later frame.
    if (!wasVisible && !g_tabList.players.empty() && now - g_lastTabRead < 1500) return;
    if (now - g_lastTabRead >= 100 || g_tabList.players.empty()) read();
}
// ---- Titles: the big centred text (trap alerts) --------------------------------------------------
// The game keeps the current title and subtitle in GuiIngame until they fade; a new pair while the
// timer runs is a new title.
ULONGLONG g_lastTitleRead = 0;
std::string g_lastTitle;

void WatchTitles(JNIEnv* env) {
    if (!g_fld[displayedTitle] || !g_fld[displayedSubTitle] || !g_fld[titlesTimer] || !g_fld[ingameGUI]) return;
    const ULONGLONG now = GetTickCount64();
    if (now - g_lastTitleRead < 200) return;
    g_lastTitleRead = now;
    jobject gui = env->GetObjectField(g_mc, g_fld[ingameGUI]);
    if (Failed(env) || !gui) return;
    const int timer = env->GetIntField(gui, g_fld[titlesTimer]);
    if (Failed(env)) return;
    if (timer <= 0) {
        g_lastTitle.clear();  // the same title shown again later counts as new
        return;
    }
    auto title = static_cast<jstring>(env->GetObjectField(gui, g_fld[displayedTitle]));
    if (Failed(env)) return;
    auto sub = static_cast<jstring>(env->GetObjectField(gui, g_fld[displayedSubTitle]));
    if (Failed(env)) return;
    const std::string t = JavaString(env, title), s = JavaString(env, sub);
    if (title) env->DeleteLocalRef(title);
    if (sub) env->DeleteLocalRef(sub);
    const std::string both = t + '\n' + s;
    if (both == g_lastTitle) return;
    g_lastTitle = both;
    if (!t.empty() || !s.empty()) chat::OnTitle(t, s);
}

// ---- Game HUD: generator timers and your potion effects ----------------------------------------
// Generator timers come from the floating text above each generator, the same text you'd read
// in the world ("Diamond", "Tier II", "Spawns in 23 seconds!"), so only generators within the
// game's entity range are counted. Effects are your own player's.
GameHud g_hud;
ULONGLONG g_lastHudRead = 0;
std::map<int, ULONGLONG> g_effectsBefore;  // id -> endsAt at the previous read, for WarnEffects
ULONGLONG g_effectsReadAt = 0;             // when that read was
ULONGLONG g_gameSince = 0;                 // when this game's HUD reads started
bool g_loggedStands = false;               // logged this game's floating text names yet

// The server only sends a generator's floating text while you're near it, so each kind's last
// reading is kept and counted on from when you walk away. All generators of a kind share a timer.
struct GenMemory {
    int seconds = -1;   // last reading
    ULONGLONG at = 0;   // when
    int interval = 0;   // seconds between spawns, learned when the timer wraps; 0 = not seen yet
    std::string tier;
};
GenMemory g_memDiamond, g_memEmerald;

// Hypixel's spawn intervals by tier, used until a wrap has been seen.
int DefaultInterval(bool diamond, const std::string& tier) {
    const int t = tier == "III" ? 2 : tier == "II" ? 1 : 0;
    static const int kDiamond[] = {30, 23, 12}, kEmerald[] = {65, 50, 35};
    return diamond ? kDiamond[t] : kEmerald[t];
}

void RememberOrEstimate(Generator& g, GenMemory& m, bool diamond, ULONGLONG now) {
    if (g.count > 0 && g.seconds >= 0) {
        if (m.seconds >= 0 && now - m.at < 5000 && g.seconds > m.seconds + 2) {  // wrapped: a spawn just happened
            // Count the seconds since the last reading too, in case the wrap happened out of range.
            m.interval = g.seconds + (int)((now - m.at) / 1000) - m.seconds + 1;
            for (const char* t : {"I", "II", "III"})  // snap to a known interval if it's within a second or two
                if (std::abs(DefaultInterval(diamond, t) - m.interval) <= 2) m.interval = DefaultInterval(diamond, t);
        }
        if (!g.tier.empty() && g.tier != m.tier) {
            if (!m.tier.empty()) m.interval = 0;  // tier went up: relearn
            m.tier = g.tier;
        }
        m.seconds = g.seconds;
        m.at = now;
        return;
    }
    if (m.seconds < 0) return;  // never seen this game
    const int interval = m.interval > 0 ? m.interval : DefaultInterval(diamond, m.tier);
    long long left = m.seconds - (long long)((now - m.at) / 1000);
    if (left < 0) left = ((left % interval) + interval) % interval;
    g.seconds = (int)left;
    g.tier = m.tier;
    g.estimated = true;
}

const char* PotionName(int id) {
    static const char* const kNames[] = {"",           "Speed",         "Slowness",        "Haste",
                                         "Mining Fatigue", "Strength",   "Instant Health",  "Instant Damage",
                                         "Jump Boost", "Nausea",        "Regeneration",    "Resistance",
                                         "Fire Resistance", "Water Breathing", "Invisibility", "Blindness",
                                         "Night Vision", "Hunger",      "Weakness",        "Poison",
                                         "Wither",     "Health Boost",  "Absorption",      "Saturation"};
    return id > 0 && id < (int)std::size(kNames) ? kNames[id] : "Effect";
}

void ReadGenerators(JNIEnv* env, jobject world) {
    g_hud.diamond = {};
    g_hud.emerald = {};
    if (!g_fld[loadedEntityList] || !g_fld[posX] || !g_fld[posZ] || !Has(getCustomNameTag) ||
        !g_cls[EntityArmorStand])
        return;
    jobject list = env->GetObjectField(world, g_fld[loadedEntityList]);
    if (Failed(env) || !list) return;
    auto arr = static_cast<jobjectArray>(env->CallObjectMethod(list, g_collToArray));
    if (Failed(env) || !arr) return;
    const jsize n = (std::min)(env->GetArrayLength(arr), (jsize)5000);
    g_hud.entities = n;
    g_hud.stands = g_hud.named = 0;
    // Once per game, a few seconds in, log the floating text Gooseify can see (to check the match).
    const bool logNames = !g_loggedStands && GetTickCount64() - g_gameSince > 8000;
    std::vector<std::string> sample;

    struct Stand {
        double x, z;
        std::string text;
    };
    std::vector<Stand> kinds, tiers, timers;
    for (jsize i = 0; i < n; ++i) {
        if (env->PushLocalFrame(4) != JNI_OK) {
            Failed(env);
            break;
        }
        jobject e = env->GetObjectArrayElement(arr, i);
        if (e && env->IsInstanceOf(e, g_cls[EntityArmorStand])) {
            ++g_hud.stands;
            auto jname = static_cast<jstring>(env->CallObjectMethod(e, g_meth[getCustomNameTag]));
            if (!Failed(env) && jname) {
                std::string s = chat::StripColors(JavaString(env, jname));
                if (!s.empty()) ++g_hud.named;
                if (logNames && !s.empty() && sample.size() < 40 &&
                    std::find(sample.begin(), sample.end(), s) == sample.end())
                    sample.push_back(s);
                if (!s.empty() && s.size() < 40) {
                    Stand st{env->GetDoubleField(e, g_fld[posX]), env->GetDoubleField(e, g_fld[posZ]), s};
                    if (!Failed(env)) {
                        if (s.find("Spawns in") != std::string::npos) timers.push_back(std::move(st));
                        else if (s.find("Tier ") != std::string::npos) tiers.push_back(std::move(st));
                        else if (s.size() <= 20 && (s.find("Diamond") != std::string::npos ||
                                                    s.find("Emerald") != std::string::npos))
                            kinds.push_back(std::move(st));
                    }
                }
            }
        }
        env->PopLocalFrame(nullptr);
    }

    if (logNames) {
        g_loggedStands = true;
        std::string all;
        for (const auto& s : sample) all += (all.empty() ? "" : " | ") + s;
        GLOG("game hud: %d entities, %d armor stands, %d named; %zu type, %zu tier, %zu timer stands. Names: %s", n,
             g_hud.stands, g_hud.named, kinds.size(), tiers.size(), timers.size(), all.c_str());
    }
    auto sameSpot = [](const Stand& a, const Stand& b) { return std::abs(a.x - b.x) < 1.5 && std::abs(a.z - b.z) < 1.5; };
    for (const auto& t : timers) {
        const size_t digit = t.text.find_first_of("0123456789", t.text.find("Spawns in"));
        if (digit == std::string::npos) continue;
        const int secs = std::atoi(t.text.c_str() + digit);
        for (const auto& k : kinds) {
            if (!sameSpot(t, k)) continue;
            Generator& g = k.text.find("Diamond") != std::string::npos ? g_hud.diamond : g_hud.emerald;
            ++g.count;
            if (g.seconds < 0 || secs < g.seconds) g.seconds = secs;
            for (const auto& tr : tiers)
                if (sameSpot(t, tr)) g.tier = tr.text.substr(tr.text.find("Tier ") + 5);
            break;
        }
    }
}

void ReadEffects(JNIEnv* env, ULONGLONG now) {
    g_hud.effects.clear();
    if (!g_fld[thePlayer] || !Has(getActivePotionEffects) || !Has(getPotionID) || !Has(getDuration)) return;
    jobject player = env->GetObjectField(g_mc, g_fld[thePlayer]);
    if (Failed(env) || !player) return;
    jobject coll = env->CallObjectMethod(player, g_meth[getActivePotionEffects]);
    if (Failed(env) || !coll) return;
    auto arr = static_cast<jobjectArray>(env->CallObjectMethod(coll, g_collToArray));
    if (Failed(env) || !arr) return;
    const jsize n = (std::min)(env->GetArrayLength(arr), (jsize)32);
    for (jsize i = 0; i < n; ++i) {
        jobject p = env->GetObjectArrayElement(arr, i);
        if (!p) continue;
        Effect e;
        e.id = env->CallIntMethod(p, g_meth[getPotionID]);
        if (Failed(env)) {
            env->DeleteLocalRef(p);
            continue;
        }
        const int ticks = env->CallIntMethod(p, g_meth[getDuration]);
        if (Failed(env)) {
            env->DeleteLocalRef(p);
            continue;
        }
        int amp = Has(getAmplifier) ? env->CallIntMethod(p, g_meth[getAmplifier]) : 0;
        if (Failed(env)) amp = 0;
        env->DeleteLocalRef(p);
        if (ticks <= 0 || ticks > 20 * 60 * 20) continue;  // over 20 minutes: a lobby effect, not a potion
        e.name = PotionName(e.id);
        e.level = amp + 1;
        e.endsAt = now + (ULONGLONG)ticks * 50;
        g_hud.effects.push_back(std::move(e));
    }
    std::sort(g_hud.effects.begin(), g_hud.effects.end(),
              [](const Effect& a, const Effect& b) { return a.endsAt < b.endsAt; });
}

// Warnings from your own effects: a buff about to run out, or Mining Fatigue from an enemy trap.
void WarnEffects(ULONGLONG now) {
    std::map<int, ULONGLONG> current;
    for (const auto& e : g_hud.effects) current[e.id] = e.endsAt;
    for (const auto& e : g_hud.effects) {
        auto it = g_effectsBefore.find(e.id);
        const bool isNew = it == g_effectsBefore.end();
        if (e.id == 4 && isNew)
            notify::Push(notify::Kind::Trap, "Mining Fatigue", "You walked into a trap", 0xFFAA00);
        const bool watched = e.id == 1 || e.id == 5 || e.id == 8 || e.id == 14;  // speed, strength, jump, invisibility
        // Over 5 s left at the previous read, 5 s or less now.
        if (watched && !isNew && it->second > g_effectsReadAt + 5000 && e.endsAt <= now + 5000)
            notify::Push(notify::Kind::Potion, e.name + " " + std::to_string(e.level) + " ending",
                         "Runs out in 5 seconds", 0x55FFFF);
    }
    g_effectsBefore = std::move(current);
    g_effectsReadAt = now;
}

void UpdateGameHud(JNIEnv* env) {
    const bool inGame = chat::CurrentPlace() == chat::Place::Game;
    if (!inGame) {
        if (g_hud.inGame) {
            g_hud = {};
            g_effectsBefore.clear();  // the next game starts fresh, not diffed against this one
            g_memDiamond = {};
            g_memEmerald = {};
        }
        return;
    }
    if (!g_hud.inGame) {
        g_gameSince = GetTickCount64();
        g_loggedStands = false;
    }
    g_hud.inGame = true;
    const ULONGLONG now = GetTickCount64();
    if (now - g_lastHudRead < 500) return;
    g_lastHudRead = now;
    jobject world = env->GetObjectField(g_mc, g_fld[theWorld]);
    if (Failed(env) || !world) return;
    if (env->PushLocalFrame(32) != JNI_OK) {
        Failed(env);
        return;
    }
    ReadGenerators(env, world);
    RememberOrEstimate(g_hud.diamond, g_memDiamond, true, now);
    RememberOrEstimate(g_hud.emerald, g_memEmerald, false, now);
    ReadEffects(env, now);
    env->PopLocalFrame(nullptr);
    WarnEffects(now);
}
}  // namespace

const TabList& CurrentTab() { return g_tabList; }
const GameHud& CurrentHud() { return g_hud; }

void Tick() {
    JNIEnv* env = jvm::GameEnv();
    if (!env) return;
    // We're not inside a native method, so the JVM never frees our local refs: scope them per frame.
    if (env->PushLocalFrame(64) != JNI_OK) {
        Failed(env);
        return;
    }
    if (!g_resolved) {
        Resolve(env);
        if (g_mc) PrintChat("Loaded. Press Right Shift for the menu.");
    }
    if (g_mc) {
        HandleScreenRequest(env);
        if (g_chatReadable) {
            PollChat(env);
            ApplyTags(env);
        }
        PrintQueued(env);
        crash::Guard("autoplay", [] { autoplay::Tick(); });
        SendQueued(env);
        ReadFramebuffer(env);
        UpdateTab(env);
        crash::Guard("tab list", [&] { UpdateCustomTab(env); });
        crash::Guard("place", [&] { UpdatePlace(env); });
        crash::Guard("titles", [&] { WatchTitles(env); });
        if (g_fld[theWorld]) crash::Guard("game hud", [&] { UpdateGameHud(env); });
    }
    env->PopLocalFrame(nullptr);
}

void Shutdown() {
    JNIEnv* env = jvm::GameEnv();
    if (!env) return;
    // The key binding first, in its own guard, so nothing below can skip it.
    crash::Guard("tab key", [&] {
        env->ExceptionClear();
        if (env->PushLocalFrame(8) != JNI_OK) {
            Failed(env);
            return;
        }
        RestoreTabKey(env);
        env->PopLocalFrame(nullptr);
        if (!g_tabKeyUnbound) RememberTabKey(0);  // restored cleanly: nothing to repair next time
    });
    if (g_mc && g_menuScreen) {
        g_screenRequest = 2;
        env->PushLocalFrame(16);
        HandleScreenRequest(env);
        env->PopLocalFrame(nullptr);
    }
    for (jobject r : g_seenAtLast) env->DeleteGlobalRef(r);
    g_seenAtLast.clear();
    ClearPendingTags(env);
    env->PushLocalFrame(32);
    ClearTab(env);  // put everyone's tab name back
    env->PopLocalFrame(nullptr);
    if (g_mc) env->DeleteGlobalRef(g_mc);
    g_mc = nullptr;
    for (auto& c : g_cls) {
        if (c) env->DeleteGlobalRef(c);
        c = nullptr;
    }
    if (g_list) env->DeleteGlobalRef(g_list);
    g_list = nullptr;
    chat::SetSource(chat::Source::Log);
}

void PrintChat(const std::string& msg) {
    std::lock_guard lock(g_queueMu);
    g_printQueue.push_back(msg);
}

void SendChat(const std::string& msg) {
    std::lock_guard lock(g_queueMu);
    if (g_sendQueue.size() < 8) g_sendQueue.push_back(msg);
}

void SetMenuScreen(bool open) { g_screenRequest = open ? 1 : 2; }

void WindowClosing() { g_closing = true; }

int GameFramebuffer() { return g_framebuffer; }

std::vector<MappingStatus> Mappings() {
    std::vector<MappingStatus> out;
    if (!g_resolved) return out;
    for (int i = 0; i < ClsCount; ++i) out.push_back({kClasses[i].label, g_cls[i] != nullptr});
    for (int i = 0; i < MethCount; ++i) out.push_back({kMethods[i].label, g_meth[i] != nullptr});
    for (int i = 0; i < FldCount; ++i) out.push_back({kFields[i].label, g_fld[i] != nullptr});
    return out;
}

bool ChatReadable() { return g_chatReadable; }

}  // namespace goose::game
