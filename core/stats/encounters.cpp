#include "stats/encounters.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <ctime>
#include <fstream>
#include <mutex>
#include <nlohmann/json.hpp>
#include <thread>
#include <unordered_map>

#include "util/crash.h"
#include "util/log.h"
#include "util/paths.h"
#include "util/threads.h"

namespace goose::encounters {

namespace {
std::mutex g_mu;
std::unordered_map<std::string, Entry> g_byKey;  // key: lower-case name (Minecraft names ignore case)

// Saving a long history takes a while, and games start on the game thread, so another thread does it.
std::condition_variable g_cv;
std::atomic<bool> g_running{false};
bool g_dirty = false;  // changed since the last save (guarded by g_mu)
std::thread g_saver;

std::string Lower(std::string s) {
    for (auto& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

std::filesystem::path File() { return paths::DataDir() / L"encounters.json"; }

void MarkDirty() {  // g_mu held
    g_dirty = true;
    g_cv.notify_all();
}

void SaveIfDirty() {
    std::vector<Entry> entries;
    {
        std::lock_guard lock(g_mu);
        if (!g_dirty) return;
        g_dirty = false;
        entries.reserve(g_byKey.size());
        for (const auto& [key, e] : g_byKey) entries.push_back(e);
    }
    nlohmann::json arr = nlohmann::json::array();
    for (const auto& e : entries)
        arr.push_back({{"name", e.name}, {"games", e.games}, {"first", e.first}, {"last", e.last}, {"server", e.lastServer},
                       {"mode", stats::Id(e.mode)}});
    if (!paths::WriteAtomic(File(), arr.dump())) GLOG("couldn't save encounters.json");
}

void SaveLoop() {
    while (g_running) {
        {
            std::unique_lock lock(g_mu);
            g_cv.wait(lock, [] { return g_dirty || !g_running; });
            // The lobby fills in over a second or two: save it once.
            g_cv.wait_for(lock, std::chrono::seconds(2), [] { return !g_running.load(); });
        }
        SaveIfDirty();
    }
}

void Load() {
    std::ifstream in(File());
    if (!in) return;
    auto arr = nlohmann::json::parse(in, nullptr, false);
    if (!arr.is_array()) {
        GLOG("encounters.json is unreadable; starting a new history");
        return;
    }
    std::lock_guard lock(g_mu);
    for (const auto& j : arr) {
        if (!j.is_object() || !j.contains("name") || !j["name"].is_string()) continue;
        Entry e;
        e.name = j["name"].get<std::string>();
        auto num = [&](const char* k) { return j.contains(k) && j[k].is_number() ? j[k].get<long long>() : 0LL; };
        e.games = (int)num("games");
        e.first = num("first");
        e.last = num("last");
        if (j.contains("server") && j["server"].is_string()) e.lastServer = j["server"].get<std::string>();
        if (j.contains("mode") && j["mode"].is_string()) e.mode = stats::ModeFromId(j["mode"].get<std::string>());  // older entries are all Bed Wars
        g_byKey[Lower(e.name)] = e;
    }
    GLOG("encounters: %zu players", g_byKey.size());
}
}  // namespace

void Start() {
    if (g_running.exchange(true)) return;
    crash::Guard("encounters", Load);
    g_saver = std::thread([] {
        crash::InstallTerminateHandler();
        while (g_running && !crash::Guard("encounters", SaveLoop)) std::this_thread::sleep_for(std::chrono::seconds(1));
    });
    threads::Track(&g_saver);
}

void Stop() {
    {
        std::lock_guard lock(g_mu);  // so the waiting thread can't miss the wake-up
        g_running = false;
    }
    g_cv.notify_all();
    if (g_saver.joinable()) g_saver.join();
    SaveIfDirty();
}

void Record(const std::vector<std::string>& names, const std::string& server, const std::string& self,
            stats::GameMode mode) {
    if (server.empty()) return;  // callers only record players from games
    const long long now = (long long)std::time(nullptr);
    std::lock_guard lock(g_mu);
    bool changed = false;
    for (const auto& n : names) {
        if (n.empty() || Lower(n) == Lower(self)) continue;
        Entry& e = g_byKey[Lower(n)];
        e.name = n;  // keep the latest capitalisation
        if (!e.first) e.first = now;
        e.last = now;
        if (e.lastServer != server) {  // a second /who in the same game doesn't count twice
            ++e.games;
            e.lastServer = server;
            changed = true;
        }
        if (e.mode != mode) {  // a /who can come before the sidebar says which mode this is
            e.mode = mode;
            changed = true;
        }
    }
    if (changed) MarkDirty();
}

int TimesBefore(const std::string& name, const std::string& currentServer) {
    std::lock_guard lock(g_mu);
    auto it = g_byKey.find(Lower(name));
    if (it == g_byKey.end()) return 0;
    const Entry& e = it->second;
    return e.games - (!currentServer.empty() && e.lastServer == currentServer ? 1 : 0);
}

std::vector<Entry> Recent(const std::string& filter, size_t max) {
    const std::string f = Lower(filter);
    std::vector<Entry> out;
    {
        std::lock_guard lock(g_mu);
        for (const auto& [key, e] : g_byKey)
            if (f.empty() || key.find(f) != std::string::npos) out.push_back(e);
    }
    std::sort(out.begin(), out.end(), [](const Entry& a, const Entry& b) { return a.last > b.last; });
    if (out.size() > max) out.resize(max);
    return out;
}

size_t Count() {
    std::lock_guard lock(g_mu);
    return g_byKey.size();
}

void Clear() {
    std::lock_guard lock(g_mu);
    g_byKey.clear();
    MarkDirty();
}

}  // namespace goose::encounters
