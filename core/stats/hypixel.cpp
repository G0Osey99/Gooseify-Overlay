#include "stats/hypixel.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <deque>
#include <mutex>
#include <nlohmann/json.hpp>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include "core.h"
#include "net/http.h"
#include "stats/notes.h"
#include "stats/providers.h"
#include "util/log.h"
#include "util/threads.h"
#include "util/crash.h"

#include <windows.h>
#include "util/paths.h"

namespace goose::stats {

namespace {
std::mutex g_mu;
std::condition_variable g_cv;
struct Job {
    std::string name;
    Priority priority;
    ULONGLONG at = GetTickCount64();  // when it was asked for
};
std::deque<Job> g_queue;
std::unordered_map<std::string, PlayerStats> g_cache;  // key: lowercase name
// All keyed by lowercase name and guarded by g_mu.
std::unordered_set<std::string> g_inFlight;  // in the queue or being looked up
struct RetryState {
    int tries = 0;
    ULONGLONG at = 0;  // GetTickCount64 of the next try
};
std::unordered_map<std::string, RetryState> g_retry;     // players whose last lookup failed
struct TagsAsked {
    ULONGLONG at = 0;       // when the tag services were last asked
    ULONGLONG allAt = 0;    // when all of them were
    unsigned services = 0;  // which have been
};
std::unordered_map<std::string, TagsAsked> g_tagsAsked;
std::unordered_map<std::string, ULONGLONG> g_wanted;  // when they were last requested as part of your lobby
constexpr ULONGLONG kWantedMs = 5000;
constexpr ULONGLONG kChatWaitMs = 20'000;  // someone who spoke that long ago has scrolled by
std::unordered_map<std::string, std::string> g_lobbyUuids;  // the current game's players, from the tab list
constexpr ULONGLONG kTagsAgainMs = 60'000;     // ones that couldn't answer
constexpr ULONGLONG kTagsGoodMs = 30 * 60'000;  // then all of them: someone may have been reported since
constexpr int kQuietTries = 2;  // failures of a service that's down before a player shows an error
std::atomic<bool> g_running{false};
// The first also looks up people who only spoke in chat and saves the cache; the others are there so a whole lobby
// is asked about at once. That takes no more requests than one after another.
constexpr int kWorkers = 6;
std::thread g_workers[kWorkers];
int g_lobbyActive = 0;  // lookups for your lobby being made now (guarded by g_mu)
std::string g_apiKey;  // guarded by g_mu
// Hypixel refused the key: ask nothing until it changes, or for 10 minutes in case Hypixel was wrong.
ULONGLONG g_refusedUntil = 0;  // guarded by g_mu
ULONGLONG g_answeredAt = 0;   // when Hypixel last took this key; 0: not yet. Guarded by g_mu, like the next
std::string g_lastTrouble;    // what went wrong since, if anything
constexpr ULONGLONG kRefusedMs = 10 * 60'000;
bool g_dirty = false;  // the cache changed since it was last saved (guarded by g_mu)
std::string Lower(std::string s);  // below
ULONGLONG g_lastDiskSave = 0;

// How long a lookup is good for: in memory, and on disk so re-injecting doesn't look the whole lobby up again.
// Hypixel's API policy asks for hours. Nicks change hands, so those are checked sooner.
constexpr long long kStatsGoodSec = 2 * 3600, kNickGoodSec = 30 * 60;
bool Fresh(const PlayerStats& s, long long now) {
    return now - s.fetchedAt <= (s.state == State::Nicked ? kNickGoodSec : kStatsGoodSec);
}
constexpr ULONGLONG kDiskSaveEveryMs = 30'000;
std::filesystem::path CacheFile() { return paths::DataDir() / L"stats_cache.json"; }

// ---- Hypixel's rate limit ------------------------------------------------------------------
// Every reply says how many requests are left in the current window (RateLimit-Remaining) and how
// many seconds until it resets (RateLimit-Reset). When none are left, wait for the reset instead of
// being refused; after a 429, wait as long as Hypixel says.
std::mutex g_rateMu;
int g_rateRemaining = -1;       // -1: not known yet
int g_rateLimit = 300;          // requests per window
int g_rateInFlight = 0;         // requests sent and not yet answered
ULONGLONG g_rateResetAt = 0;    // GetTickCount64 when the window resets

int HeaderInt(const http::Response& r, const char* name) {
    const std::string v = r.Header(name);
    return v.empty() ? -1 : std::atoi(v.c_str());
}

// Whether people who only spoke in chat may be looked up: the last of the requests are kept for your next lobby.
bool ChatMayAsk() {
    std::lock_guard lock(g_rateMu);
    return g_rateRemaining < 0 || GetTickCount64() >= g_rateResetAt || g_rateRemaining > (std::min)(100, g_rateLimit / 2);
}

// False if Gooseify is unloading, so the request shouldn't be made.
bool WaitForRateLimit() {
    for (bool told = false; !UnloadRequested(); std::this_thread::sleep_for(std::chrono::milliseconds(50))) {
        std::lock_guard lock(g_rateMu);
        const ULONGLONG now = GetTickCount64();
        if (now >= g_rateResetAt || g_rateRemaining != 0) {  // a new key starts afresh, so it's looked at each time
            if (now < g_rateResetAt && g_rateRemaining > 0) --g_rateRemaining;  // several ask at once: this one is taken
            ++g_rateInFlight;
            return true;
        }
        if (!std::exchange(told, true)) GLOG("hypixel: rate limit reached, waiting %llus", (g_rateResetAt - now) / 1000);
    }
    return false;
}

// `current`: it answers for the key in use. An old key's reply says nothing about the new one.
void NoteRateLimit(const http::Response& r, bool current) {
    std::lock_guard lock(g_rateMu);
    if (g_rateInFlight > 0) --g_rateInFlight;
    if (!current) return;
    const ULONGLONG now = GetTickCount64();
    const int remaining = HeaderInt(r, "RateLimit-Remaining");
    const int reset = HeaderInt(r, "RateLimit-Reset");
    if (const int limit = HeaderInt(r, "RateLimit-Limit"); limit > 0) g_rateLimit = limit;
    if (r.status == 429) {
        const int retry = HeaderInt(r, "Retry-After");
        g_rateRemaining = 0;
        g_rateResetAt = now + 1000ULL * (std::min)(reset > 0 ? reset : retry > 0 ? retry : 10, 600);
        return;
    }
    const ULONGLONG resetAt = reset >= 0 ? now + 1000ULL * (std::min)(reset, 600) : g_rateResetAt;
    if (remaining >= 0) {
        // The reply may not count what's still on its way, and replies can come out of order: within a window the
        // number only goes down.
        const bool newWindow = g_rateRemaining < 0 || now >= g_rateResetAt || resetAt > g_rateResetAt + 5000;
        const int left = (std::max)(0, remaining - g_rateInFlight);
        g_rateRemaining = newWindow ? left : (std::min)(g_rateRemaining, left);
    }
    g_rateResetAt = resetAt;
}

// ---- Disk cache ----------------------------------------------------------------------------
nlohmann::json ToJson(const PlayerStats& s) {
    nlohmann::json tags = nlohmann::json::array();
    for (const auto& t : s.tags)
        tags.push_back({{"source", t.source}, {"short", t.shortText}, {"label", t.label}, {"reason", t.reason},
                        {"color", t.color}, {"verified", t.verified}, {"info", t.info},
                        {"legendBadge", t.legendBadge}, {"legendText", t.legendText}});
    return {{"name", s.name}, {"uuid", s.uuid}, {"nicked", s.state == State::Nicked}, {"stars", s.stars},
            {"finals", s.finals}, {"finalDeaths", s.finalDeaths}, {"wins", s.wins}, {"losses", s.losses},
            {"beds", s.beds}, {"bedsLost", s.bedsLost}, {"winstreak", s.winstreak},
            {"skywars", {{"stars", s.sky.stars}, {"shown", s.sky.shown}, {"all", ToJson(s.sky.all)}}}, {"duels", ToJson(s.duels)},
            {"bedwarsModes", ToJson(s.modes)}, {"winstreakFromBordic", s.winstreakFromBordic}, {"winstreakApprox", s.winstreakApprox},
            {"monthlyFinals", s.monthlyFinals}, {"monthlyFinalDeaths", s.monthlyFinalDeaths},
            {"pingAvg", s.pingAvg}, {"pingMin", s.pingMin}, {"pingMax", s.pingMax}, {"pingDay", s.pingDay},
            {"tags", tags}, {"fetchedAt", s.fetchedAt}};
}

PlayerStats FromJson(const nlohmann::json& j) {
    PlayerStats s;
    s.name = j.value("name", "");
    s.uuid = j.value("uuid", "");
    s.state = j.value("nicked", false) ? State::Nicked : State::Ok;
    s.stars = j.value("stars", 0.0);
    s.finals = j.value("finals", 0);
    s.finalDeaths = j.value("finalDeaths", 0);
    s.wins = j.value("wins", 0);
    s.losses = j.value("losses", 0);
    s.beds = j.value("beds", 0);
    s.bedsLost = j.value("bedsLost", 0);
    s.winstreak = j.value("winstreak", -1);
    s.winstreakFromBordic = j.value("winstreakFromBordic", false);
    s.winstreakApprox = j.value("winstreakApprox", false);
    if (j.contains("skywars") && j["skywars"].is_object()) {
        s.sky.stars = j["skywars"].value("stars", 0.0);
        s.sky.shown = j["skywars"].value("shown", "");
        s.sky.all = RecordFromJson(j["skywars"].value("all", nlohmann::json()));
    }
    if (j.contains("duels")) s.duels = DuelsFromJson(j["duels"]);
    if (j.contains("bedwarsModes")) s.modes = BedwarsFromJson(j["bedwarsModes"]);
    s.monthlyFinals = j.value("monthlyFinals", -1);
    s.monthlyFinalDeaths = j.value("monthlyFinalDeaths", -1);
    s.pingAvg = j.value("pingAvg", -1);
    s.pingMin = j.value("pingMin", -1);
    s.pingMax = j.value("pingMax", -1);
    s.pingDay = j.value("pingDay", "");
    s.fetchedAt = j.value("fetchedAt", 0LL);
    if (j.contains("tags") && j["tags"].is_array())
        for (const auto& t : j["tags"]) {
            if (!t.is_object()) continue;
            Tag tag;
            tag.source = t.value("source", "");
            tag.shortText = t.value("short", "");
            tag.label = t.value("label", "");
            tag.reason = t.value("reason", "");
            tag.color = t.value("color", 0xFF5555u);
            tag.verified = t.value("verified", true);
            tag.info = t.value("info", false);
            tag.legendBadge = t.value("legendBadge", "");
            tag.legendText = t.value("legendText", "");
            s.tags.push_back(std::move(tag));
        }
    return s;
}

void LoadDiskCache() {
    std::ifstream in(CacheFile());
    if (!in) return;
    const auto j = nlohmann::json::parse(in, nullptr, false);
    if (!j.is_object() || !j.contains("players") || !j["players"].is_array()) return;
    const long long now = (long long)std::time(nullptr);
    int kept = 0;
    std::lock_guard lock(g_mu);
    for (const auto& p : j["players"]) {
        if (!p.is_object() || !p.contains("skywars") || !p.contains("duels") || !p.contains("bedwarsModes")) continue;  // saved by an older version
        PlayerStats s = FromJson(p);
        if (s.name.empty() || !Fresh(s, now)) continue;  // too old: look it up again
        g_cache[Lower(s.name)] = std::move(s);
        ++kept;
    }
    GLOG("stats cache: %d players from the last %d minutes", kept, (int)(kStatsGoodSec / 60));
}

void SaveDiskCache() {
    std::vector<PlayerStats> good;  // copied, and written out below: the game waits for g_mu every frame
    {
        std::lock_guard lock(g_mu);
        if (!g_dirty) return;
        g_dirty = false;
        const long long now = (long long)std::time(nullptr);
        good.reserve(g_cache.size());
        for (const auto& [key, s] : g_cache)
            if ((s.state == State::Ok || s.state == State::Nicked) && Fresh(s, now)) good.push_back(s);
    }
    nlohmann::json players = nlohmann::json::array();
    for (const PlayerStats& s : good) players.push_back(ToJson(s));
    g_lastDiskSave = GetTickCount64();
    if (!paths::WriteAtomic(CacheFile(), nlohmann::json{{"version", 1}, {"players", players}}.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace)))
        GLOG("couldn't save stats_cache.json");
}

std::string Lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    return s;
}

