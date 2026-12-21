#include "game/lookup.h"

#include <windows.h>

#include <algorithm>
#include <vector>

#include "game/card.h"
#include "game/chat.h"
#include "game/game.h"
#include "stats/encounters.h"
#include "stats/hypixel.h"

namespace goose::lookup {

namespace {
struct Waiting {
    std::string name;
    ULONGLONG since = 0;
    ULONGLONG gotStats = 0;  // when the stats came, while tag services are still answering; 0 before
};
std::vector<Waiting> g_waiting;
ULONGLONG g_lastPass = 0;
constexpr ULONGLONG kGiveUpMs = 20'000, kTagWaitMs = 3'000;

std::string Lower(std::string s) {
    for (auto& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

// True once there's nothing more to wait for.
bool Ready(Waiting& w, const stats::PlayerStats& s, ULONGLONG now) {
    if (s.state == stats::State::Pending) return now - w.since > kGiveUpMs;
    if (s.state != stats::State::Ok || !s.tagsPending) return true;
    if (!w.gotStats) w.gotStats = now;
    return now - w.gotStats > kTagWaitMs;
}
}  // namespace

void Card(const std::string& name) {
    for (const auto& w : g_waiting)
        if (Lower(w.name) == Lower(name)) return;  // already on its way
    // A failure from before is worth another try when it's asked for by name.
    if (stats::Snapshot({name})[0].state == stats::State::Error) stats::Retry(name);
    else stats::Request(name, stats::Priority::Lobby);
    g_waiting.push_back({name, GetTickCount64()});
}

void Command(const std::string& name) {
    if (name.empty()) game::PrintChat("Type /gs and a player's name for their stats");
    else Card(name);
}

void Tick() {
    if (g_waiting.empty()) return;
    const ULONGLONG now = GetTickCount64();
    if (now - g_lastPass < 100) return;
    g_lastPass = now;
    std::erase_if(g_waiting, [&](Waiting& w) {
        const stats::PlayerStats s = stats::Snapshot({w.name})[0];
        if (!Ready(w, s, now)) {
            stats::Request(w.name, stats::Priority::Lobby);  // again if the service was down or the lobby changed
            return false;
        }
        for (const auto& line : game::card::Lines(s, chat::NowPlaying(), encounters::TimesBefore(s.name, chat::CurrentGameKey())))
            game::PrintChat(line);
        return true;
    });
}

}  // namespace goose::lookup
