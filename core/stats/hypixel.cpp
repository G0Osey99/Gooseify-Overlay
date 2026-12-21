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

#include "core.h"
#include "net/http.h"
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
std::deque<std::string> g_queue;
std::unordered_map<std::string, BedwarsStats> g_cache;  // key: lowercase name
// All keyed by lowercase name and guarded by g_mu.
std::unordered_set<std::string> g_inFlight;  // in the queue or being looked up
struct RetryState {
    int tries = 0;
    ULONGLONG at = 0;  // GetTickCount64 of the next try; kNever: not until the key changes
};
std::unordered_map<std::string, RetryState> g_retry;     // players whose last lookup failed
std::unordered_map<std::string, ULONGLONG> g_tagsAsked;  // when the tag services were last asked
constexpr ULONGLONG kNever = ~0ULL;
constexpr ULONGLONG kTagsAgainMs = 60'000;
std::atomic<bool> g_running{false};
std::thread g_worker;
std::string g_apiKey;  // guarded by g_mu
bool g_dirty = false;  // the cache changed since it was last saved (guarded by g_mu)
std::string Lower(std::string s);  // below
ULONGLONG g_lastDiskSave = 0;

// How long stats are good for: in memory, and on disk so re-injecting doesn't look the whole lobby up again.
constexpr long long kDiskCacheSec = 30 * 60;
constexpr ULONGLONG kDiskSaveEveryMs = 30'000;
std::filesystem::path CacheFile() { return paths::DataDir() / L"stats_cache.json"; }

// ---- Hypixel's rate limit ------------------------------------------------------------------
// Every reply says how many requests are left in the current window (RateLimit-Remaining) and how
// many seconds until it resets (RateLimit-Reset). When none are left, wait for the reset instead of
// being refused; after a 429, wait as long as Hypixel says.
std::mutex g_rateMu;
int g_rateRemaining = -1;       // -1: not known yet
ULONGLONG g_rateResetAt = 0;    // GetTickCount64 when the window resets

int HeaderInt(const http::Response& r, const char* name) {
    const std::string v = r.Header(name);
    return v.empty() ? -1 : std::atoi(v.c_str());
}