bool KeyUsableLocked() { return !g_apiKey.empty() && GetTickCount64() >= g_refusedUntil; }

// Publishes a finished lookup made with apiKey. One lock for all of it, so a key change comes either
// before (false: that answer was the old key's; the player is queued again) or after, never between.
bool Store(PlayerStats s, const std::string& apiKey, Priority priority) {
    std::lock_guard lock(g_mu);
    if ((s.state == State::Error || s.state == State::NoKey) && g_apiKey != apiKey) {
        g_queue.push_back({s.name, priority});
        return false;
    }
    const std::string key = Lower(s.name);
    g_inFlight.erase(key);
    if (s.state == State::Ok && !s.uuid.empty()) g_tagsAsked[key] = {GetTickCount64(), GetTickCount64(), ~0u};  // the worker asks them next
    auto it = g_cache.find(key);
    if (s.state == State::Error) {
        RetryState& r = g_retry[key];
        // 5 s, 15 s, 45 s... up to 5 minutes. A service that's down usually comes back within seconds:
        // 2 s, 4 s, 8 s... up to 30, and the first two failures still show as loading.
        const ULONGLONG most = s.serviceDown ? 30'000 : 300'000;
        ULONGLONG wait = s.serviceDown ? 2000 : 5000;
        for (int i = 0; i < r.tries && wait < most; ++i) wait *= s.serviceDown ? 2 : 3;
        r.at = GetTickCount64() + (std::min)(wait, most);
        if (s.serviceDown && r.tries < kQuietTries) s.state = State::Pending;
        ++r.tries;
    } else {
        g_retry.erase(key);
    }
    // A refresh that didn't work out: stats that are a bit old beat none.
    if (s.state != State::Ok && s.state != State::Nicked && it != g_cache.end() &&
        (it->second.state == State::Ok || it->second.state == State::Nicked))
        return true;
    if (it != g_cache.end() && it->second.uuid == s.uuid && !s.uuid.empty()) {
        // A fresh Hypixel lookup of the same player keeps what the other providers found.
        s.tags = it->second.tags;
        s.tagsPending = it->second.tagsPending;
        s.tagsFailed = it->second.tagsFailed;
        s.extrasFailed = it->second.extrasFailed;
        s.monthlyFinals = it->second.monthlyFinals;
        s.monthlyFinalDeaths = it->second.monthlyFinalDeaths;
        s.pingAvg = it->second.pingAvg;
        s.pingMin = it->second.pingMin;
        s.pingMax = it->second.pingMax;
        s.pingDay = it->second.pingDay;
        if (s.winstreak < 0 && it->second.winstreakFromBordic) {
            s.winstreak = it->second.winstreak;
            s.winstreakFromBordic = true;
            s.winstreakApprox = it->second.winstreakApprox;
        }
    }
    g_cache[key] = std::move(s);
    g_dirty = true;
    return true;
}

