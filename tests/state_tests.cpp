// Tests for the parts with state: the stats cache and its retries, the tag services, encounters and
// the config file. The real code runs, threads included, against a made-up network and a temporary
// folder. Takes about 10 seconds, most of it waiting for a retry.
#include <windows.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>

#include <nlohmann/json.hpp>

#include "config.h"
#include "core.h"
#include "net/http.h"
#include "stats/encounters.h"
#include "stats/hypixel.h"
#include "stats/providers.h"
#include "util/crash.h"
#include "util/log.h"
#include "util/paths.h"
#include "util/threads.h"

namespace fs = std::filesystem;
using nlohmann::json;
using goose::stats::State;

#ifndef _WIN32
unsigned long long GetTickCount64() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count() + 10'000'000;
}
#endif

// ---- What the tested code needs from the rest of Gooseify -----------------------------------
namespace {
std::atomic<bool> g_unload{false};
std::mutex g_netMu;
std::map<std::string, int> g_asked;    // host/player -> requests
std::map<std::string, int> g_failing;  // host/player -> status to answer with
std::string g_goodKey = "good";
bool g_noRequestsLeft = false;

fs::path Folder() {
    static const fs::path dir = [] {
        const auto d = fs::temp_directory_path() / ("gooseify_tests_" + std::to_string(GetTickCount64()));
        fs::create_directories(d);
        return d;
    }();
    return dir;
}

int Asked(const std::string& what) {
    std::lock_guard lock(g_netMu);
    return g_asked[what];
}
void Fail(const std::string& what, int status) {  // 0: works again
    std::lock_guard lock(g_netMu);
    if (status) g_failing[what] = status;
    else g_failing.erase(what);
}
}  // namespace

namespace goose {
bool UnloadRequested() { return g_unload; }
}
namespace goose::log {
void Write(const char*, ...) {}
}
namespace goose::threads {
void Track(std::thread*) {}
}
namespace goose::crash {
void InstallTerminateHandler() {}
void LogException(const char* where, const std::exception* e) { std::printf("  (caught in %s: %s)\n", where, e ? e->what() : "?"); }
}
namespace goose::paths {
fs::path DataDir() { return Folder(); }
bool WriteAtomic(const fs::path& file, const std::string& content) {
    std::ofstream(file, std::ios::binary) << content;
    return true;
}
std::wstring Widen(const std::string& s) { return {s.begin(), s.end()}; }
std::string Narrow(const std::wstring& s) {
    std::string out;
    for (wchar_t c : s) out += (char)c;
    return out;
}
}
namespace goose::http {
std::string Response::Header(const std::string& name) const {
    for (const auto& [k, v] : headers)
        if (k == name) return v;
    return {};
}
// A player's uuid is "id-" and their name, so every service's URL ends in the name.
Response Get(const std::string& url, const Headers& headers) {
    const std::string who = url.substr(url.find_last_of("/=-") + 1);
    const std::string host = url.find("mojang") != std::string::npos    ? "mojang"
                             : url.find("hypixel") != std::string::npos ? "hypixel"
                                                                        : "urchin";
    std::lock_guard lock(g_netMu);
    const std::string what = host + "/" + who;
    ++g_asked[what];
    Response r;
    r.status = 200;
    if (auto f = g_failing.find(what); f != g_failing.end()) {
        r.status = f->second;
    } else if (host == "mojang") {
        r.body = json{{"id", "id-" + who}}.dump();
    } else if (host == "hypixel") {
        if (headers.empty() || paths::Narrow(headers[0].second) != g_goodKey) r.status = 403;
        else r.body = json{{"player", {{"stats", {{"Bedwars", {{"final_kills_bedwars", 10}}}}}}}}.dump();
        if (g_noRequestsLeft) r.headers = {{"RateLimit-Remaining", "0"}, {"RateLimit-Reset", "100"}};
    } else {
        r.body = R"({"tags":[{"tag_type":"sniper"}]})";
    }
    return r;
}
}  // namespace goose::http

