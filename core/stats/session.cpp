#include "stats/session.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <ctime>
#include <map>
#include <mutex>
#include <nlohmann/json.hpp>
#include <optional>
#include <thread>
#include <utility>

#include "stats/quests.h"
#include "stats/session_base.h"
#include "stats/session_counts.h"
#include "util/log.h"
#include "util/threads.h"
#include "util/crash.h"

#include <windows.h>
#include "util/files.h"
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

bool g_on = false;
std::string g_self;
bool g_haveBase = false;
stats::PlayerStats g_base, g_current;
long long g_startedAt = 0, g_lastFetch = 0, g_lastOk = 0, g_refreshAt = 0;  // unix seconds
std::string g_status = "waiting for your username";

LiveCounts g_counts;  // guarded by g_mu, like what follows
bool g_uncounted = false;  // this server's game
std::array<GameTime, stats::kGameModes> g_time;
int g_timing = -1;  // the mode of the game being timed
ULONGLONG g_timingSince = 0;

long long Now() { return (long long)std::time(nullptr); }
std::filesystem::path SessionFile() { return paths::DataDir() / L"session.json"; }

// What session.json should hold, until the session thread has written it: the game waits for g_mu every frame,
// and writing a file can take a while. Guarded by g_mu.
std::map<std::string, nlohmann::json> g_unsaved;  // by player

long long LastSeen(const nlohmann::json& s) {
    const auto at = s.find("lastSeen");
    return at != s.end() && at->is_number() ? at->get<long long>() : 0;
}

// The sessions in session.json, by player. Before v0.9.0-beta.4 it held one.
// Nothing if it can't be read right now: then it mustn't be written over.
std::optional<std::map<std::string, nlohmann::json>> Saved() {
    std::map<std::string, nlohmann::json> out;
    std::string text;
    const auto read = files::ReadAll(SessionFile(), text, 500);
    if (read == files::Read::Busy) return std::nullopt;
    if (read == files::Read::Missing) return out;
    auto j = nlohmann::json::parse(text, nullptr, false);
    if (!j.is_object()) return out;
    if (const auto name = j.find("player"); name != j.end() && name->is_string()) out[name->get<std::string>()] = j;
    if (const auto players = j.find("players"); players != j.end() && players->is_object())
        for (const auto& [name, s] : players->items())
            if (s.is_object()) out[name] = s;
    return out;
}

void WriteUnsaved() {
    std::map<std::string, nlohmann::json> mine;
    {
        std::lock_guard lock(g_mu);
        mine.swap(g_unsaved);
    }
    if (mine.empty()) return;
    const files::Lock files;  // another game may have a session of its own
    auto saved = Saved();
    if (!saved) {  // tried again in a second, unless there's something newer by then
        std::lock_guard lock(g_mu);
        g_unsaved.merge(mine);
        return;
    }
    nlohmann::json players = nlohmann::json::object();
    for (auto& [name, s] : *saved)
        if (Now() - LastSeen(s) <= kResumeWithinSec) players[name] = std::move(s);
    for (auto& [name, s] : mine) players[name] = std::move(s);
    if (!paths::WriteAtomic(SessionFile(), nlohmann::json{{"players", players}}.dump(2, ' ', false, nlohmann::json::error_handler_t::replace)))
        GLOG("couldn't save session.json");
}

void Save() {  // g_mu held
    nlohmann::json j = {{"startedAt", g_startedAt}, {"lastSeen", Now()}, {"base", ToJson(g_base)}};
    for (int i = 0; i < stats::kGameModes; ++i)
        j["time"][stats::Id((stats::GameMode)i)] = {{"games", g_time[i].games}, {"seconds", g_time[i].seconds}};
    g_unsaved[g_self] = std::move(j);
    g_cv.notify_all();
}