// A queued lookup won't be made: forget a player who was never answered, so they're asked for if they turn up
// again. g_mu held.
void DroppedLocked(const std::string& name) {
    const std::string key = Lower(name);
    g_inFlight.erase(key);
    if (const auto it = g_cache.find(key); it != g_cache.end() && it->second.state == State::Pending) g_cache.erase(it);
}

// The next lookup to make, or end(): your lobby first; within that, in the order asked for. g_mu held.
// first: for the first worker, the only one that looks up people from chat.
std::deque<Job>::iterator NextLocked(bool first) {
    const auto next = std::min_element(g_queue.begin(), g_queue.end(), [](const Job& a, const Job& b) { return a.priority < b.priority; });
    return next != g_queue.end() && next->priority == Priority::Chat && (!first || !ChatMayAsk()) ? g_queue.end() : next;
}

// Queues a lookup unless one is already on its way. g_mu held.
void EnqueueLocked(const std::string& name, Priority priority) {
    if (g_inFlight.insert(Lower(name)).second) g_queue.push_back({name, priority});
}

// A player who only spoke in chat turned up in your lobby: move their lookup up. g_mu held.
void PromoteLocked(const std::string& key) {
    if (!g_inFlight.count(key)) return;
    for (Job& j : g_queue)
        if (j.priority != Priority::Lobby && Lower(j.name) == key) j.priority = Priority::Lobby;
}

