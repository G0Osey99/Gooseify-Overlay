#include "game/autoplay.h"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <mutex>

#include <nlohmann/json.hpp>

#include "config.h"
#include "game/chat.h"
#include "game/game.h"
#include "util/log.h"

namespace goose::autoplay {

namespace {
std::mutex g_mu;
ULONGLONG g_ggAt = 0, g_glAt = 0, g_requeueAt = 0;  // GetTickCount64 to send at; 0 = nothing pending
bool g_menuOpen = false;
bool g_ggSent = false, g_glSent = false, g_requeueSent = false;  // this game
std::string g_mode;          // from /locraw, lower case: "bedwars_eight_one"; empty if unknown
std::string g_modeServer;    // the server g_mode was read on
ULONGLONG g_locrawAskedAt = 0;
std::string g_locrawServer;  // the server we last asked on, so we ask once per server
chat::Place g_lastPlace = chat::Place::Unknown;
ULONGLONG g_placeSince = 0;  // when the place last changed

constexpr ULONGLONG kChatDelayMs = 1000;  // after the trigger, so the line doesn't land in the same tick

// "gg" as typed in the menu, for everyone to see. During a Bed Wars game with teams, all chat only
// reaches your team and /shout is what everyone sees.
std::string ToEveryone(const std::string& text, bool playing) {
    if (text.empty()) return {};
    if (text[0] == '/') return text;
    return (playing && chat::CurrentMode() == stats::GameMode::Bedwars && chat::TeamMode() ? "/shout " : "/ac ") + text;
}

// Requeue knows Bed Wars' modes only; from any other game it would send you to the last of those.
// Other games read as a hub with Bed Wars' mode, so there must have been a game here too.
bool InBedWars() { return chat::CurrentMode() == stats::GameMode::Bedwars && chat::GameHere(); }

// You're in the menu as the requeue would be made: not this game. g_mu held.
bool MenuInTheWay() {
    if (!g_menuOpen) return false;
    g_requeueSent = true;
    game::PrintChat("Not requeueing: the menu is open.");
    return true;
}

// Whether g_mode is this server's, not one from an earlier game.
bool ModeKnown() { return !g_mode.empty() && g_modeServer == chat::CurrentGameKey(); }

std::string Lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    return s;
}
}  // namespace

void GameStarted() {
    std::lock_guard lock(g_mu);
    g_ggSent = g_requeueSent = false;
    g_ggAt = g_requeueAt = 0;
    if (Cfg().autoGL && !g_glSent) g_glAt = GetTickCount64() + kChatDelayMs;
}

void GameEnded() {
    std::lock_guard lock(g_mu);
    const ULONGLONG now = GetTickCount64();
    if (chat::CurrentPlace() == chat::Place::Hub && !chat::GameHere()) return;  // a game Gooseify doesn't cover
    if (Cfg().autoGG && !g_ggSent && !g_ggAt) g_ggAt = now + kChatDelayMs;
    if (Cfg().autoRequeue && InBedWars() && !g_requeueSent && !g_requeueAt && !MenuInTheWay()) {
        g_requeueAt = now + (ULONGLONG)(Cfg().requeueDelay * 1000);
        if (ModeKnown())
            game::PrintChat("Requeueing into " + ModeName(g_mode) + " in " + std::to_string((int)Cfg().requeueDelay) +
                            " s. Open the menu to cancel.");
    }
}

void Eliminated() {
    std::lock_guard lock(g_mu);
    if (!Cfg().autoRequeue || !Cfg().requeueOnElimination || !InBedWars() || g_requeueSent || g_requeueAt || MenuInTheWay()) return;
    g_requeueAt = GetTickCount64() + (ULONGLONG)(Cfg().requeueDelay * 1000);
    if (ModeKnown())
        game::PrintChat("Requeueing into " + ModeName(g_mode) + " in " + std::to_string((int)Cfg().requeueDelay) +
                        " s. Open the menu to cancel.");
}

