// Hub, pregame or game, read from the sidebar scoreboard; in games, the lobby from the tab list.
#include "game/internal.h"

#include <algorithm>
#include <cctype>
#include <regex>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include <windows.h>

#include "game/chat.h"
#include "game/parse.h"
#include "stats/hypixel.h"
#include "stats/session.h"
#include "util/log.h"

namespace goose::game::detail {
using namespace map;

namespace {
// ---- Hub, pregame or game: read from the sidebar -------------------------------------------
ULONGLONG g_lastPlaceCheck = 0;

bool PlaceSupported() {
    return g_fld[theWorld] && Has(getScoreboard) && Has(getObjectiveInDisplaySlot) && Has(getSortedScores) &&
           Has(getPlayersTeam) && Has(scorePlayerName) && Has(formatPlayerName) && g_collToArray;
}

// The sidebar's lines as shown (team prefix + name + suffix), colour codes removed. Empty if none.
// title: the sidebar's own ("BED WARS"), cleaned the same way; "" if it can't be read.
std::vector<std::string> SidebarLines(JNIEnv* env, std::string& title) {
    std::vector<std::string> lines;
    jobject world = env->GetObjectField(g_mc, g_fld[theWorld]);
    if (Failed(env) || !world) return lines;
    jobject board = env->CallObjectMethod(world, g_meth[getScoreboard]);
    if (Failed(env) || !board) return lines;
    jobject objective = env->CallObjectMethod(board, g_meth[getObjectiveInDisplaySlot], 1);  // 1: sidebar
    if (Failed(env) || !objective) return lines;
    if (Has(objectiveTitle)) {
        auto t = static_cast<jstring>(env->CallObjectMethod(objective, g_meth[objectiveTitle]));
        if (!Failed(env) && t) title = chat::SidebarText(JavaString(env, t));
    }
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
                    lines.push_back(chat::SidebarText(JavaString(env, shown)));
                }
            }
        }
        env->PopLocalFrame(nullptr);
    }
    return lines;
}

// Player names in the tab list (real Minecraft names only).
struct TeamMark {
    char color = 0;   // section-sign colour code
    char letter = 0;  // the letter Hypixel puts before the name (R, B, G, Y...)
};
std::unordered_map<std::string, TeamMark> g_teams;  // name -> team, this game

chat::Sidebar g_sidebar;  // as last read

chat::TeamRoster g_roster;  // everyone who has had a team this game

// Someone who is dead has left the list, or has no team in it, but still belongs to theirs.
void Mark(const std::string& name, TeamMark mark) {
    TeamMark& had = g_teams[name];
    if (mark.letter || !had.letter) had = mark;
}

// shops: there may be shop NPCs in the list, to be left out.
std::vector<stats::LobbyPlayer> TabPlayers(JNIEnv* env, bool shops) {
    std::vector<stats::LobbyPlayer> names;
    if (!Has(getNetHandler) || !Has(getPlayerInfoMap) || !Has(getGameProfile) || !Has(profileName)) return names;
    jobject net = env->CallObjectMethod(g_mc, g_meth[getNetHandler]);
    if (Failed(env) || !net) return names;
    jobject infos = env->CallObjectMethod(net, g_meth[getPlayerInfoMap]);
    if (Failed(env) || !infos) return names;
    auto arr = static_cast<jobjectArray>(env->CallObjectMethod(infos, g_collToArray));
    if (Failed(env) || !arr) return names;
    const jsize n = env->GetArrayLength(arr);
    for (jsize i = 0; i < n; ++i) {
        if (env->PushLocalFrame(16) != JNI_OK) break;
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
            // The team's colour, for the overlay's team grouping and stripes.
            if (valid && Has(getPlayerTeam)) {
                jobject team = env->CallObjectMethod(info, g_meth[getPlayerTeam]);
                if (Failed(env)) team = nullptr;
                TeamMark mark;
                if (team) {
                    auto f = static_cast<jstring>(
                        env->CallStaticObjectMethod(g_cls[ScorePlayerTeam], g_meth[formatPlayerName], team, jname));
                    if (!Failed(env) && f) {
                        const std::string formatted = JavaString(env, f);
                        mark = {chat::TeamColorCode(formatted), chat::TeamLetter(formatted)};
                    }
                }
                Mark(s, mark);
                if (shops) g_roster.See(s, mark.letter);
            }
            std::string uuid;
            if (valid && Has(profileId) && Has(uuidToString)) {
                jobject id = env->CallObjectMethod(profile, g_meth[profileId]);
                auto text = !Failed(env) && id ? static_cast<jstring>(env->CallObjectMethod(id, g_meth[uuidToString])) : nullptr;
                if (!Failed(env) && text) uuid = JavaString(env, text);
                std::erase(uuid, '-');
            }
            if (valid) names.push_back({std::move(s), std::move(uuid)});
        }
        env->PopLocalFrame(nullptr);
    }
    const std::string self = session::Self();
    const size_t listed = names.size();
    std::erase_if(names, [&](const auto& p) { return !g_roster.IsPlayer(p.name, g_teams[p.name].letter, self); });
    static size_t lastNpcs = 0;
    if (const size_t npcs = listed - names.size(); npcs != lastNpcs) {
        lastNpcs = npcs;
        GLOG("game: %d in the tab list without a team, taken for NPCs", (int)npcs);
    }
    std::sort(names.begin(), names.end(), [](const auto& a, const auto& b) { return a.name < b.name; });
    // Sorted, so an unchanged list compares equal.
    return names;
}

