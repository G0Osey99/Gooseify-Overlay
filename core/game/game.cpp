#include "game/game.h"

#include <jni.h>

#include <atomic>
#include <cstdio>
#include <deque>
#include <mutex>
#include <algorithm>
#include <cctype>
#include <regex>
#include <unordered_map>
#include <unordered_set>

#include <windows.h>

#include "config.h"
#include "game/chat.h"
#include "game/jvm.h"
#include "game/mappings.h"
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
jmethodID g_listSize = nullptr, g_listGet = nullptr;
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

void Resolve(JNIEnv* env) {
    g_resolved = true;
    const jvm::Naming naming = jvm::Probe().naming;
    const bool srg = naming == jvm::Naming::McpSrg;
    if (naming != jvm::Naming::Mcp && !srg) {
        GLOG("game layer: naming scheme '%s' has no mapping table yet", jvm::Name(naming));
        return;
    }

    for (int i = 0; i < ClsCount; ++i) {
        if (jclass c = jvm::LoadGameClass(env, kClasses[i].mcp)) {
            g_cls[i] = static_cast<jclass>(env->NewGlobalRef(c));
            env->DeleteLocalRef(c);
        }
    }
    for (int i = 0; i < MethCount; ++i) {
        const auto& m = kMethods[i];
        if (!g_cls[m.owner]) continue;
        const char* name = srg ? m.srg : m.mcp;
        g_meth[i] = m.isStatic ? env->GetStaticMethodID(g_cls[m.owner], name, m.desc)
                               : env->GetMethodID(g_cls[m.owner], name, m.desc);
        if (Failed(env)) g_meth[i] = nullptr;
    }
    for (int i = 0; i < FldCount; ++i) {
        const auto& f = kFields[i];
        if (!g_cls[f.owner]) continue;
        g_fld[i] = env->GetFieldID(g_cls[f.owner], srg ? f.srg : f.mcp, f.desc);
        if (Failed(env)) g_fld[i] = nullptr;
    }

    jclass list = env->FindClass("java/util/List");
    g_list = static_cast<jclass>(env->NewGlobalRef(list));
    g_listSize = env->GetMethodID(list, "size", "()I");
    g_listGet = env->GetMethodID(list, "get", "(I)Ljava/lang/Object;");
    env->DeleteLocalRef(list);
    jclass coll = env->FindClass("java/util/Collection");
    g_collToArray = env->GetMethodID(coll, "toArray", "()[Ljava/lang/Object;");
    env->DeleteLocalRef(coll);

    int ok = 0, total = ClsCount + MethCount + FldCount;
    for (auto c : g_cls) ok += c != nullptr;
    for (auto m : g_meth) ok += m != nullptr;
    for (auto f : g_fld) ok += f != nullptr;
    GLOG("game layer: %d/%d mappings resolved (%s names)", ok, total, srg ? "SRG" : "MCP");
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
                    fresh.emplace_back(JavaString(env, text), counter);
                    // A tagging failure must never stop chat from being read (/who, kills, game end).
                    crash::Guard("chat tags", [&] { ConsiderForTag(env, line, fresh.back().first); });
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
        auto jname = profile && !Failed(env) ? static_cast<jstring>(env->CallObjectMethod(profile, g_meth[profileName]))
                                             : nullptr;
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
    static ULONGLONG gameSince = 0;
    if (place != chat::Place::Game) {
        gameSince = 0;
    } else {
        if (!gameSince) gameSince = now;
        if (now - gameSince >= 3000) chat::SetPlayersFromTab(TabNames(env));
    }
}

// ---- Gooseify's own tab list -----------------------------------------------------------------
// While the tab key is held we read the player list and the UI draws it. The game's own list is
// hidden by clearing the key binding's "pressed" flag: the game only sets it on key events, and
// only draws its list while it reads as pressed. This works the same on any client.
TabList g_tabList;
ULONGLONG g_lastTabRead = 0;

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
        rows.push_back(std::move(r));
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
    if (!Has(getStringWidth) || !g_fld[fontRendererObj] || !g_fld[guiScale] || !g_fld[displayWidth] ||
        !g_fld[displayHeight] || t.players.empty())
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
    for (const auto& p : t.players) {
        nameW = (std::max)(nameW, textWidth(p.formatted));
        if (p.health >= 0) scoreW = (std::max)(scoreW, textWidth(" " + std::to_string(p.health)));
    }
    const int count = (int)t.players.size();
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

void UpdateCustomTab(JNIEnv* env) {
    g_tabList.visible = false;
    if (Cfg().tabMode != 2 || !CustomTabSupported()) return;
    jobject settings = env->GetObjectField(g_mc, g_fld[gameSettings]);
    if (Failed(env) || !settings) return;
    jobject bind = env->GetObjectField(settings, g_fld[keyBindPlayerList]);
    if (Failed(env) || !bind) return;
    const int vk = VirtualKey(env->CallIntMethod(bind, g_meth[getKeyCode]));
    if (Failed(env) || !vk || !(GetAsyncKeyState(vk) & 0x8000) || !GameInFront()) return;
    jobject screen = env->GetObjectField(g_mc, g_fld[currentScreen]);
    if (Failed(env) || screen) return;  // the game doesn't show its list over a screen either
    jobject world = env->GetObjectField(g_mc, g_fld[theWorld]);
    if (Failed(env) || !world) return;

    if (env->GetBooleanField(bind, g_fld[keyPressed])) env->SetBooleanField(bind, g_fld[keyPressed], JNI_FALSE);
    if (Failed(env)) return;
    g_tabList.visible = true;
    const ULONGLONG now = GetTickCount64();
    if (now - g_lastTabRead < 100 && !g_tabList.players.empty()) return;
    g_lastTabRead = now;
    ReadTabList(env, world);
    ComputeCover(env, settings);
}
}  // namespace

const TabList& CurrentTab() { return g_tabList; }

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
        ReadFramebuffer(env);
        UpdateTab(env);
        crash::Guard("tab list", [&] { UpdateCustomTab(env); });
        crash::Guard("place", [&] { UpdatePlace(env); });
    }
    env->PopLocalFrame(nullptr);
}

void Shutdown() {
    JNIEnv* env = jvm::GameEnv();
    if (!env) return;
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

void SetMenuScreen(bool open) { g_screenRequest = open ? 1 : 2; }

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
