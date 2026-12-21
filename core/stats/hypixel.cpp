#include "stats/hypixel.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <nlohmann/json.hpp>
#include <thread>
#include <unordered_map>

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
std::atomic<bool> g_running{false};
std::thread g_worker;
std::string g_apiKey;  // guarded by g_mu

std::string Lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    return s;
}

void Store(BedwarsStats s) {
    std::lock_guard lock(g_mu);
    auto it = g_cache.find(Lower(s.name));
    if (it != g_cache.end() && it->second.uuid == s.uuid && !s.uuid.empty()) {
        // A fresh Hypixel lookup of the same player keeps what the other providers found.
        s.tags = it->second.tags;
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
    g_cache[Lower(s.name)] = std::move(s);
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

    auto hyp = http::Get("https://api.hypixel.net/v2/player?uuid=" + uuid, {{L"API-Key", paths::Widen(apiKey)}});
    if (hyp.status != 200) {
        s.state = State::Error;
        s.error = hyp.status == 403 ? "invalid API key" : hyp.status == 429 ? "rate limited" : "hypixel " + std::to_string(hyp.status);
        return s;
    }
    auto j = nlohmann::json::parse(hyp.body, nullptr, false);
    if (!j.is_object()) {
        s.state = State::Error;
        s.error = "bad hypixel reply";
        return s;
    }
    const nlohmann::json player = j.contains("player") ? j["player"] : nlohmann::json();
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
    while (g_running) {
        std::string name, apiKey;
        {
            std::unique_lock lock(g_mu);
            g_cv.wait(lock, [] { return !g_queue.empty() || !g_running; });
            if (!g_running) break;
            name = g_queue.front();
            g_queue.pop_front();
            apiKey = g_apiKey;
        }
        BedwarsStats s = Lookup(name, apiKey);
        if (s.error == "rate limited") {
            std::this_thread::sleep_for(std::chrono::seconds(5));
            std::lock_guard lock(g_mu);
            g_queue.push_back(name);  // try again later
            continue;
        }
        GLOG("stats %s: %s%s%s", name.c_str(),
             s.state == State::Ok ? "ok" : s.state == State::Nicked ? "nick" : s.state == State::NoKey ? "no key" : "error",
             s.error.empty() ? "" : " - ", s.error.c_str());
        const bool resolved = s.state == State::Ok && !s.uuid.empty();
        const std::string uuid = s.uuid;
        Store(std::move(s));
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

double BedwarsStar(long long xp) {
    // Each prestige is 100 levels and 487,000 XP. Levels 1-4 of a prestige cost 500/1000/2000/3500, the rest 5000.
    constexpr long long kPerPrestige = 487000;
    constexpr long long kEarly[] = {500, 1000, 2000, 3500};
    double level = 100.0 * (double)(xp / kPerPrestige);
    long long rest = xp % kPerPrestige;
    for (long long cost : kEarly) {
        if (rest < cost) return level + (double)rest / cost;
        rest -= cost;
        level += 1;
    }
    return level + (double)rest / 5000.0;
}

void Start() {
    if (g_running.exchange(true)) return;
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
}

void Request(const std::string& name) {
    {
        std::lock_guard lock(g_mu);
        auto key = Lower(name);
        if (g_cache.count(key)) return;
        BedwarsStats pending;
        pending.name = name;
        g_cache[key] = pending;
        g_queue.push_back(name);
    }
    g_cv.notify_one();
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
    if (it != g_cache.end()) change(it->second);
}

std::vector<std::pair<std::string, std::string>> Resolved() {
    std::lock_guard lock(g_mu);
    std::vector<std::pair<std::string, std::string>> out;
    for (const auto& [key, s] : g_cache)
        if (s.state == State::Ok && !s.uuid.empty()) out.emplace_back(s.name, s.uuid);
    return out;
}

void ClearCache() {
    std::lock_guard lock(g_mu);
    g_cache.clear();
    g_queue.clear();
}

void SetApiKey(const std::string& key) {
    {
        std::lock_guard lock(g_mu);
        g_apiKey = key;
        for (auto& [k, s] : g_cache) {
            if (s.state == State::NoKey || s.state == State::Error) {
                s.state = State::Pending;
                g_queue.push_back(s.name);
            }
        }
    }
    g_cv.notify_one();
}

}  // namespace goose::stats