// Whether a cached player should be looked up again. g_mu held.
bool DueLocked(const std::string& key, const PlayerStats& s) {
    if (!KeyUsableLocked()) return false;
    if (s.state == State::NoKey) return true;  // there's a key now
    const bool have = s.state == State::Ok || s.state == State::Nicked;
    if (g_inFlight.count(key)) return false;  // on its way
    if (have && Fresh(s, (long long)std::time(nullptr))) return false;
    const auto r = g_retry.find(key);
    return r == g_retry.end() || GetTickCount64() >= r->second.at;
}

// Lookups aren't working, whoever they're for: for HypixelHealth, until one does.
void NoteTrouble(const std::string& what) {
    std::lock_guard lock(g_mu);
    g_lastTrouble = what;
}

// What to show for a reply that isn't a 200, and whether it's the service's own trouble.
void NoteFailure(PlayerStats& s, const char* service, const http::Response& r) {
    GLOG("%s: status %d %s", service, r.status, r.error.c_str());
    s.serviceDown = r.status == 0 || r.status >= 500;
    s.error = r.status == 0 ? "No connection" : r.status >= 500 ? std::string(service) + " is down" : std::string(service) + " error " + std::to_string(r.status);
    if (s.serviceDown || service == std::string("Hypixel")) NoteTrouble(s.error);  // Mojang not liking one name says nothing
}

