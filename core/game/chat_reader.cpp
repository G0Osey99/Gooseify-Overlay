// Reads new lines from the game's chat list and feeds them to chat::OnMessage, hides the answers
// to Gooseify's own /locraw, and puts [FKDR] tags in front of player chat lines.
#include "game/internal.h"

#include <regex>
#include <unordered_set>
#include <vector>

#include <windows.h>

#include "config.h"
#include "game/autoplay.h"
#include "game/card.h"
#include "game/chat.h"
#include "game/parse.h"
#include "stats/hypixel.h"
#include "stats/notes.h"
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
    bool ask;  // look them up; else only what's already known is shown
};
std::vector<PendingTag> g_pendingTags;
ULONGLONG g_lastTagPass = 0;
constexpr ULONGLONG kTagWaitMs = 20'000;
constexpr size_t kMaxPendingTags = 100;

bool TagsSupported() {
    return g_fld[lineString] && g_fld[scrollPos] && Has(refreshChat) && Has(appendSibling) &&
           Has(newChatComponentText) && Has(getChatComponent);
}

void ConsiderForTag(JNIEnv* env, jobject line, const std::string& text) {
    if (!Cfg().chatTags || !TagsSupported() || g_pendingTags.size() >= kMaxPendingTags) return;
    const std::string name = chat::ChatSender(chat::StripColors(text));
    if (name.empty()) return;
    bool ask = true;
    if (!chat::PrivateChat(chat::StripColors(text))) {
        // Hypixel scrambles names in pregame lobbies, so its public chat has nobody to look up there.
        const chat::Place place = chat::CurrentPlace();
        if (place == chat::Place::Pregame) return;
        // Everyone who talks in a hub would cost one of Hypixel's requests, which your next lobby needs.
        if (place != chat::Place::Game && !Cfg().chatTagsInHubs) {
            const auto known = stats::Snapshot({name})[0];
            if (known.state != stats::State::Ok && known.state != stats::State::Nicked && !notes::OwnTag(known)) return;
            ask = false;
        }
    }
    if (ask) stats::Request(name);
    g_pendingTags.push_back({env->NewGlobalRef(line), name, GetTickCount64() + kTagWaitMs, ask});
}

std::string ChatTag(const stats::PlayerStats& s) {
    const std::string dark = "\xC2\xA7" "8";
    // Your own note goes last, next to the name.
    const std::string own = card::OwnTag(s);
    const std::string end = (own.empty() ? "" : own + " ") + "\xC2\xA7" "r";
    if (s.state == stats::State::Nicked) return dark + "[" + "\xC2\xA7" "c" "NICK" + dark + "] " + end;
    if (s.state != stats::State::Ok) return end;  // no stats to show, only the note
    const stats::Playing now = chat::NowPlaying();
    char ratio[32];
    snprintf(ratio, sizeof ratio, "%.2f", s.Ratio(now));
    return dark + "[" + card::RatioColor(now.mode, s.Ratio(now)) + ratio + dark + "] " + end;
}

// The tag, then the line. With a hover text on the tag alone, they're side by side in an empty component:
// what's added to a component takes on its style, so the line would get the hover text too.
jobject Tagged(JNIEnv* env, const stats::PlayerStats& s, jobject original) {
    auto text = [&](const std::string& t) {
        return env->NewObject(g_cls[ChatComponentText], g_meth[newChatComponentText], env->NewStringUTF(t.c_str()));
    };
    jobject tag = text(ChatTag(s));
    if (Failed(env) || !tag) return nullptr;
    jobject whole = tag;
    if (g_fld[showText] && Has(newHoverEvent) && Has(getChatStyle) && Has(setChatHoverEvent)) {
        jobject action = env->GetStaticObjectField(g_cls[HoverAction], g_fld[showText]);
        jobject about = Failed(env) || !action ? nullptr : text(card::Hover(s, chat::NowPlaying()));
        jobject hover = Failed(env) || !about ? nullptr : env->NewObject(g_cls[HoverEvent], g_meth[newHoverEvent], action, about);
        jobject style = Failed(env) || !hover ? nullptr : env->CallObjectMethod(tag, g_meth[getChatStyle]);
        jobject root = Failed(env) || !style ? nullptr : text("");
        if (!Failed(env) && root) {
            env->CallObjectMethod(style, g_meth[setChatHoverEvent], hover);
            if (!Failed(env)) {
                env->CallObjectMethod(root, g_meth[appendSibling], tag);
                if (!Failed(env)) whole = root;
            }
        }
    }
    env->CallObjectMethod(whole, g_meth[appendSibling], original);  // returns itself
    return Failed(env) ? nullptr : whole;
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
            if (p.ask && s.state == stats::State::Pending) stats::Request(p.name);  // tries again if the service was down
            if (p.ask && s.state != stats::State::Error && s.state != stats::State::NoKey && now <= p.expires) continue;
            if (!notes::OwnTag(s)) {
                DropTag(env, p);
                continue;
            }  // else your note shows without them
        }
        if (!canApply) {
            if (now > p.expires + 60'000) DropTag(env, p);  // scrolled up for over a minute: give up
            continue;
        }
        if (env->PushLocalFrame(24) != JNI_OK) {
            Failed(env);
            break;
        }
        jobject original = env->GetObjectField(p.line, g_fld[lineString]);
        if (!Failed(env) && original) {
            if (jobject tagged = Tagged(env, s, original)) {
                env->SetObjectField(p.line, g_fld[lineString], tagged);
                if (!Failed(env)) ++applied;
            }
        }
        env->PopLocalFrame(nullptr);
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
    // Called every frame, so a long gap is the game hanging, as it does when it loads a world.
    static ULONGLONG last = 0, stalledUntil = 0;
    const ULONGLONG now = GetTickCount64();
    if (last && now - last > 300) stalledUntil = now + 1000;
    last = now;
    chat::SetStalled(now < stalledUntil);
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
                    if (chat::StripColors(s).rfind("[Gooseify] ", 0) == 0) {
                        // Our own line: not news, and a player's tag quoted in it mustn't set anything off.
                    } else if (g_listRemove && autoplay::OnLocraw(chat::StripColors(s))) {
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