// False if Gooseify is unloading, so the request shouldn't be made.
bool WaitForRateLimit() {
    ULONGLONG wait = 0;
    {
        std::lock_guard lock(g_rateMu);
        const ULONGLONG now = GetTickCount64();
        if (g_rateRemaining == 0 && now < g_rateResetAt) wait = (std::min)(g_rateResetAt - now, (ULONGLONG)120'000);
    }
    if (wait) {
        GLOG("hypixel: rate limit reached, waiting %llus", wait / 1000);
        const ULONGLONG until = GetTickCount64() + wait;
        while (GetTickCount64() < until && !UnloadRequested()) std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    return !UnloadRequested();
}

void NoteRateLimit(const http::Response& r) {
    std::lock_guard lock(g_rateMu);
    const ULONGLONG now = GetTickCount64();
    const int remaining = HeaderInt(r, "RateLimit-Remaining");
    const int reset = HeaderInt(r, "RateLimit-Reset");
    if (r.status == 429) {
        const int retry = HeaderInt(r, "Retry-After");
        g_rateRemaining = 0;
        g_rateResetAt = now + 1000ULL * (reset > 0 ? reset : retry > 0 ? retry : 10);
        return;
    }
    if (remaining >= 0) g_rateRemaining = remaining;
    if (reset >= 0) g_rateResetAt = now + 1000ULL * reset;
}

// ---- Disk cache ----------------------------------------------------------------------------
nlohmann::json ToJson(const BedwarsStats& s) {
    nlohmann::json tags = nlohmann::json::array();
    for (const auto& t : s.tags)
        tags.push_back({{"source", t.source}, {"short", t.shortText}, {"label", t.label}, {"reason", t.reason},
                        {"color", t.color}, {"verified", t.verified}, {"info", t.info},
                        {"legendBadge", t.legendBadge}, {"legendText", t.legendText}});
    return {{"name", s.name}, {"uuid", s.uuid}, {"nicked", s.state == State::Nicked}, {"stars", s.stars},
            {"finals", s.finals}, {"finalDeaths", s.finalDeaths}, {"wins", s.wins}, {"losses", s.losses},
            {"beds", s.beds}, {"bedsLost", s.bedsLost}, {"winstreak", s.winstreak},
            {"winstreakFromBordic", s.winstreakFromBordic}, {"winstreakApprox", s.winstreakApprox},
            {"monthlyFinals", s.monthlyFinals}, {"monthlyFinalDeaths", s.monthlyFinalDeaths},
            {"pingAvg", s.pingAvg}, {"pingMin", s.pingMin}, {"pingMax", s.pingMax}, {"pingDay", s.pingDay},
            {"tags", tags}, {"fetchedAt", s.fetchedAt}};
}

BedwarsStats FromJson(const nlohmann::json& j) {
    BedwarsStats s;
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
        if (!p.is_object()) continue;
        BedwarsStats s = FromJson(p);
        if (s.name.empty() || now - s.fetchedAt > kDiskCacheSec) continue;  // too old: look it up again
        g_cache[Lower(s.name)] = std::move(s);
        ++kept;
    }
    GLOG("stats cache: %d players from the last %d minutes", kept, (int)(kDiskCacheSec / 60));
}

void SaveDiskCache() {
    nlohmann::json players = nlohmann::json::array();
    {
        std::lock_guard lock(g_mu);
        if (!g_dirty) return;
        g_dirty = false;
        const long long now = (long long)std::time(nullptr);
        for (const auto& [key, s] : g_cache)
            if ((s.state == State::Ok || s.state == State::Nicked) && now - s.fetchedAt <= kDiskCacheSec)
                players.push_back(ToJson(s));
    }
    g_lastDiskSave = GetTickCount64();
    if (!paths::WriteAtomic(CacheFile(), nlohmann::json{{"version", 1}, {"players", players}}.dump()))
        GLOG("couldn't save stats_cache.json");
}

std::string Lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    return s;
}

constexpr const char* kBadKey = "invalid API key";