// Mojang's UUID for a name. "" with s.error empty: no account has it.
std::string MojangUuid(const std::string& name, PlayerStats& s) {
    auto mojang = http::Get("https://api.mojang.com/users/profiles/minecraft/" + name);
    if (mojang.status == 204 || mojang.status == 404) return {};
    if (mojang.status != 200) {
        NoteFailure(s, "Mojang", mojang);
        return {};
    }
    auto profile = nlohmann::json::parse(mojang.body, nullptr, false);
    const std::string uuid = profile.is_object() ? profile.value("id", "") : "";
    if (uuid.empty()) NoteTrouble(s.error = "Bad Mojang reply");
    return uuid;
}

// Real accounts have version 4 UUIDs.
bool AccountUuid(const std::string& uuid) { return uuid.size() == 32 && uuid[12] == '4'; }

// tabUuid: the tab list's UUID for this player, or "" if it isn't known.
PlayerStats Lookup(const std::string& name, const std::string& tabUuid, const std::string& apiKey, std::string* questsJson = nullptr) {
    PlayerStats s;
    s.name = name;
    s.tabUuid = tabUuid;
    {
        std::lock_guard lock(g_mu);
        const bool refused = apiKey == g_apiKey && GetTickCount64() < g_refusedUntil;
        if (apiKey.empty() || refused) {
            s.state = State::NoKey;
            if (refused) s.error = "Hypixel refused your API key";
            return s;
        }
    }
    auto nick = [&](const char* why) {
        GLOG("nick %s: %s", name.c_str(), why);
        s.uuid.clear();  // whoever is behind it stays unknown, here and to the tag services
        s.state = State::Nicked;
        s.error.clear();
        s.fetchedAt = (long long)std::time(nullptr);
        return s;
    };
    if (!tabUuid.empty() && !AccountUuid(tabUuid)) return nick("the tab list's UUID isn't an account's");
    std::string uuid = tabUuid;
    if (uuid.empty()) {
        uuid = MojangUuid(name, s);
        if (!s.error.empty()) {
            s.state = State::Error;
            return s;
        }
        if (uuid.empty()) return nick("no account has this name");
    }
    s.uuid = uuid;

    if (!WaitForRateLimit()) {
        s.state = State::Error;
        s.error = "unloading";
        return s;
    }
    auto hyp = http::Get("https://api.hypixel.net/v2/player?uuid=" + uuid, {{L"API-Key", paths::Widen(apiKey)}});
    {
        std::lock_guard lock(g_mu);
        NoteRateLimit(hyp, g_apiKey == apiKey);
    }
    if (hyp.status == 403) {
        std::lock_guard lock(g_mu);
        if (g_apiKey == apiKey) g_refusedUntil = GetTickCount64() + kRefusedMs;
        GLOG("hypixel: key refused; lookups paused");
        s.state = State::NoKey;
        s.error = "Hypixel refused your API key";
        return s;
    }
    if (hyp.status != 200) {
        s.state = State::Error;
        if (hyp.status == 429) s.error = "rate limited";
        else NoteFailure(s, "Hypixel", hyp);
        return s;
    }
    auto j = nlohmann::json::parse(hyp.body, nullptr, false);
    if (!j.is_object()) {
        s.state = State::Error;
        NoteTrouble(s.error = "Bad Hypixel reply");
        return s;
    }
    {
        std::lock_guard lock(g_mu);
        if (g_apiKey == apiKey) g_answeredAt = GetTickCount64(), g_lastTrouble.clear();
    }
    const nlohmann::json player = j.contains("player") ? j["player"] : nlohmann::json();
    s.fetchedAt = (long long)std::time(nullptr);
    if (!tabUuid.empty()) {
        // Everyone in a game has played on Hypixel, under the name they're shown with. If this account
        // hasn't, it's a nick, unless Mojang says the name really is theirs (they've just changed it).
        std::string shown;
        if (player.is_object() && player.contains("displayname") && player["displayname"].is_string()) shown = player["displayname"].get<std::string>();
        if (Lower(shown) != Lower(name)) {
            const std::string owner = MojangUuid(name, s);
            if (!s.error.empty()) {
                s.uuid.clear();  // may not be theirs
                s.state = State::Error;
                return s;
            }
            if (owner != tabUuid) return nick("the tab list's UUID belongs to another name");
        }
    }
    if (!player.is_object()) {  // real account that has never joined Hypixel
        s.state = State::Ok;
        return s;
    }
    if (questsJson && player.contains("quests") && player["quests"].is_object()) *questsJson = player["quests"].dump();

    const auto stats = player.contains("stats") ? player["stats"] : nlohmann::json::object();
    s.sky = ReadSkyWars(stats);
    s.duels = ReadDuels(stats);
    s.modes = ReadBedwarsModes(stats);
    const auto bw = stats.contains("Bedwars") ? stats["Bedwars"] : nlohmann::json::object();
    auto num = [&](const char* key) { return bw.contains(key) && bw[key].is_number() ? bw[key].get<long long>() : 0LL; };
    s.stars = BedwarsStar(num("Experience"));
    s.finals = (int)num("final_kills_bedwars");
    s.finalDeaths = (int)num("final_deaths_bedwars");
    s.wins = (int)num("wins_bedwars");
    s.losses = (int)num("losses_bedwars");
    s.beds = (int)num("beds_broken_bedwars");
    s.bedsLost = (int)num("beds_lost_bedwars");
    if (bw.contains("winstreak") && bw["winstreak"].is_number()) s.winstreak = bw["winstreak"].get<int>();
    s.state = State::Ok;
    return s;
}