// ---- Tests ------------------------------------------------------------------------------------
namespace {
int g_checks = 0, g_failures = 0;
#define CHECK(cond)                                                      \
    do {                                                                 \
        ++g_checks;                                                      \
        if (!(cond)) {                                                   \
            ++g_failures;                                                \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                \
    } while (0)

using namespace goose;

stats::BedwarsStats Of(const std::string& name) { return stats::Snapshot({name})[0]; }

// Asks for the player again and again, as the game loop does, until it holds or time runs out.
bool Until(const std::string& name, const std::function<bool(const stats::BedwarsStats&)>& holds, int ms = 3000) {
    const auto end = GetTickCount64() + ms;
    do {
        stats::Request(name);
        if (holds(Of(name))) return true;
        Sleep(20);
    } while (GetTickCount64() < end);
    return false;
}
bool Ok(const stats::BedwarsStats& s) { return s.state == State::Ok; }

void ConfigTests() {
    const auto file = Folder() / "config.json";
    const std::string text = R"({"version":1,"hypixelApiKey":"abc","menuKey":"oops","urchinKey":"def","compactRows":true})";
    std::ofstream(file) << text;
    LoadConfig();
    CHECK(Cfg().hypixelApiKey == "abc");
    CHECK(Cfg().menuKey == 0xA1);  // the wrong type: its default
    CHECK(Cfg().urchinKey == "def");  // and nothing after it is lost
    CHECK(Cfg().compactRows);
    int copies = 0;
    for (const auto& f : fs::directory_iterator(Folder())) {
        if (f.path().filename().string().rfind("config.damaged-", 0) != 0) continue;
        ++copies;
        std::ifstream in(f.path());
        CHECK(std::string(std::istreambuf_iterator<char>(in), {}) == text);
    }
    CHECK(copies == 1);
    SaveConfig();
    LoadConfig();
    CHECK(Cfg().urchinKey == "def");
}

void EncounterTests() {
    encounters::Start();
    encounters::Record({"Me", "Them"}, "mini1", "Me");
    encounters::Record({"Me", "Them"}, "mini1", "Me");  // the same game
    encounters::Record({"Me", "Them"}, "mini2", "Me");
    CHECK(encounters::Count() == 1);
    CHECK(encounters::TimesBefore("them", "mini2") == 1);
    encounters::Stop();  // saves
    std::ifstream in(Folder() / "encounters.json");
    const auto j = json::parse(in, nullptr, false);
    CHECK(j.is_array() && j.size() == 1 && j[0]["games"] == 2);
}

void StatsTests() {
    const long long now = (long long)std::time(nullptr);
    std::ofstream(Folder() / "stats_cache.json")
        << json{{"version", 1},
                {"players", {{{"name", "Cached"}, {"uuid", "id-Cached"}, {"finals", 1}, {"fetchedAt", now}},
                             {{"name", "Ageing"}, {"uuid", "id-Ageing"}, {"finals", 1}, {"fetchedAt", now - 30 * 60 + 2}}}}};
    Cfg() = {};
    Cfg().urchinKey = "key";
    Cfg().urchinMonthly = false;
    Cfg().bordicWinstreak = false;
    stats::SetApiKey("good");
    stats::providers::ApplyConfig();
    stats::Start();
    stats::providers::Start();

    // From the disk cache: not looked up again, but the tag services are asked.
    CHECK(Until("Cached", [](auto& s) { return s.tags.size() == 1 && !s.tagsPending; }));
    CHECK(Asked("hypixel/Cached") == 0);
    CHECK(Asked("urchin/Cached") == 1);

    // A tag service that fails says so, instead of looking like "no tags".
    Fail("urchin/Unlucky", 502);
    CHECK(Until("Unlucky", [](auto& s) { return s.tagsFailed && !s.tagsPending; }));
    CHECK(Of("Unlucky").tags.empty());
    CHECK(stats::providers::Names(Of("Unlucky").tagsFailed) == "Urchin");

    // Stats that turn 30 minutes old are refreshed. If that fails, the old ones stay.
    CHECK(Until("Ageing", [](auto& s) { return s.finals == 10; }, 6000));

    // A failed lookup is tried again by itself, but not at once.
    Fail("mojang/Flaky", 500);
    CHECK(Until("Flaky", [](auto& s) { return s.state == State::Error; }));
    CHECK(!Until("Flaky", Ok, 500));
    CHECK(Asked("mojang/Flaky") == 1);
    Fail("mojang/Flaky", 0);
    CHECK(Until("Flaky", Ok, 8000));

    // Clearing the cache looks players up again.
    const int before = Asked("hypixel/Flaky");
    stats::ClearCache();
    CHECK(Until("Flaky", Ok));
    CHECK(Asked("hypixel/Flaky") == before + 1);

    // A refused key isn't used again for the same player; a new one is.
    stats::SetApiKey("expired");
    CHECK(Until("Newcomer", [](auto& s) { return s.state == State::Error; }));
    Until("Newcomer", Ok, 6000);
    CHECK(Asked("hypixel/Newcomer") == 1);
    stats::SetApiKey("good");
    CHECK(Until("Newcomer", Ok));

    // Unloading doesn't wait for the rate limit to reset.
    {
        std::lock_guard lock(g_netMu);
        g_noRequestsLeft = true;
    }
    CHECK(Until("Last", Ok));
    stats::Request("Waiting");
    Sleep(500);
    CHECK(Asked("mojang/Waiting") == 1);
    CHECK(Asked("hypixel/Waiting") == 0);
    const auto start = GetTickCount64();
    g_unload = true;
    stats::providers::Stop();
    stats::Stop();
    CHECK(GetTickCount64() - start < 2000);
}
}  // namespace

int main() {
    ConfigTests();
    EncounterTests();
    StatsTests();
    std::error_code ec;
    fs::remove_all(Folder(), ec);
    std::printf("%d checks, %d failed\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