void LeftServer() {
    std::lock_guard lock(g_mu);
    g_ggAt = g_glAt = g_requeueAt = 0;
    g_ggSent = g_glSent = g_requeueSent = false;
}

void SetMenuOpen(bool open) {
    std::lock_guard lock(g_mu);
    g_menuOpen = open;
    if (!open || !g_requeueAt) return;
    g_requeueAt = 0;
    g_requeueSent = true;  // not again this game
    game::PrintChat("Requeue cancelled.");
}

bool OnLocraw(const std::string& plain) {
    if (plain.empty() || plain[0] != '{' || plain.find("\"server\"") == std::string::npos) return false;
    std::string gametype, mode;
    try {
        const auto j = nlohmann::json::parse(plain);
        gametype = j.value("gametype", "");
        mode = j.value("mode", "");
    } catch (...) {
        return false;
    }
    std::lock_guard lock(g_mu);
    const bool ours = g_locrawAskedAt && GetTickCount64() - g_locrawAskedAt < 10'000;
    if (ours) g_locrawAskedAt = 0;
    if (gametype == "BEDWARS" && !mode.empty() && mode != "LOBBY") {
        g_mode = Lower(mode);
        g_modeServer = g_locrawServer;
        if (ours) chat::SetBedwarsMode(stats::BedwarsModeFrom(g_mode));
        GLOG("locraw: mode %s", g_mode.c_str());
    }
    return ours;
}

void Tick() {
    const ULONGLONG now = GetTickCount64();
    const chat::Place place = chat::CurrentPlace();
    std::vector<std::string> send;
    {
        std::lock_guard lock(g_mu);
        // Ask the server which mode this is once per pregame or game server, so requeue knows what
        // to /play. Only when game chat is readable, so the answer can be hidden.
        // Waits 2 s after arriving, since an early ask can be answered by the server you came from.
        static std::string lastServer;
        const std::string server = chat::CurrentGameKey();
        if (place != g_lastPlace || server != lastServer || chat::Arriving()) {
            g_lastPlace = place;
            lastServer = server;
            g_placeSince = now;
        }
        const bool inBedWars = chat::CurrentMode() == stats::GameMode::Bedwars && (place == chat::Place::Pregame || place == chat::Place::Game);
        if (Cfg().autoRequeue && inBedWars && game::ChatReadable() && !server.empty() && server != g_locrawServer &&
            now - g_placeSince >= 2000) {
            g_locrawServer = server;
            g_locrawAskedAt = now;
            send.push_back("/locraw");
        }

        if (g_glAt && now >= g_glAt) {
            g_glAt = 0;
            g_glSent = true;
            if (auto s = ToEveryone(Cfg().glText, true); !s.empty()) send.push_back(s);
        }
        if (g_ggAt && now >= g_ggAt) {
            g_ggAt = 0;
            g_ggSent = true;
            if (auto s = ToEveryone(Cfg().ggText, false); !s.empty()) send.push_back(s);
        }
        if (g_requeueAt && now >= g_requeueAt) {
            g_requeueAt = 0;
            g_requeueSent = true;
            if (!Cfg().autoRequeue) {
                // turned off while it was pending
            } else if (!ModeKnown()) {
                game::PrintChat("Can't requeue: the mode isn't known yet.");
            } else {
                send.push_back("/play " + g_mode);
            }
        }
    }
    for (const auto& s : send) game::SendChat(s);
}

std::string Mode() {
    std::lock_guard lock(g_mu);
    return g_mode;
}

std::string ModeName(const std::string& mode) {
    static const std::pair<const char*, const char*> kNames[] = {
        {"bedwars_eight_one", "Solo"},       {"bedwars_eight_two", "Doubles"},
        {"bedwars_four_three", "3v3v3v3"},   {"bedwars_four_four", "4v4v4v4"},
        {"bedwars_two_four", "4v4"},
    };
    for (const auto& [id, name] : kNames)
        if (mode == id) return name;
    return mode;
}

}  // namespace goose::autoplay