void WorkerLoop(bool first) {
    while (g_running && !UnloadRequested()) {
        std::string name, apiKey, tabUuid;
        Priority priority;
        {
            std::unique_lock lock(g_mu);
            g_cv.wait_for(lock, std::chrono::seconds(2), [&] { return NextLocked(first) != g_queue.end() || !g_running; });
            if (!g_running) break;
            const ULONGLONG now = GetTickCount64();
            std::erase_if(g_queue, [&](const Job& j) {
                const bool late = j.priority == Priority::Chat && now - j.at > kChatWaitMs;
                if (late) DroppedLocked(j.name);
                return late;
            });
            const auto next = NextLocked(first);
            if (next == g_queue.end()) {  // idle: a good moment to save the cache
                lock.unlock();
                if (first) notes::SaveLearned();
                if (first && GetTickCount64() - g_lastDiskSave >= kDiskSaveEveryMs) SaveDiskCache();
                continue;
            }
            name = next->name;
            priority = next->priority;
            g_queue.erase(next);
            if (priority == Priority::Lobby) ++g_lobbyActive;
            apiKey = g_apiKey;
            if (const auto u = g_lobbyUuids.find(Lower(name)); u != g_lobbyUuids.end()) tabUuid = u->second;
        }
        struct Active {  // until its tags have been asked for too
            Priority priority;
            ~Active() {
                std::lock_guard lock(g_mu);
                if (priority == Priority::Lobby) --g_lobbyActive;
            }
        } active{priority};
        PlayerStats s;
        if (!crash::Guard("player lookup", [&] { s = Lookup(name, tabUuid, apiKey); })) {
            s = {};
            s.name = name;
            s.state = State::Error;
            NoteTrouble(s.error = "unexpected reply");
        }
        if (s.error == "rate limited") {  // the next lookup waits for the window to reset
            std::this_thread::sleep_for(std::chrono::seconds(1));
            std::lock_guard lock(g_mu);
            g_queue.push_back({name, priority});  // try again later
            continue;
        }
        GLOG("stats %s: %s%s%s", name.c_str(),
             s.state == State::Ok ? "ok" : s.state == State::Nicked ? "nick" : s.state == State::NoKey ? "no key" : "error",
             s.error.empty() ? "" : " - ", s.error.c_str());
        const bool resolved = s.state == State::Ok && !s.uuid.empty();
        const bool asked = s.state != State::NoKey;
        const std::string uuid = s.uuid;
        if (!Store(std::move(s), apiKey, priority)) continue;
        if (resolved) providers::Enqueue(name, uuid, ~0u, priority == Priority::Lobby);  // tags, monthly stats, winstreak estimate
        if (asked && priority == Priority::Chat) std::this_thread::sleep_for(std::chrono::milliseconds(120));  // no hurry
    }
}
}  // namespace

