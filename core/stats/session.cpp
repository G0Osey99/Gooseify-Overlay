#include "stats/session.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <ctime>
#include <fstream>
#include <mutex>
#include <nlohmann/json.hpp>
#include <thread>

#include "stats/quests.h"
#include "util/log.h"
#include "util/threads.h"
#include "util/crash.h"

#include <windows.h>
#include "util/paths.h"

namespace goose::session {

namespace {
constexpr long long kRefreshSec = 90;            // periodic refresh
constexpr long long kAfterEventSec = 5;          // Hypixel saves stats shortly after a game ends
constexpr long long kResumeWithinSec = 2 * 3600; // re-injecting within 2 h continues the session

std::mutex g_mu;
std::condition_variable g_cv;
std::atomic<bool> g_running{false};
std::thread g_thread;

std::string g_self;
bool g_haveBase = false;
stats::BedwarsStats g_base, g_current;
long long g_startedAt = 0, g_lastFetch = 0, g_lastOk = 0, g_refreshAt = 0;  // unix seconds
std::string g_status = "waiting for your username";

// Live counting. g_gameStart is what the HUD showed when this game began; while Hypixel hasn't
// saved the game yet, gameStart + live is ahead of the API, and once it has, the API is.
struct Counts {
    int finals = 0, finalDeaths = 0, beds = 0, bedsLost = 0;
};
Counts g_gameStart, g_live;
bool g_inGame = false;

Counts Effective() {  // g_mu held
    Counts c;
    c.finals = std::max(g_current.finals, g_gameStart.finals + g_live.finals);
    c.finalDeaths = std::max(g_current.finalDeaths, g_gameStart.finalDeaths + g_live.finalDeaths);
    c.beds = std::max(g_current.beds, g_gameStart.beds + g_live.beds);
    c.bedsLost = std::max(g_current.bedsLost, g_gameStart.bedsLost + g_live.bedsLost);
    return c;
}

long long Now() { return (long long)std::time(nullptr); }
std::filesystem::path SessionFile() { return paths::DataDir() / L"session.json"; }

nlohmann::json ToJson(const stats::BedwarsStats& s) {
    return {{"finals", s.finals}, {"finalDeaths", s.finalDeaths}, {"wins", s.wins}, {"losses", s.losses},
            {"beds", s.beds},     {"bedsLost", s.bedsLost},       {"stars", s.stars}};
}

stats::BedwarsStats FromJson(const nlohmann::json& j) {
    stats::BedwarsStats s;
    s.state = stats::State::Ok;
    s.finals = j.value("finals", 0);
    s.finalDeaths = j.value("finalDeaths", 0);
    s.wins = j.value("wins", 0);
    s.losses = j.value("losses", 0);
    s.beds = j.value("beds", 0);
    s.bedsLost = j.value("bedsLost", 0);
    s.stars = j.value("stars", 0.0);
    return s;
}

void Save() {  // g_mu held
    nlohmann::json j = {{"player", g_self}, {"startedAt", g_startedAt}, {"lastSeen", Now()}, {"base", ToJson(g_base)}};
    if (!paths::WriteAtomic(SessionFile(), j.dump(2))) GLOG("couldn't save session.json");
}

// A session saved by an earlier injection, if it's for this player and recent enough.
bool TryResume() {  // g_mu held
    std::ifstream in(SessionFile());
    if (!in) return false;
    auto j = nlohmann::json::parse(in, nullptr, false);
    if (!j.is_object() || j.value("player", "") != g_self || Now() - j.value("lastSeen", 0LL) > kResumeWithinSec ||
        !j.contains("base"))
        return false;
    g_base = FromJson(j["base"]);
    g_startedAt = j.value("startedAt", Now());
    return true;
}

void Loop() {
    while (g_running) {
        std::string self;
        {
            std::unique_lock lock(g_mu);
            g_cv.wait_for(lock, std::chrono::seconds(1));
            if (!g_running) break;
            const long long now = Now();
            const bool due = g_lastFetch == 0 || now - g_lastFetch >= kRefreshSec || (g_refreshAt && now >= g_refreshAt);
            if (g_self.empty() || !due) continue;
            self = g_self;
            g_lastFetch = now;
            g_refreshAt = 0;
        }

        std::string questsJson;
        stats::BedwarsStats s = stats::LookupNow(self, &questsJson);
        if (s.state == stats::State::Ok) quests::Update(questsJson);  // outside g_mu: may fetch the quest list
        std::lock_guard lock(g_mu);
        if (s.state != stats::State::Ok) {
            g_status = s.state == stats::State::NoKey ? "add your Hypixel API key in the menu" : "couldn't load stats: " + s.error;
            if (s.state == stats::State::NoKey) g_lastFetch = 0;  // retry as soon as a key is saved
            continue;
        }
        if (!g_haveBase) {
            const bool resumed = TryResume();
            if (!resumed) {
                g_base = s;
                g_startedAt = Now();
            }
            g_haveBase = true;
            GLOG("session %s for %s", resumed ? "resumed" : "started", self.c_str());
        }
        GLOG("session refresh: finals %d/%d, wins %d/%d, beds %d/%d", s.finals, s.finalDeaths, s.wins, s.losses, s.beds,
             s.bedsLost);
        g_current = s;
        g_lastOk = Now();
        g_status.clear();
        Save();
    }
}
}  // namespace

void Start() {
    if (g_running.exchange(true)) return;
    g_thread = std::thread([] {
        crash::InstallTerminateHandler();
        while (g_running && !crash::Guard("session thread", Loop)) Sleep(1000);  // restart after a logged error
    });
    threads::Track(&g_thread);
}

void Stop() {
    g_running = false;
    g_cv.notify_all();
    if (g_thread.joinable()) g_thread.join();
}

void SetSelf(const std::string& name) {
    std::lock_guard lock(g_mu);
    if (g_self == name) return;
    g_self = name;
    g_haveBase = false;
    g_lastFetch = 0;
    g_status = "loading your stats";
    g_cv.notify_all();
}

void Refresh() {
    std::lock_guard lock(g_mu);
    g_refreshAt = Now() + kAfterEventSec;
}

void Reset() {
    std::lock_guard lock(g_mu);
    if (!g_haveBase) return;
    const Counts eff = Effective();
    g_base = g_current;
    g_base.finals = eff.finals;
    g_base.finalDeaths = eff.finalDeaths;
    g_base.beds = eff.beds;
    g_base.bedsLost = eff.bedsLost;
    g_startedAt = Now();
    Save();
}

void GameStarted() {
    std::lock_guard lock(g_mu);
    g_gameStart = Effective();
    g_live = {};
    g_inGame = true;
}

void LeftServer() {
    std::lock_guard lock(g_mu);
    g_inGame = false;  // keep g_live: the API may not have this game yet
}

void Count(Event e) {
    std::lock_guard lock(g_mu);
    if (!g_inGame) return;
    switch (e) {
        case Event::Final: ++g_live.finals; break;
        case Event::FinalDeath: ++g_live.finalDeaths; break;
        case Event::Bed: ++g_live.beds; break;
        case Event::BedLost: ++g_live.bedsLost; break;
    }
}

std::string Self() {
    std::lock_guard lock(g_mu);
    return g_self;
}

View Get() {
    std::lock_guard lock(g_mu);
    View v;
    v.status = g_status;
    v.ready = g_haveBase;
    if (!g_haveBase) return v;
    v.seconds = Now() - g_startedAt;
    v.updatedAgo = g_lastOk ? Now() - g_lastOk : -1;
    v.overall = g_current;
    auto& d = v.delta;
    d.name = g_current.name;
    d.state = stats::State::Ok;
    const Counts eff = Effective();
    d.finals = eff.finals - g_base.finals;
    d.finalDeaths = eff.finalDeaths - g_base.finalDeaths;
    d.wins = g_current.wins - g_base.wins;  // wins and losses come from the API only
    d.losses = g_current.losses - g_base.losses;
    d.beds = eff.beds - g_base.beds;
    d.bedsLost = eff.bedsLost - g_base.bedsLost;
    v.live = g_inGame;
    d.stars = g_current.stars - g_base.stars;
    d.winstreak = g_current.winstreak;
    return v;
}

}  // namespace goose::session