// A session saved by an earlier injection, if it's for this player and recent enough.
bool TryResume(const stats::PlayerStats& now, const std::map<std::string, nlohmann::json>& saved) {  // g_mu held
    const auto mine = saved.find(g_self);
    if (mine == saved.end() || Now() - LastSeen(mine->second) > kResumeWithinSec || !mine->second.contains("base")) return false;
    const nlohmann::json& j = mine->second;
    try {
        const auto base = FromJson(j["base"], now);
        const long long startedAt = j.value("startedAt", Now());
        auto time = g_time;
        for (int i = 0; i < stats::kGameModes; ++i) {
            const auto t = j.value("time", nlohmann::json::object()).value(stats::Id((stats::GameMode)i), nlohmann::json::object());
            time[i].games += (std::max)(0, t.value("games", 0));  // one may have finished before this was read
            time[i].seconds += (std::max)(0LL, t.value("seconds", 0LL));
        }
        g_base = base;
        g_startedAt = startedAt;
        g_time = time;
        return true;
    } catch (const nlohmann::json::exception& e) {
        GLOG("session.json makes no sense (%s): starting a new session", e.what());
        return false;
    }
}

// Hypixel now and then answers without a player's stats. Taken for real, everything you've ever done would count
// as done since.
bool Empty(const stats::PlayerStats& s) {
    const auto none = [](const stats::Record& r) { return !r.wins && !r.losses && !r.kills && !r.deaths; };
    return !s.finals && !s.finalDeaths && !s.wins && !s.losses && !s.beds && !s.bedsLost && none(s.sky.all) && none(s.duels.Of(0));
}