PlayerStats LookupNow(const std::string& name, std::string* questsJson) {
    // Your own UUID, once known, so the session's refreshes don't ask Mojang every time.
    static std::mutex mu;
    static std::string knownName, knownUuid;
    std::string key, uuid;
    {
        std::lock_guard lock(g_mu);
        key = g_apiKey;
    }
    {
        std::lock_guard lock(mu);
        if (knownName == name) uuid = knownUuid;
    }
    PlayerStats s = Lookup(name, uuid, key, questsJson);
    if (s.state == State::Ok || s.state == State::Nicked) {
        std::lock_guard lock(mu);
        knownName = name;
        knownUuid = s.uuid;
    }
    return s;
}

void Start() {
    if (g_running.exchange(true)) return;
    crash::Guard("stats cache", LoadDiskCache);
    for (int i = 0; i < kWorkers; ++i) {
        g_workers[i] = std::thread([i] {
            crash::InstallTerminateHandler();
            while (g_running && !crash::Guard("stats worker", [i] { WorkerLoop(i == 0); })) Sleep(1000);  // restart after a logged error
        });
        threads::Track(&g_workers[i]);
    }
}

void Stop() {
    {
        std::lock_guard lock(g_mu);
        g_running = false;
    }
    g_cv.notify_all();
    for (auto& w : g_workers)
        if (w.joinable()) w.join();
    SaveDiskCache();
}

void SetLobby(const std::vector<LobbyPlayer>& players) {
    // Nicks are a few players at most. If most UUIDs look made up, it's the list that is odd, not the
    // players: go by their names instead.
    size_t given = 0, accounts = 0;
    for (const auto& p : players) {
        given += !p.uuid.empty();
        accounts += AccountUuid(p.uuid);
    }
    const bool trusted = accounts * 2 >= given;
    {
        std::lock_guard lock(g_mu);
        g_lobbyUuids.clear();
        if (trusted)
            for (const auto& p : players)
                if (!p.uuid.empty()) g_lobbyUuids[Lower(p.name)] = p.uuid;
    }
    GLOG("lobby: %d players, %d with an account's UUID%s", (int)players.size(), (int)accounts, trusted ? "" : "; going by names");
    for (const auto& p : players) Request(p.name, Priority::Lobby);
}

bool LobbyBusy() {
    std::lock_guard lock(g_mu);
    return g_lobbyActive > 0 || std::any_of(g_queue.begin(), g_queue.end(), [](const Job& j) { return j.priority == Priority::Lobby; });
}

bool Wanted(const std::string& name) {
    std::lock_guard lock(g_mu);
    const auto it = g_wanted.find(Lower(name));
    return it != g_wanted.end() && GetTickCount64() - it->second < kWantedMs;
}

void NotAsked(const std::string& name, unsigned services) {
    std::lock_guard lock(g_mu);
    const std::string key = Lower(name);
    for (auto& [who, asked] : g_tagsAsked) {
        if (!key.empty() && who != key) continue;
        asked.services &= ~services;
        if (const auto it = g_cache.find(who); it != g_cache.end()) it->second.tagsPending &= ~services;
    }
}

void LeaveLobby() {
    std::lock_guard lock(g_mu);
    g_lobbyUuids.clear();
    g_wanted.clear();
    std::erase_if(g_queue, [](const Job& j) {
        if (j.priority != Priority::Lobby) return false;
        DroppedLocked(j.name);
        return true;
    });
}

KeyState Key() {
    std::lock_guard lock(g_mu);
    return g_apiKey.empty() ? KeyState::Missing : KeyUsableLocked() ? KeyState::Ok : KeyState::Refused;
}

Health HypixelHealth() {
    std::lock_guard lock(g_mu);
    Health h;
    if (g_apiKey.empty()) return h;
    if (g_answeredAt) h.answeredAgo = (int)((GetTickCount64() - g_answeredAt) / 1000);
    h.error = g_lastTrouble;
    h.level = !KeyUsableLocked() ? Health::Refused : !g_lastTrouble.empty() ? Health::Trouble : g_answeredAt ? Health::Working : Health::Checking;
    return h;
}