// Publishes a finished lookup made with apiKey. One lock for all of it, so a key change comes either
// before (false: that answer was the old key's; the player is queued again) or after, never between.
bool Store(BedwarsStats s, const std::string& apiKey) {
    std::lock_guard lock(g_mu);
    if ((s.state == State::Error || s.state == State::NoKey) && g_apiKey != apiKey) {
        g_queue.push_back(s.name);
        return false;
    }
    const std::string key = Lower(s.name);
    g_inFlight.erase(key);
    if (s.state == State::Ok && !s.uuid.empty()) g_tagsAsked[key] = GetTickCount64();  // the worker asks them next
    auto it = g_cache.find(key);
    if (s.state == State::Error || s.state == State::NoKey) {
        RetryState& r = g_retry[key];
        // 5 s, 15 s, 45 s... up to 5 minutes. A missing or refused key stays so until it changes.
        ULONGLONG wait = 5000;
        for (int i = 0; i < r.tries && wait < 300'000; ++i) wait *= 3;
        ++r.tries;
        r.at = s.state == State::NoKey || s.error == kBadKey ? kNever : GetTickCount64() + (std::min)(wait, (ULONGLONG)300'000);
    } else {
        g_retry.erase(key);
    }
    // A refresh that didn't work out: stats that are a bit old beat none.
    if ((s.state == State::Error || s.state == State::NoKey) && it != g_cache.end() &&
        (it->second.state == State::Ok || it->second.state == State::Nicked))
        return true;
    if (it != g_cache.end() && it->second.uuid == s.uuid && !s.uuid.empty()) {
        // A fresh Hypixel lookup of the same player keeps what the other providers found.
        s.tags = it->second.tags;
        s.tagsPending = it->second.tagsPending;
        s.tagsFailed = it->second.tagsFailed;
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

// Queues a lookup unless one is already on its way. g_mu held.
void EnqueueLocked(const std::string& name) {
    if (g_inFlight.insert(Lower(name)).second) g_queue.push_back(name);
}

// Whether a cached player should be looked up again. g_mu held.
bool DueLocked(const std::string& key, const BedwarsStats& s) {
    const bool have = s.state == State::Ok || s.state == State::Nicked;
    if (!have && s.state != State::Error) return false;  // on its way, or waiting for a key
    if (have && (long long)std::time(nullptr) - s.fetchedAt <= kDiskCacheSec) return false;
    const auto r = g_retry.find(key);
    return r == g_retry.end() || (r->second.at != kNever && GetTickCount64() >= r->second.at);
}

BedwarsStats Lookup(const std::string& name, const std::string& apiKey, std::string* questsJson = nullptr) {
    BedwarsStats s;
    s.name = name;
    if (apiKey.empty()) {
        s.state = State::NoKey;
        return s;
    }

    auto mojang = http::Get("https://api.mojang.com/users/profiles/minecraft/" + name);
    if (mojang.status == 204 || mojang.status == 404) {
        s.state = State::Nicked;  // no Mojang account with this name: almost always a Hypixel nick
        s.fetchedAt = (long long)std::time(nullptr);
        return s;
    }
    if (mojang.status != 200) {
        s.state = State::Error;
        s.error = "mojang " + std::to_string(mojang.status);
        return s;
    }
    auto profile = nlohmann::json::parse(mojang.body, nullptr, false);
    std::string uuid = profile.is_object() ? profile.value("id", "") : "";
    if (uuid.empty()) {
        s.state = State::Error;
        s.error = "bad mojang reply";
        return s;
    }
    s.uuid = uuid;

    if (!WaitForRateLimit()) {
        s.state = State::Error;
        s.error = "unloading";
        return s;
    }
    auto hyp = http::Get("https://api.hypixel.net/v2/player?uuid=" + uuid, {{L"API-Key", paths::Widen(apiKey)}});
    NoteRateLimit(hyp);
    if (hyp.status != 200) {
        s.state = State::Error;
        s.error = hyp.status == 403 ? kBadKey : hyp.status == 429 ? "rate limited" : "hypixel " + std::to_string(hyp.status);
        return s;
    }
    auto j = nlohmann::json::parse(hyp.body, nullptr, false);
    if (!j.is_object()) {
        s.state = State::Error;
        s.error = "bad hypixel reply";
        return s;
    }
    const nlohmann::json player = j.contains("player") ? j["player"] : nlohmann::json();
    s.fetchedAt = (long long)std::time(nullptr);
    if (!player.is_object()) {  // real account that has never joined Hypixel
        s.state = State::Ok;
        return s;
    }
    if (questsJson && player.contains("quests") && player["quests"].is_object()) *questsJson = player["quests"].dump();

    const auto bw = player.contains("stats") && player["stats"].contains("Bedwars") ? player["stats"]["Bedwars"]
                                                                                   : nlohmann::json::object();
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

void WorkerLoop() {
    while (g_running && !UnloadRequested()) {
        std::string name, apiKey;
        {
            std::unique_lock lock(g_mu);
            g_cv.wait_for(lock, std::chrono::seconds(5), [] { return !g_queue.empty() || !g_running; });
            if (!g_running) break;
            if (g_queue.empty()) {  // idle: a good moment to save the cache
                lock.unlock();
                if (GetTickCount64() - g_lastDiskSave >= kDiskSaveEveryMs) SaveDiskCache();
                continue;
            }
            name = g_queue.front();
            g_queue.pop_front();
            apiKey = g_apiKey;
        }
        BedwarsStats s;
        if (!crash::Guard("player lookup", [&] { s = Lookup(name, apiKey); })) {
            s = {};
            s.name = name;
            s.state = State::Error;
            s.error = "unexpected reply";
        }
        if (s.error == "rate limited") {  // the next lookup waits for the window to reset
            std::this_thread::sleep_for(std::chrono::seconds(1));
            std::lock_guard lock(g_mu);
            g_queue.push_back(name);  // try again later
            continue;
        }
        GLOG("stats %s: %s%s%s", name.c_str(),
             s.state == State::Ok ? "ok" : s.state == State::Nicked ? "nick" : s.state == State::NoKey ? "no key" : "error",
             s.error.empty() ? "" : " - ", s.error.c_str());
        const bool resolved = s.state == State::Ok && !s.uuid.empty();
        const std::string uuid = s.uuid;
        if (!Store(std::move(s), apiKey)) continue;
        if (resolved) providers::Enqueue(name, uuid);  // tags, monthly stats, winstreak estimate
        std::this_thread::sleep_for(std::chrono::milliseconds(120));  // stay well under Hypixel's rate limit
    }
}
}  // namespace

BedwarsStats LookupNow(const std::string& name, std::string* questsJson) {
    std::string key;
    {
        std::lock_guard lock(g_mu);
        key = g_apiKey;
    }
    return Lookup(name, key, questsJson);
}

void Start() {
    if (g_running.exchange(true)) return;
    crash::Guard("stats cache", LoadDiskCache);
    g_worker = std::thread([] {
        crash::InstallTerminateHandler();
        while (g_running && !crash::Guard("stats worker", WorkerLoop)) Sleep(1000);  // restart after a logged error
    });
    threads::Track(&g_worker);
}

void Stop() {
    {
        std::lock_guard lock(g_mu);
        g_running = false;
    }
    g_cv.notify_all();
    if (g_worker.joinable()) g_worker.join();
    SaveDiskCache();
}

void Request(const std::string& name) {
    std::string uuid;
    unsigned services = 0;  // tag services to ask
    {
        std::lock_guard lock(g_mu);
        const auto key = Lower(name);
        const auto it = g_cache.find(key);
        if (it == g_cache.end()) {
            BedwarsStats pending;
            pending.name = name;
            g_cache[key] = pending;
            EnqueueLocked(name);
        } else if (DueLocked(key, it->second)) {
            EnqueueLocked(name);
        } else if (it->second.state == State::Ok && !it->second.uuid.empty()) {
            // From the disk cache, the tag services haven't been asked yet; or one couldn't answer.
            const BedwarsStats& s = it->second;
            const auto asked = g_tagsAsked.find(key);
            if (asked == g_tagsAsked.end()) services = ~0u;
            else if (GetTickCount64() - asked->second >= kTagsAgainMs) services = s.tagsFailed & ~s.tagsPending;
            if (services) {
                g_tagsAsked[key] = GetTickCount64();
                uuid = s.uuid;
            }
        }
    }
    g_cv.notify_one();
    if (services) providers::Enqueue(name, uuid, services);
}

std::vector<BedwarsStats> Snapshot(const std::vector<std::string>& names) {
    std::lock_guard lock(g_mu);
    std::vector<BedwarsStats> out;
    out.reserve(names.size());
    for (const auto& n : names) {
        auto it = g_cache.find(Lower(n));
        if (it != g_cache.end()) {
            out.push_back(it->second);
        } else {
            BedwarsStats s;
            s.name = n;
            out.push_back(s);
        }
    }
    return out;
}

void Update(const std::string& name, const std::function<void(BedwarsStats&)>& change) {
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
    Request(name);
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
        g_apiKey = key;
        g_retry.clear();
        for (auto& [k, s] : g_cache) {
            if (s.state == State::NoKey || s.state == State::Error) {
                s.state = State::Pending;
                EnqueueLocked(s.name);
            }
        }
    }
    g_cv.notify_one();
}

}  // namespace goose::stats
