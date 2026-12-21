// Reads new lines from the game's chat list and feeds them to chat::OnMessage, hides the answers
// to Gooseify's own /locraw, and puts [FKDR] tags in front of player chat lines.
#include "game/internal.h"

#include <regex>
#include <unordered_set>
#include <vector>

#include <windows.h>

#include "config.h"
#include "game/autoplay.h"
#include "game/chat.h"
#include "stats/hypixel.h"
#include "util/crash.h"

namespace goose::game::detail {
using namespace map;

namespace {
// Chat polling state: newest line counter we've handled, and the lines at that counter.
bool g_chatPrimed = false;
int g_lastCounter = -1;
std::vector<jobject> g_seenAtLast;

bool SeenAtLast(JNIEnv* env, jobject line) {
    for (jobject seen : g_seenAtLast)
        if (env->IsSameObject(seen, line)) return true;
    return false;
}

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

}  // namespace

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

namespace {

void ClearPendingTags(JNIEnv* env) {
    for (auto& p : g_pendingTags) DropTag(env, p);
    g_pendingTags.clear();
}

}  // namespace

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

void ShutdownChatReader(JNIEnv* env) {
    for (jobject r : g_seenAtLast) env->DeleteGlobalRef(r);
    g_seenAtLast.clear();
    ClearPendingTags(env);
}

}  // namespace goose::game::detail