void Request(const std::string& name, Priority priority) {
    std::string uuid;
    unsigned services = 0;  // tag services to ask
    {
        std::lock_guard lock(g_mu);
        const auto key = Lower(name);
        auto it = g_cache.find(key);
        if (priority == Priority::Lobby) {
            PromoteLocked(key);
            g_wanted[key] = GetTickCount64();
        }
        // Looked up by name before, and the tab list says it's someone else: that was the account the
        // nick matches, or the other way round.
        if (const auto u = g_lobbyUuids.find(key); it != g_cache.end() && u != g_lobbyUuids.end() &&
            (it->second.state == State::Ok || it->second.state == State::Nicked) &&
            it->second.uuid != u->second && it->second.tabUuid != u->second && KeyUsableLocked()) {
            g_cache.erase(it);
            g_retry.erase(key);
            g_tagsAsked.erase(key);
            it = g_cache.end();
        }
        if (it == g_cache.end()) {
            PlayerStats fresh;
            fresh.name = name;
            if (KeyUsableLocked()) EnqueueLocked(name, priority);
            else fresh.state = State::NoKey;
            g_cache[key] = fresh;
        } else if (DueLocked(key, it->second)) {
            if (it->second.state == State::NoKey) it->second.state = State::Pending;
            EnqueueLocked(name, priority);
        } else if (it->second.state == State::Ok && !it->second.uuid.empty()) {
            // From the disk cache, the tag services haven't been asked yet; or one couldn't answer.
            const PlayerStats& s = it->second;
            TagsAsked& asked = g_tagsAsked[key];
            const ULONGLONG now = GetTickCount64();
            services = now - asked.allAt >= kTagsGoodMs ? ~0u : ~asked.services;
            if (now - asked.at >= kTagsAgainMs) services |= (s.tagsFailed | s.extrasFailed) & ~s.tagsPending;
            if (services) {
                asked = {now, services == ~0u ? now : asked.allAt, ~0u};
                uuid = s.uuid;
            }
        }
    }
    g_cv.notify_all();  // only the first takes people from chat
    if (services) providers::Enqueue(name, uuid, services, priority == Priority::Lobby);
}

std::vector<PlayerStats> Snapshot(const std::vector<std::string>& names) {
    std::unique_lock lock(g_mu);
    std::vector<PlayerStats> out;
    out.reserve(names.size());
    for (const auto& n : names) {
        auto it = g_cache.find(Lower(n));
        if (it != g_cache.end()) {
            out.push_back(it->second);
        } else {
            PlayerStats s;
            s.name = n;
            s.requested = false;
            out.push_back(s);
        }
    }
    lock.unlock();
    for (auto& s : out) notes::AddTag(s);
    return out;
}

void Update(const std::string& name, const std::function<void(PlayerStats&)>& change) {
    std::lock_guard lock(g_mu);
    auto it = g_cache.find(Lower(name));
    if (it != g_cache.end()) {
        change(it->second);
        g_dirty = true;
    }
}

std::vector<std::pair<std::string, std::string>> Resolved() {
    std::lock_guard lock(g_mu);
    std::vector<std::pair<std::string, std::string>> out;
    for (const auto& [key, s] : g_cache)
        if (s.state == State::Ok && !s.uuid.empty()) out.emplace_back(s.name, s.uuid);
    return out;
}

void Retry(const std::string& name) {
    {
        std::lock_guard lock(g_mu);
        g_cache.erase(Lower(name));
        g_retry.erase(Lower(name));
    }
    Request(name, Priority::Lobby);
}

void ClearCache() {
    std::lock_guard lock(g_mu);
    g_cache.clear();
    g_queue.clear();
    g_inFlight.clear();
    g_retry.clear();
    g_tagsAsked.clear();
    g_dirty = false;
    std::error_code ec;
    std::filesystem::remove(CacheFile(), ec);
}

void SetApiKey(const std::string& key) {
    {
        std::lock_guard lock(g_mu);
        if (g_apiKey != key) {
            std::lock_guard rate(g_rateMu);
            g_rateRemaining = -1;
            g_rateResetAt = 0;
        }
        g_apiKey = key;
        g_refusedUntil = 0;
        g_answeredAt = 0;
        g_lastTrouble.clear();
        g_retry.clear();  // whoever is still on screen is asked for again within a second
    }
    g_cv.notify_one();
}

}  // namespace goose::stats
