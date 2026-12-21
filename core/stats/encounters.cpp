#include "stats/encounters.h"

#include <algorithm>
#include <cctype>
#include <ctime>
#include <fstream>
#include <mutex>
#include <nlohmann/json.hpp>
#include <unordered_map>

#include "util/log.h"
#include "util/paths.h"

namespace goose::encounters {

namespace {
std::mutex g_mu;
std::unordered_map<std::string, Entry> g_byKey;  // key: lower-case name (Minecraft names ignore case)

std::string Lower(std::string s) {
    for (auto& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

std::filesystem::path File() { return paths::DataDir() / L"encounters.json"; }

void Save() {  // g_mu held
    nlohmann::json arr = nlohmann::json::array();
    for (const auto& [key, e] : g_byKey)
        arr.push_back({{"name", e.name}, {"games", e.games}, {"first", e.first}, {"last", e.last}, {"server", e.lastServer}});
    // Write a temp file and swap it in, so a crash mid-write can't lose the history.
    const auto tmp = paths::DataDir() / L"encounters.json.tmp";
    {
        std::ofstream out(tmp, std::ios::trunc);
        if (!out) return;
        out << arr.dump();
    }
    std::error_code ec;
    std::filesystem::rename(tmp, File(), ec);
    if (ec) GLOG("couldn't save encounters: %s", ec.message().c_str());
}
}  // namespace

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
        g_byKey[Lower(e.name)] = e;
    }
    GLOG("encounters: %zu players", g_byKey.size());
}

void Record(const std::vector<std::string>& names, const std::string& server, const std::string& self) {
    if (server.rfind("mini", 0) != 0) return;  // lobbies and unknown servers aren't games
    const long long now = (long long)std::time(nullptr);
    std::lock_guard lock(g_mu);
    int added = 0;
    for (const auto& n : names) {
        if (n.empty() || Lower(n) == Lower(self)) continue;
        Entry& e = g_byKey[Lower(n)];
        e.name = n;  // keep the latest capitalisation
        if (!e.first) e.first = now;
        e.last = now;
        if (e.lastServer != server) {  // a second /who in the same game doesn't count twice
            ++e.games;
            e.lastServer = server;
            ++added;
        }
    }
    if (added) Save();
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
    Save();
}

}  // namespace goose::encounters
