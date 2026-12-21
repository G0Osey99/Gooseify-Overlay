// Tab mode 1: the game's own tab list with [stars] and FKDR (or the current mode's ratio) added to each name.
#include "game/internal.h"

#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <windows.h>

#include "config.h"
#include "game/chat.h"
#include "stats/hypixel.h"
#include "stats/notes.h"

namespace goose::game::detail {
using namespace map;

namespace {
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

}  // namespace

// The colour changes at the steps set on the menu's Overlay page, as in Gooseify's own tables.
const char* RatioColor(stats::GameMode mode, double v) {
    const auto& s = mode == stats::GameMode::SkyWars ? Cfg().kdrSteps : mode == stats::GameMode::Duels ? Cfg().wlrSteps : Cfg().fkdrSteps;
    return v < s[0] ? "\xC2\xA7" "7" : v < s[1] ? "\xC2\xA7" "f" : v < s[2] ? "\xC2\xA7" "e" : v < s[3] ? "\xC2\xA7" "6" : "\xC2\xA7" "c";
}

const char* StarColor(stats::GameMode mode, double stars) {
    const auto& s = mode == stats::GameMode::SkyWars ? Cfg().skyStarSteps : Cfg().starSteps;
    return stars < s[0] ? "\xC2\xA7" "7" : stars < s[1] ? "\xC2\xA7" "f" : stars < s[2] ? "\xC2\xA7" "6" : stars < s[3] ? "\xC2\xA7" "b" : "\xC2\xA7" "d";
}

std::string OwnTagText(const stats::PlayerStats& s) {
    const stats::Tag* t = notes::OwnTag(s);
    if (!t) return {};
    const char color = t->color == 0xFF5555 ? 'c' : t->color == 0x55FF55 ? 'a' : 'b';
    return std::string("\xC2\xA7") + color + "[" + t->shortText + "]";
}

namespace {

std::string TabText(const stats::PlayerStats& s, const std::string& formattedName) {
    const std::string gray = "\xC2\xA7" "7", reset = "\xC2\xA7" "r";
    std::string own = OwnTagText(s);
    if (!own.empty()) own = " " + own;
    if (s.state == stats::State::Nicked) return formattedName + " " + "\xC2\xA7" "c" "NICK" + own;
    if (s.state != stats::State::Ok) return formattedName + own;
    const stats::Playing now = chat::NowPlaying();
    char ratio[32];
    snprintf(ratio, sizeof ratio, "%.2f", s.Ratio(now));
    const std::string after = reset + formattedName + " " + RatioColor(now.mode, s.Ratio(now)) + ratio + own;
    if (now.mode == stats::GameMode::Duels) {  // no stars there: the title, if they have one
        const stats::DuelTitle title = stats::TitleFor(now.duel, s.duels.Of(now.duel).wins);
        return title.text.empty() ? after : gray + "[" + "\xC2\xA7" + title.color + title.text + gray + "] " + after;
    }
    const double stars = s.Experience(now);
    return gray + "[" + StarColor(now.mode, stars) + std::to_string((int)stars) + "\xE2\x9C\xAB" + gray + "] " + after;  // U+272B is Hypixel's star glyph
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

}  // namespace

void ClearTab(JNIEnv* env) {
    for (auto& [name, e] : g_tab) ReleaseTab(env, e, true);
    g_tab.clear();
}

namespace {

bool TabSupported() {
    return Has(getNetHandler) && Has(getPlayerInfoMap) && Has(getGameProfile) && Has(profileName) &&
           Has(getPlayerTeam) && Has(getDisplayName) && Has(setDisplayName) && Has(formatPlayerName) &&
           Has(newChatComponentText) && g_collToArray;
}

}  // namespace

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
        if (s.state != stats::State::Ok && s.state != stats::State::Nicked && !notes::OwnTag(s)) continue;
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

}  // namespace goose::game::detail