void Loop() {
    while (g_running) {
        WriteUnsaved();
        std::string self;
        {
            std::unique_lock lock(g_mu);
            g_cv.wait_for(lock, std::chrono::seconds(1));
            if (!g_running) break;
            const long long now = Now();
            const bool due = g_lastFetch == 0 || now - g_lastFetch >= kRefreshSec || (g_refreshAt && now >= g_refreshAt);
            if (!g_on || g_self.empty() || !due) continue;
            self = g_self;
            g_lastFetch = now;
            g_refreshAt = 0;
        }

        std::string questsJson;
        const long long askedAt = Now();
        stats::PlayerStats s = stats::LookupNow(self, &questsJson);
        if (s.state == stats::State::Ok && Self() == self) quests::Update(questsJson);  // outside g_mu: may fetch the quest list
        const auto saved = Saved().value_or(std::map<std::string, nlohmann::json>());  // outside g_mu too: may wait
        std::lock_guard lock(g_mu);
        if (g_self != self) continue;  // you switched accounts while this was on its way
        if (s.state != stats::State::Ok) {
            g_status = s.state != stats::State::NoKey ? "couldn't load stats: " + s.error
                       : s.error.empty()               ? "add your Hypixel API key in the menu"
                                                       : "Hypixel refused your API key; check it in the menu";
            if (s.state == stats::State::NoKey) g_lastFetch = 0;  // retry as soon as a key is saved
            continue;
        }
        if (Empty(s)) {
            if (!g_haveBase) g_status = "Hypixel has no stats for you yet";
            continue;
        }
        if (!g_haveBase) {
            const bool resumed = TryResume(s, saved);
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
        g_counts.Fetched({s.finals, s.finalDeaths, s.beds, s.bedsLost}, askedAt);
        // A session reset in the middle of a miscounted game started from numbers that were too high.
        const Counts shown = g_counts.Now();
        g_base.finals = std::min(g_base.finals, shown.finals);
        g_base.finalDeaths = std::min(g_base.finalDeaths, shown.finalDeaths);
        g_base.beds = std::min(g_base.beds, shown.beds);
        g_base.bedsLost = std::min(g_base.bedsLost, shown.bedsLost);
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
    WriteUnsaved();
}

// The next numbers from Hypixel start a session, or continue a recent one. g_mu held.
static void StartOver() {
    g_haveBase = false;
    g_counts.Reset();
    g_time = {};
    g_timing = -1;
    g_lastFetch = 0;
    g_status = "loading your stats";
    g_cv.notify_all();
}

void Enable(bool on) {
    std::lock_guard lock(g_mu);
    if (g_on == on) return;
    g_on = on;
    // Off for as long as it takes to end a session: what you did meanwhile isn't part of a new one.
    if (on && g_haveBase && Now() - g_lastOk > kResumeWithinSec) StartOver();
}

void SetSelf(const std::string& name) {
    std::lock_guard lock(g_mu);
    if (g_self == name) return;
    g_self = name;
    StartOver();
}

void Refresh() {
    std::lock_guard lock(g_mu);
    g_refreshAt = Now() + kAfterEventSec;
}

void Reset() {
    std::lock_guard lock(g_mu);
    if (!g_haveBase) return;
    const Counts eff = g_counts.Now();
    g_base = g_current;
    g_base.finals = eff.finals;
    g_base.finalDeaths = eff.finalDeaths;
    g_base.beds = eff.beds;
    g_base.bedsLost = eff.bedsLost;
    g_startedAt = Now();
    g_time = {};
    Save();
}

void GameStarted() {
    std::lock_guard lock(g_mu);
    if (!g_uncounted) g_counts.GameStarted(Now());
}

void LeftServer() {
    std::lock_guard lock(g_mu);
    g_counts.LeftServer(Now());
    g_uncounted = false;
}

void DoesNotCount() {
    std::lock_guard lock(g_mu);
    if (std::exchange(g_uncounted, true)) return;
    g_counts.DoesNotCount();
    g_timing = -1;
}

void StartClock(stats::GameMode mode) {
    std::lock_guard lock(g_mu);
    if (g_uncounted) return;
    g_timing = (int)mode;
    g_timingSince = GetTickCount64();
}

void StopClock() {
    std::lock_guard lock(g_mu);
    const int mode = std::exchange(g_timing, -1);
    if (mode < 0) return;
    ++g_time[mode].games;
    g_time[mode].seconds += (long long)(GetTickCount64() - g_timingSince) / 1000;
    if (g_haveBase) Save();
}

void Count(Event e) {
    std::lock_guard lock(g_mu);
    switch (e) {
        case Event::Final: g_counts.Count(&Counts::finals); break;
        case Event::FinalDeath: g_counts.Count(&Counts::finalDeaths); break;
        case Event::Bed: g_counts.Count(&Counts::beds); break;
        case Event::BedLost: g_counts.Count(&Counts::bedsLost); break;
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
    v.uncounted = g_uncounted;
    v.ready = g_haveBase;
    if (!g_haveBase) return v;
    v.seconds = Now() - g_startedAt;
    v.updatedAgo = g_lastOk ? Now() - g_lastOk : -1;
    v.overall = g_current;
    auto& d = v.delta;
    d.name = g_current.name;
    d.state = stats::State::Ok;
    const Counts eff = g_counts.Now();
    d.finals = eff.finals - g_base.finals;
    d.finalDeaths = eff.finalDeaths - g_base.finalDeaths;
    d.wins = g_current.wins - g_base.wins;  // wins and losses come from the API only
    d.losses = g_current.losses - g_base.losses;
    d.beds = eff.beds - g_base.beds;
    d.bedsLost = eff.bedsLost - g_base.bedsLost;
    v.live = g_counts.InGame();
    v.time = g_time;
    d.stars = g_current.stars - g_base.stars;
    d.winstreak = g_current.winstreak;
    d.sky = {g_current.sky.stars - g_base.sky.stars, Since(g_current.sky.all, g_base.sky.all)};
    for (int i = 0; i < stats::kDuelTypes; ++i) d.duels.types[i] = Since(g_current.duels.types[i], g_base.duels.types[i]);
    return v;
}

}  // namespace goose::session