// A duel whose type isn't recognised shows overall Duels stats. Its sidebar goes in the log, once per
// server, so the wording can be added.
void LogDuel(const chat::Sidebar& s, const std::vector<std::string>& lines) {
    static std::string logged;
    if (s.mode != stats::GameMode::Duels || s.place != chat::Place::Game || s.duel || s.serverId == logged) return;
    logged = s.serverId;
    for (const auto& l : lines)
        if (l.find(": ") != std::string::npos) GLOG("unknown duel, sidebar line: %s", l.c_str());
}

}  // namespace

bool IsGamePlayer(const std::string& name, const std::string& formatted) {
    return chat::CurrentPlace() != chat::Place::Game || g_roster.IsPlayer(name, chat::TeamLetter(formatted), session::Self());
}

const chat::Sidebar& LastSidebar() { return g_sidebar; }

void UpdatePlace(JNIEnv* env) {
    if (!PlaceSupported()) return;
    const ULONGLONG now = GetTickCount64();
    static bool eager = false;  // a game may start any moment, or has and its players aren't known yet
    if (!TakeTurn(now, g_lastPlaceCheck, eager ? 250 : 1000)) return;
    g_lastPlaceCheck = now;

    std::string title;
    const auto lines = SidebarLines(env, title);
    const chat::Sidebar sidebar = chat::ReadSidebar(lines, title);
    const chat::Place place = sidebar.place;
    static std::unordered_set<std::string> seenTitles;  // logged once each, to check the wording
    if (!title.empty() && seenTitles.size() < 30 && seenTitles.insert(title).second) GLOG("sidebar title: %s", title.c_str());
    LogDuel(sidebar, lines);
    if (sidebar.foreign && g_sidebar.foreign) {
        static bool told = false;
        if (!std::exchange(told, true)) {
            PrintChat("Hypixel isn't in English here, and Gooseify only reads English. Change it with /language.");
            GLOG("the sidebar isn't in English");
        }
    }
    g_sidebar = sidebar;
    static std::string teamsServer;  // where g_teams is from
    if (place == chat::Place::Hub || place == chat::Place::Pregame || (!sidebar.serverId.empty() && sidebar.serverId != teamsServer)) {
        g_teams.clear();
        g_roster.Clear();
        teamsServer = sidebar.serverId;
    }
    chat::SetPlace(place, sidebar.serverId, sidebar.mode, sidebar.duel, sidebar.teamMode, sidebar.bedwars,
                   !sidebar.dream && !sidebar.privateGame);
    // For a moment after the game starts the tab list still holds the scrambled pregame names
    // (random 10-character names); wait for the real ones before using it.
    // Once none of the names the game started with is left (yours isn't scrambled, so one may stay),
    // the list is the real one; 3 s in, it's used regardless.
    // The scrambled names are kept from the pregame lobby, only to tell when they're gone: usually the real ones
    // are there by the time the game is seen to have started.
    static ULONGLONG gameSince = 0, namesAt = 0;
    static std::vector<std::string> startNames;  // sorted, as TabPlayers returns them
    static std::string startServer;
    static bool handedOver = false;
    eager = place == chat::Place::Pregame;
    if (place != chat::Place::Game) {
        if (place != chat::Place::Unknown) gameSince = 0, handedOver = false;
        if (place == chat::Place::Hub) startNames.clear();
        if (place == chat::Place::Pregame && (now - namesAt >= 1000 || startServer != sidebar.serverId)) {
            namesAt = now;
            startServer = sidebar.serverId;
            startNames.clear();
            for (const auto& p : TabPlayers(env, false)) startNames.push_back(p.name);
            g_teams.clear();  // of scrambled names
        }
    } else {
        // Bed Wars, and its duels: the only games with shop NPCs, and a letter on every player.
        const bool shops = sidebar.mode == stats::GameMode::Bedwars || std::string(stats::DuelId(sidebar.duel)) == "bedwars";
        if (!shops) g_roster.Clear();
        const auto players = TabPlayers(env, shops);
        if (!gameSince || (!sidebar.serverId.empty() && startServer != sidebar.serverId)) {
            gameSince = now;
            handedOver = false;
            if (startServer != sidebar.serverId) startNames.clear();  // from another game
            startServer = sidebar.serverId;
            if (startNames.empty()) for (const auto& p : players) startNames.push_back(p.name);
        }
        // Your own name is never scrambled, and your party's may not be; every other starting name must be gone, and the new list
        // about as long as the old one (not caught halfway through the swap).
        const std::string self = session::Self();
        size_t same = 0;
        for (const auto& p : players)
            if (p.name != self && !chat::InParty(p.name)) same += std::binary_search(startNames.begin(), startNames.end(), p.name);
        const bool swapped = startNames.size() >= 2 && same == 0 && players.size() + 1 >= startNames.size();
        // Without teams yet, the shop NPCs couldn't be told from players.
        if (now - gameSince >= 3000 || (swapped && (g_roster.Known() || !shops))) {
            if (!std::exchange(handedOver, true)) GLOG("game: players known %d ms after the start was seen", (int)(now - gameSince));
            chat::SetPlayersFromTab(players);
        }
        eager = !handedOver;
    }
}

}  // namespace goose::game::detail

namespace goose::game {
char TeamColor(const std::string& name) {
    const auto it = detail::g_teams.find(name);
    return it == detail::g_teams.end() ? 0 : it->second.color;
}
char TeamLetter(const std::string& name) {
    const auto it = detail::g_teams.find(name);
    return it == detail::g_teams.end() ? 0 : it->second.letter;
}
}  // namespace goose::game
