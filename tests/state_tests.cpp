// Tests for the parts with state: the stats cache and its retries, the tag services, encounters, the
// config file and auto requeue. The real code runs, threads included, against a made-up network and a
// temporary folder. Takes about 20 seconds, most of it waiting for retries and delays.
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "config.h"
#include "core.h"
#include "game/autoplay.h"
#include "game/chat.h"
#include "game/card.h"
#include "game/game.h"
#include "game/lookup.h"
#include "net/http.h"
#include "notify.h"
#include "stats/backup.h"
#include "stats/encounters.h"
#include "stats/hypixel.h"
#include "stats/notes.h"
#include "stats/providers.h"
#include "util/crash.h"
#include "util/log.h"
#include "util/paths.h"
#include "util/secret.h"
#include "util/threads.h"

namespace fs = std::filesystem;
using nlohmann::json;
using goose::stats::State;

#ifndef _WIN32
std::atomic<unsigned long long> g_later{0};  // moves the clock on
unsigned long long GetTickCount64() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count() + 10'000'000 + g_later;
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
int g_requestsLeft = -1;  // of 300, if not -1
bool g_badHypixel = false;  // Hypixel answers with nonsense
bool g_garbled = false;   // the tag service answers with nonsense
int g_batches = 0;
std::string g_badKey;               // Bordic refuses this one
std::set<std::string> g_held;        // "Held..." players Bordic has been asked about: it takes half a second over them
#define CHECK_URL(u) if ((u).find("api.urchin.gg/v3/players") == std::string::npos) std::printf("unexpected POST to %s\n", (u).c_str())
std::vector<std::string> g_order;              // every request, in order
std::map<std::string, std::string> g_owners;   // account UUID -> the name Hypixel has for it
std::map<std::string, std::string> g_mojang;   // name -> UUID, for names whose UUID isn't "id-<name>"
std::atomic<goose::chat::Place> g_place{goose::chat::Place::Hub};
std::atomic<goose::stats::GameMode> g_gameMode{goose::stats::GameMode::Bedwars};
std::vector<std::string> g_sent;  // chat lines sent by autoplay
std::vector<std::string> g_notified;
std::string g_log;
std::vector<std::string> g_printed;  // lines Gooseify put in chat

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
bool Held(const std::string& who) {
    std::lock_guard lock(g_netMu);
    return g_held.count(who) > 0;
}
void Fail(const std::string& what, int status) {  // 0: works again
    std::lock_guard lock(g_netMu);
    if (status) g_failing[what] = status;
    else g_failing.erase(what);
}
}  // namespace

namespace goose {
void OpenPage(const wchar_t*) {}
}
#ifndef _WIN32  // Windows runs the real one
namespace goose::secret {
std::optional<std::string> Protect(const std::string& plain) { return "test" + std::string(plain.rbegin(), plain.rend()); }
std::optional<std::string> Unprotect(const std::string& s) {
    if (s.rfind("test", 0) != 0) return std::nullopt;
    return std::string(s.rbegin(), s.rend() - 4);
}
}
#endif
namespace goose::chat {
Place CurrentPlace() { return g_place; }
stats::GameMode CurrentMode() { return g_gameMode; }
int CurrentDuel() { return 0; }
int g_bedwarsMode = 0;
int CurrentBedwars() { return Cfg().bedwarsModeStats ? g_bedwarsMode : 0; }
void SetBedwarsMode(int mode) { g_bedwarsMode = mode; }
std::string CurrentGameKey() { return "m1A"; }
bool Arriving() { return false; }
bool GameHere() { return g_place == Place::Game; }
bool TeamMode() { return false; }
}
namespace goose::game {
bool ChatReadable() { return true; }
void PrintChat(const std::string& msg) { g_printed.push_back(msg); }
void SendChat(const std::string& msg) { g_sent.push_back(msg); }
}
namespace goose::notify {
void Push(Kind, const std::string& title, const std::string& body, unsigned) { g_notified.push_back(title + " | " + body); }
}
namespace goose {
bool UnloadRequested() { return g_unload; }
}
namespace goose::log {
void Write(const char* format, ...) {
    char line[1024];
    va_list args;
    va_start(args, format);
    std::vsnprintf(line, sizeof line, format, args);
    va_end(args);
    static std::mutex mu;
    std::lock_guard lock(mu);
    g_log += line;
}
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
    std::string who = url.substr(url.find_last_of("/=-") + 1);
    if (const size_t id = url.find("cubelify?id=id-"); id != std::string::npos) who = url.substr(id + 15, url.find('&') - id - 15);
    const std::string host = url.find("mojang") != std::string::npos    ? "mojang"
                             : url.find("hypixel") != std::string::npos ? "hypixel"
                             : url.find("cubelify") != std::string::npos ? "bordictags"
                             : url.find("bordic") != std::string::npos  ? "bordic"
                                                                        : "urchin";
    if (who.rfind("Slow", 0) == 0) Sleep(300);
    if (host == "bordictags" && who.rfind("Held", 0) == 0) {
        { std::lock_guard lock(g_netMu); g_held.insert(who); }
        Sleep(500);
    }
    std::lock_guard lock(g_netMu);
    const std::string what = host + "/" + who;
    ++g_asked[what];
    g_order.push_back(what);
    Response r;
    r.status = 200;
    if (auto f = g_failing.find(what); f != g_failing.end()) {
        r.status = f->second;
    } else if (host == "mojang") {
        r.body = json{{"id", g_mojang.count(who) ? g_mojang[who] : "id-" + who}}.dump();
    } else if (host == "bordictags") {
        if (!g_badKey.empty() && url.ends_with("&key=" + g_badKey)) r.status = 403;
        r.body = R"({"tags": []})";
    } else if (host == "bordic") {
        r.body = R"({"data": {"ping": {"success": true, "data": [{"day": "2026-12-20", "avg": 40, "min": 30, "max": 50}]}}})";
    } else if (host == "hypixel") {
        if (headers.empty() || paths::Narrow(headers[0].second) != g_goodKey) r.status = 403;
        else r.body = json{{"player", {{"displayname", g_owners.count(who) ? g_owners[who] : who}, {"stats", {{"Bedwars", {{"final_kills_bedwars", 10}}}, {"SkyWars", {{"wins", 4}}}, {"Duels", {{"wins", 8}}}}}}}}.dump();
        if (g_badHypixel) r.body = "<html>";
        if (g_requestsLeft >= 0) r.headers = {{"RateLimit-Limit", "300"}, {"RateLimit-Remaining", std::to_string(g_requestsLeft)}, {"RateLimit-Reset", "2"}};
        if (g_noRequestsLeft) r.headers = {{"RateLimit-Remaining", "0"}, {"RateLimit-Reset", "100"}};
    } else {
        r.body = R"({"tags":[{"tag_type":"sniper"}]})";
    }
    return r;
}
// Urchin's batch lookup, the only one asked by POST here. Counted for each player in it.
Response Post(const std::string& url, const std::string& body, const Headers& headers) {
    (void)headers;
    CHECK_URL(url);
    std::lock_guard lock(g_netMu);
    Response r;
    r.status = 200;
    json players = json::object();
    const auto uuids = json::parse(body)["uuids"];
    ++g_batches;
    for (const std::string uuid : uuids) {
        const std::string who = uuid.substr(uuid.find_last_of('-') + 1), what = "urchin/" + who;
        ++g_asked[what];
        g_order.push_back(what);
        players[uuid] = json::array({{{"tag_type", "sniper"}}});
        if (const auto f = g_failing.find(what); f != g_failing.end() && (f->second != 400 || uuids.size() > 1)) r.status = f->second;
    }
    r.body = g_garbled ? "<html>" : json{{"players", players}}.dump();
    if (r.status == 429) r.headers = {{"Retry-After", "1"}};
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

stats::PlayerStats Of(const std::string& name) { return stats::Snapshot({name})[0]; }

// Asks for the player again and again, as the game loop does, until it holds or time runs out.
bool Until(const std::string& name, const std::function<bool(const stats::PlayerStats&)>& holds, int ms = 3000) {
    const auto end = GetTickCount64() + ms;
    do {
        stats::Request(name);
        if (holds(Of(name))) return true;
        Sleep(20);
    } while (GetTickCount64() < end);
    return false;
}
void SetNet(const std::function<void()>& f) {
    std::lock_guard lock(g_netMu);
    f();
}

bool Ok(const stats::PlayerStats& s) { return s.state == State::Ok; }

// Everything printed since the last call, colour codes removed, once `done` lines are there.
std::vector<std::string> Printed(size_t done, int ms = 4000) {
    const auto end = GetTickCount64() + ms;
    while (g_printed.size() < done && GetTickCount64() < end) {
        lookup::Tick();
        Sleep(20);
    }
    std::vector<std::string> out;
    for (const auto& line : std::exchange(g_printed, {})) out.push_back(chat::StripColors(line));
    return out;
}

// Runs f while a file can't be read: a folder stands in its place.
void Block(const fs::path& file, const std::function<void()>& f) {
    fs::rename(file, file.string() + ".kept");
    fs::create_directories(file);
    f();
    fs::remove(file);
    fs::rename(file.string() + ".kept", file);
}

void CardTests() {
    stats::PlayerStats s;
    s.name = "Ace";
    s.state = State::Ok;
    s.stars = 1184.7;
    s.finals = 51200;
    s.finalDeaths = 3920;
    s.wins = 9640;
    s.losses = 2210;
    s.duels.types[0] = {60, 30, 100, 50, -1, 12};
    s.tags.push_back({"Xadia", "S", "Sniper", "queues", 0xFFAA00, false});
    auto text = [&](stats::Playing now, int seen = 0) {
        std::string out;
        for (const auto& line : game::card::Lines(s, now, seen)) out += chat::StripColors(line) + "|";
        return out;
    };
    CHECK(text({}, 1) == "Ace in Bed Wars|[1184\xE2\x9C\xAA]  FKDR 13.06  WLR 4.36|Finals 51,200  Wins 9,640  BBLR 0.00  WS ?|"
                         "Sniper from Xadia (unverified) - queues|Played together 1 time before|");
    CHECK(text({stats::GameMode::Duels}).find("WLR 2.00  KDR 2.00|Wins 60  Kills 100  WS ?  Best 12|") != std::string::npos);
    const std::string hover = chat::StripColors(game::card::Hover(s, {}));
    CHECK(hover.rfind("Ace in Bed Wars\n[1184", 0) == 0 && hover.find("\nSniper from Xadia (unverified) - queues") != std::string::npos);
    s.modes[2] = {30, 10, 8, 4, 2, 1};
    stats::Playing doubles;
    doubles.bedwars = 2;
    CHECK(text(doubles).find("Ace in Bed Wars Doubles|") == 0 && text(doubles).find("FKDR 3.00  WLR 2.00|Finals 30  Wins 8  BBLR 2.00") != std::string::npos);
    s.tags[0].reason = "two\nlines \xF0\x9F\x98\x80!";
    CHECK(text({}).find("- two lines ?!|") != std::string::npos);
    // An invite has what you wrote about them, but not the services' reasons.
    s.tags.insert(s.tags.begin(), notes::AsTag({"Ace", "", notes::Mark::None, "guild mate"}));
    const std::string invite = chat::StripColors(game::card::InviteLine(s, "invited you"));
    CHECK(invite.find("Your note (guild mate)  Sniper (unverified)") != std::string::npos && invite.find("two") == std::string::npos);
    s.tags.erase(s.tags.begin());
    s.state = State::Error;
    s.error = "Hypixel is down";
    CHECK(text({}).rfind("Ace couldn't be looked up (Hypixel is down)|", 0) == 0);
}

void LookupTests() {
    g_printed.clear();
    lookup::Command("");
    CHECK(Printed(1).size() == 1);
    lookup::Command("Asked");
    lookup::Command("asked");  // already on its way
    const auto card = Printed(3);
    CHECK(card.size() >= 3 && card[0] == "Asked in Bed Wars");
    CHECK(std::count(card.begin(), card.end(), "Asked in Bed Wars") == 1);

    // A failure from before is tried again.
    Fail("hypixel/Broken", 404);
    lookup::Command("Broken");
    const auto broken = Printed(1, 15000);
    CHECK(broken.size() == 1 && broken[0].rfind("Broken couldn't", 0) == 0);
    Fail("hypixel/Broken", 0);
    lookup::Command("Broken");
    CHECK(Printed(3).size() >= 3);

    // Your name in chat: one line about whoever said it.
    lookup::Mention("Asked");
    const auto said = Printed(1);
    CHECK(said.size() == 1 && said[0].rfind("Asked said your name", 0) == 0 && said[0].find("FKDR 10.00") != std::string::npos);

    // Party invites: 10 FKDR, no stars.
    lookup::Invite("Asked", "");
    auto line = Printed(1);
    CHECK(line.size() == 1 && line[0].rfind("Asked invited you  [0", 0) == 0 && line[0].find("FKDR 10.00") != std::string::npos);
    CHECK(g_notified.size() == 1 && g_notified[0].rfind("Asked invited you | [0", 0) == 0);
    Cfg().inviteMinFkdr = 10;
    lookup::Invite("Asked", "");
    CHECK(Printed(1).size() == 1 && g_notified.size() == 2);
    Cfg().inviteMinStars = 100;  // both count
    lookup::Invite("Asked", "Host");
    line = Printed(2);
    CHECK(line.size() == 2 && g_notified.size() == 2);
    CHECK(std::count_if(line.begin(), line.end(), [](auto& l) { return l.find("under your minimum") != std::string::npos; }) == 1);
    CHECK(std::count_if(line.begin(), line.end(), [](auto& l) { return l.rfind("Host leads that party", 0) == 0; }) == 1);
    Cfg().inviteStats = false;
    lookup::Invite("Asked", "");
    CHECK(Printed(1, 300).empty());
    Cfg().inviteStats = true;
    Cfg().inviteMinFkdr = Cfg().inviteMinStars = 0;
}

void NoteTests() {
    using notes::Mark;
    CHECK(!notes::Find("Foe"));
    notes::Set({"Foe", "", Mark::Avoid, "teams with others"});
    notes::Set({"Pal", "id-Pal", Mark::Good});
    notes::Set({"Nobody", "", Mark::None, ""});  // says nothing: not a note
    CHECK(notes::Count() == 2);
    CHECK(notes::Find("foe") && notes::Find("foe")->mark == Mark::Avoid);

    // By account once it's known: it follows a new name, and whoever takes the old one starts clean.
    CHECK(notes::Find("Foe", "id-1"));
    CHECK(notes::Find("Renamed", "id-1") && notes::Find("Renamed", "id-1")->text == "teams with others");
    CHECK(!notes::Find("Foe", "id-2"));
    CHECK(!notes::Find("Foe"));
    CHECK(!notes::Find("Pal", "id-other"));

    notes::Set({"Renamed", "", Mark::None, "sorted it out"});  // replaces it, and keeps the account
    CHECK(notes::Count() == 2);
    CHECK(notes::Find("Renamed")->uuid == "id-1");
    CHECK(notes::All("SORTED").size() == 1);
    notes::Set({"Odd", "", Mark::None, "bad \xFF byte"});  // unreadable text mustn't lose the rest
    notes::Load();
    CHECK(notes::Count() == 3);
    CHECK(notes::Find("Pal")->mark == Mark::Good);
    notes::Remove({"Odd"});
    CHECK(notes::Count() == 2);

    // As a tag, ahead of the others; "avoid" is the only one that's a warning.
    stats::PlayerStats s;
    s.name = "Pal";
    s.tags.push_back({"Urchin", "S"});
    CHECK(!notes::OwnTag(s));
    notes::AddTag(s);
    CHECK(s.tags.size() == 2 && notes::OwnTag(s) && notes::OwnTag(s)->info);
    CHECK(!notes::AsTag({"x", "", Mark::Avoid}).info);
    CHECK(notes::OwnTag(Of("Pal")) != nullptr);  // even before they're looked up

    // A nick's note never moves to the account that really has the name, and the other way round.
    notes::Set({"Ghost", "", Mark::Avoid, "camps"});
    CHECK(notes::Find("Ghost", "", true));  // they turn out to be a nick
    CHECK(!notes::Find("Ghost", "id-ghost"));
    CHECK(notes::Find("Ghost", "", true)->nick);
    CHECK(!notes::Find("Pal", "", true));
    notes::Remove({"Ghost", "", Mark::None, "", 0, true});
    CHECK(notes::Count() == 2);

    // Two notes under one name: the one without an account is the one that gets it.
    notes::Set({"Twin", "id-t1", Mark::Good});
    {
        json both = json::parse(std::ifstream(Folder() / "notes.json"));
        both.push_back({{"name", "Twin"}, {"uuid", ""}, {"mark", "avoid"}, {"text", ""}, {"at", 1}});
        std::ofstream(Folder() / "notes.json") << both;
    }
    notes::Load();
    CHECK(notes::Find("Twin", "id-t2") && notes::Find("Twin", "id-t2")->mark == Mark::Avoid);
    CHECK(notes::Find("Twin", "id-t1") && notes::Find("Twin", "id-t1")->mark == Mark::Good);
    notes::Remove({"Twin", "id-t1"});
    notes::Remove({"Twin", "id-t2"});
    CHECK(notes::Count() == 2);

    // Another game added one since: both are kept.
    const auto file = Folder() / "notes.json";
    json disk = json::parse(std::ifstream(file));
    disk.push_back({{"name", "Theirs"}, {"uuid", ""}, {"mark", "good"}, {"text", ""}, {"at", 1}});
    std::ofstream(file) << disk;
    notes::Set({"Mine", "", Mark::Good});
    CHECK(notes::Count() == 4 && json::parse(std::ifstream(file)).size() == 4);

    // The file can't be read for a while: nothing in it is lost, and neither is what's written meanwhile.
    Block(file, [] {
        notes::Load();
        notes::Set({"Meanwhile", "", Mark::Avoid});
        CHECK(notes::Find("Meanwhile"));
    });
    CHECK(json::parse(std::ifstream(file)).size() == 4);
    notes::Flush();
    CHECK(json::parse(std::ifstream(file)).size() == 5);
    for (const char* n : {"Theirs", "Mine", "Meanwhile"}) notes::Remove({n});

    std::ofstream(Folder() / "notes.json") << "[{\"name\": ";  // cut short: kept, not overwritten
    notes::Load();
    int kept = 0;
    for (const auto& f : fs::directory_iterator(Folder())) kept += f.path().filename().string().rfind("notes.damaged-", 0) == 0;
    CHECK(kept == 1);
    CHECK(notes::Count() == 2);
}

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
        // As it was, except that keys can't be read in it.
        const std::string copy(std::istreambuf_iterator<char>(in), {});
        CHECK(copy.find("\"menuKey\":\"oops\"") != std::string::npos && copy.find("dpapi:") != std::string::npos);
        CHECK(copy.find("\"abc\"") == std::string::npos && copy.find("\"def\"") == std::string::npos);
    }
    CHECK(copies == 1);
    SaveConfig();
    std::ofstream(Folder() / "config.damaged-1.json") << R"({"xadiaKey": "old", )";  // from before keys were hidden in copies
    LoadConfig();
    {
        std::ifstream in(Folder() / "config.damaged-1.json");
        const std::string copy(std::istreambuf_iterator<char>(in), {});
        CHECK(copy.find("old") == std::string::npos && copy.find("\"xadiaKey\": \"dpapi:") != std::string::npos);
    }
    CHECK(Cfg().urchinKey == "def");

    // Keys aren't readable in the file, and one from elsewhere is asked for again.
    auto saved = [&] {
        std::ifstream in(file);
        return json::parse(in);
    };
    CHECK(saved()["urchinKey"].get<std::string>().rfind("dpapi:", 0) == 0);
    CHECK(saved().dump().find("\"def\"") == std::string::npos);
    CHECK(saved()["xadiaKey"] == "");
    auto j = saved();
    j["urchinKey"] = "dpapi:bm90IG91cnM=";
    std::ofstream(file) << j;
    LoadConfig();
    CHECK(Cfg().urchinKey.empty());
    CHECK(Cfg().hypixelApiKey == "abc");

    // From version 1: plain keys are encrypted at once, and requeue on elimination only stays on for
    // someone who uses requeue. Bordic stays as it was.
    for (bool uses : {false, true}) {
        Cfg() = {};
        std::ofstream(file) << json{{"version", 1}, {"hypixelApiKey", "plain"}, {"autoRequeue", uses}, {"requeueOnElimination", true}, {"bordicWinstreak", true}};
        LoadConfig();
        CHECK(Cfg().requeueOnElimination == uses);
        CHECK(Cfg().bordicWinstreak);
        CHECK(Cfg().hypixelApiKey == "plain");
        CHECK(saved()["hypixelApiKey"].get<std::string>().rfind("dpapi:", 0) == 0);
    }
    CHECK(!Config{}.bordicWinstreak);

    // Another game changed a setting: saving this game's keeps it. What both changed is this one's.
    Cfg() = {};
    std::ofstream(file) << json{{"version", 2}, {"theme", "One"}, {"compactRows", false}, {"menuKey", 0}, {"later", 5}};
    LoadConfig();
    CHECK(Cfg().menuKey == Config{}.menuKey);  // 0: there'd be no way in
    std::ofstream(file) << json{{"version", 2}, {"theme", "Two"}, {"compactRows", false}, {"later", 5}};
    Cfg().compactRows = true;
    CHECK(SaveConfig());
    CHECK(saved()["theme"] == "Two" && saved()["compactRows"] == true && saved()["later"] == 5);
    Cfg().theme = "Three";
    CHECK(SaveConfig());
    CHECK(saved()["theme"] == "Three");

    // No file yet, and another game saves the first one, with a key: this one's save keeps it.
    fs::remove(file);
    Cfg() = {};
    LoadConfig();
    std::ofstream(file) << json{{"version", 2}, {"hypixelApiKey", "theirs"}, {"theme", "Two"}};
    Cfg().compactRows = true;
    CHECK(SaveConfig());
    CHECK(saved()["hypixelApiKey"] == "theirs" && saved()["theme"] == "Two" && saved()["compactRows"] == true);

    // However a key was mistyped, it can't be read in the damaged copy or the log.
    for (const char* bad : {R"({"urchinKey": SECRET-1, "menuKey": 5})", R"({"urchinKey": 'SECRET-1'})", "{\"urchinKey\": \"SECRET-1,\n\"menuKey\": 5}",
                            R"({"urchinKey" "SECRET-1"})", R"({urchinKey: "SECRET-1"})", R"({"urchinKey": "SECRET-1\"SECRET-1"})"}) {
        std::error_code ec;
        for (const auto& f : fs::directory_iterator(Folder()))
            if (f.path().filename().string().rfind("config.damaged-", 0) == 0) fs::remove(f.path(), ec);
        std::ofstream(file) << (std::string(bad) + " oops");
        g_log.clear();
        Cfg() = {};
        LoadConfig();
        CHECK(g_log.find("SECRET") == std::string::npos && g_log.find("near line") != std::string::npos);
        for (const auto& f : fs::directory_iterator(Folder())) {
            if (f.path().filename().string().rfind("config.damaged-", 0) != 0) continue;
            std::ifstream in(f.path());
            const std::string copy(std::istreambuf_iterator<char>(in), {});
            CHECK(copy.find("SECRET") == std::string::npos && copy.find("dpapi:") != std::string::npos);
        }
    }
    Cfg() = {};
    std::ofstream(file) << json{{"version", 2}, {"theme", "Three"}, {"compactRows", true}};
    LoadConfig();

    // It can't be read at the start: it isn't overwritten, and once it can be, only changes are added.
    Block(file, [&] {
        Cfg() = {};
        LoadConfig();
        Cfg().hudScale = 1.5f;
        CHECK(!SaveConfig());
        CHECK(SaveFailed());
    });
    CHECK(SaveConfig());
    CHECK(!SaveFailed());
    // A mistake made in it by hand while the game runs: a copy is kept before it's written over.
    auto keptCopies = [] {
        int n = 0;
        for (const auto& f : fs::directory_iterator(Folder())) n += f.path().filename().string().rfind("config.damaged-", 0) == 0;
        return n;
    };
    {
        const std::string good = [&] { std::ifstream in(file); return std::string(std::istreambuf_iterator<char>(in), {}); }();
        std::error_code ec;
        for (const auto& f : fs::directory_iterator(Folder()))
            if (f.path().filename().string().rfind("config.damaged-", 0) == 0) fs::remove(f.path(), ec);
        std::ofstream(file) << "{\"theme\": \"Mine\", \"urchinKey\": \"dpapi:" << std::string(2000, 'A') << "\", ";  // a long key, too
        CHECK(SaveConfig() && keptCopies() == 1);
        std::ofstream(file) << good;
    }
    CHECK(saved()["theme"] == "Three" && saved()["compactRows"] == true && saved()["hudScale"] == 1.5);

    // Each mode's columns and colour steps are kept; a config from before M8 gets the defaults.
    std::ofstream(Folder() / "config.json") << R"({"overlayColumns": ["fkdr"], "duelsColumns": ["wlr", "best"], "wlrSteps": [4, 1, 2, 3]})";
    Cfg() = {};
    LoadConfig();
    CHECK(Cfg().skywarsColumns == Config{}.skywarsColumns);
    CHECK(Cfg().overlayColumns == std::vector<std::string>{"fkdr"});
    SaveConfig();
    Cfg() = {};
    LoadConfig();
    CHECK((Cfg().duelsColumns == std::vector<std::string>{"wlr", "best"}));
    CHECK(Cfg().wlrSteps[0] == 1 && Cfg().wlrSteps[3] == 4);
}

// Runs autoplay's per-frame tick for a while; true once `line` has been sent.
bool Sent(const std::string& line, int ms) {
    const auto end = GetTickCount64() + ms;
    do {
        autoplay::Tick();
        for (const auto& s : g_sent)
            if (s == line) return true;
        Sleep(10);
    } while (GetTickCount64() < end);
    return false;
}

void AutoplayTests() {
    Cfg() = {};
    Cfg().autoRequeue = true;
    Cfg().requeueDelay = 0.2f;
    g_place = chat::Place::Game;
    CHECK(Sent("/locraw", 3000));
    CHECK(autoplay::OnLocraw(R"({"server":"mini1A","gametype":"BEDWARS","mode":"BEDWARS_EIGHT_ONE"})"));
    CHECK(!autoplay::OnLocraw(R"({"server":"mini1A","gametype":"BEDWARS","mode":"BEDWARS_EIGHT_ONE"})"));  // you asked
    CHECK(autoplay::Mode() == "bedwars_eight_one");
    const std::string play = "/play bedwars_eight_one";

    // Eliminated: your party may still be playing, so it waits for the game to end.
    autoplay::GameStarted();
    autoplay::Eliminated();
    CHECK(!Sent(play, 400));
    autoplay::GameEnded();
    CHECK(Sent(play, 1000));
    g_sent.clear();
    autoplay::GameEnded();  // once per game
    CHECK(!Sent(play, 400));

    autoplay::GameStarted();
    autoplay::GameEnded();
    autoplay::SetMenuOpen(true);
    CHECK(!Sent(play, 400));
    // The menu was open already as the game ended.
    autoplay::GameStarted();
    autoplay::GameEnded();
    autoplay::SetMenuOpen(false);
    CHECK(!Sent(play, 400));

    Cfg().requeueOnElimination = true;
    autoplay::GameStarted();
    autoplay::Eliminated();
    CHECK(Sent(play, 1000));
    g_sent.clear();
    autoplay::GameStarted();
    autoplay::Eliminated();
    autoplay::LeftServer();  // left by yourself first
    CHECK(!Sent(play, 400));

    // The end of a SkyWars game mustn't send you to the last Bed Wars mode.
    g_gameMode = stats::GameMode::SkyWars;
    autoplay::GameEnded();
    autoplay::Eliminated();
    CHECK(!Sent(play, 400));
    g_gameMode = stats::GameMode::Bedwars;
}

// An account's UUID, made of one character. owner: the name Hypixel has for it.
std::string Account(char c, const std::string& owner) {
    std::string uuid(32, c);
    uuid[12] = '4';
    std::lock_guard lock(g_netMu);
    g_owners[uuid] = owner;
    return uuid;
}
const std::string kMadeUp = "aaaaaaaaaaaa1aaaaaaaaaaaaaaaaaaa";  // version 1

void LobbyTests() {
    auto nicked = [](const stats::PlayerStats& s) { return s.state == State::Nicked; };
    const std::string real = Account('b', "Real");

    // The tab list's UUID saves asking Mojang; a made-up one is a nick without asking anyone.
    stats::SetLobby({{"Real", real}, {"FakeName", kMadeUp}});
    CHECK(Until("Real", Ok));
    CHECK(Asked("mojang/Real") == 0);
    CHECK(Asked("hypixel/" + real) == 1);
    CHECK(Until("FakeName", nicked));
    CHECK(Asked("mojang/FakeName") == 0);

    // An account's UUID under a name that isn't theirs is a nick, and whose it is isn't kept.
    // Someone who has just changed their name isn't one.
    const std::string renamed = Account('d', "OldName");
    {
        std::lock_guard lock(g_netMu);
        g_mojang["NewName"] = renamed;
    }
    stats::SetLobby({{"Borrowed", Account('c', "Hidden")}, {"NewName", renamed}});
    CHECK(Until("Borrowed", nicked));
    CHECK(Of("Borrowed").uuid.empty());
    CHECK(Until("NewName", Ok));

    // Known by name from chat, then in a game as a nick with that name: not that account's stats.
    CHECK(Until("Twin", Ok));
    stats::SetLobby({{"Real", real}, {"Twin", kMadeUp}});
    CHECK(Until("Twin", nicked));

    // A list where most UUIDs are made up isn't believed.
    stats::SetLobby({{"Odd1", kMadeUp}, {"Odd2", kMadeUp}, {"Real", real}});
    CHECK(Until("Odd1", Ok));
    CHECK(Until("Odd2", Ok));

    // Your lobby goes ahead of chat, and is dropped from the queue when you leave.
    stats::Request("Slow1");
    Sleep(50);
    stats::Request("Chatter");
    stats::Request("Both");
    stats::SetLobby({{"Mate", ""}, {"Both", ""}});
    CHECK(Until("Chatter", Ok));
    {
        std::lock_guard lock(g_netMu);
        auto at = [](const char* what) { return std::find(g_order.begin(), g_order.end(), what); };
        CHECK(at("mojang/Mate") < at("mojang/Chatter"));
        CHECK(at("mojang/Both") < at("mojang/Chatter"));
    }
    stats::Request("Slow2");
    Sleep(50);
    // Everyone who can look players up is busy.
    stats::SetLobby({{"SlowF", ""}, {"SlowA", ""}, {"SlowB", ""}, {"SlowC", ""}, {"SlowD", ""}, {"SlowE", ""}, {"Gone", ""}});
    Sleep(100);
    stats::LeaveLobby();
    CHECK(Until("Slow2", Ok));
    Sleep(300);
    CHECK(Asked("mojang/Gone") == 0);
    CHECK(Until("Gone", Ok));  // and can be asked for again

    // A whole lobby is looked up at once: one after another, these would take 3.6 s.
    std::vector<stats::LobbyPlayer> slow;
    for (int i = 0; i < 6; ++i) slow.push_back({"SlowL" + std::to_string(i), ""});
    const auto from = GetTickCount64();
    stats::SetLobby(slow);
    for (const auto& p : slow) CHECK(Until(p.name, Ok));
    CHECK(GetTickCount64() - from < 1500);
}

// A service's status changes a moment after the player it answered about does.
bool Soon(const std::function<bool()>& holds) {
    for (int i = 0; i < 50 && !holds(); ++i) Sleep(20);
    return holds();
}
bool Tagged(const stats::PlayerStats& s) { return s.tags.size() == 1 && !s.tagsPending && !s.tagsFailed; }

void TagQueueTests() {
    // Many people from chat are waiting for their tags when your lobby comes: the lobby is asked about first,
    // several at once.
    Fail("urchin/Limited", 429);
    CHECK(Until("Limited", [](auto& s) { return s.tagsFailed != 0; }));  // told to wait a second
    for (const char* n : {"C1", "C2", "C3"}) CHECK(Until(n, Ok));
    std::vector<stats::LobbyPlayer> lobby;
    for (const char* n : {"L1", "L2", "L3", "L4"}) lobby.push_back({n, ""});
    int before;
    SetNet([&] { before = g_batches; });
    Fail("urchin/Limited", 0);
    stats::SetLobby(lobby);
    for (const auto& p : lobby) CHECK(Until(p.name, Tagged));
    CHECK(Until("Limited", Tagged));
    SetNet([&] {
        auto at = [](const char* what) { return std::find(g_order.begin(), g_order.end(), what); };
        CHECK(at("urchin/L1") != g_order.end());
        CHECK(g_batches - before <= 5);
    });

    // A service asked for one player at a time: the lobby goes ahead of everyone already waiting.
    Cfg().bordicKey = "bkey";
    stats::providers::ApplyConfig();
    const char* const chat[] = {"W1", "W2", "W3", "W4", "W5", "W6", "W7", "W8"};
    for (const char* n : chat) stats::Request(n);
    for (const char* n : chat) CHECK(Until(n, Ok));
    stats::SetLobby({{"V1", ""}, {"V2", ""}});
    for (const char* n : {"V1", "V2"}) CHECK(Until(n, [](auto& s) { return Ok(s) && !s.tagsPending; }));
    CHECK(Asked("bordictags/V2") == 1 && Asked("bordictags/W8") == 0);
    stats::LeaveLobby();
    CHECK(Until("W8", [](auto& s) { return !s.tagsPending; }, 6000));

    // Its key is refused: everyone says so, not only the first, and they're asked about again once keys are saved.
    SetNet([] { g_badKey = "bkey"; });
    auto unchecked = [](const stats::PlayerStats& s) { return s.tagsFailed && !s.tagsPending; };
    CHECK(Until("N1", unchecked) && Until("N2", unchecked));
    CHECK(Asked("bordictags/N1") == 1 && Asked("bordictags/N2") == 0);
    CHECK(!stats::providers::Statuses()[3].active && stats::providers::Statuses()[3].health.level == stats::Health::Refused);
    SetNet([] { g_badKey.clear(); });
    stats::providers::ApplyConfig();
    CHECK(Until("N1", Tagged) && Until("N2", Tagged));

    // An old key refused after a new one was saved says nothing about the new one.
    SetNet([] { g_badKey = "bkey"; });
    stats::Request("Held");
    for (int i = 0; i < 100 && !Held("Held"); ++i) Sleep(20);
    Cfg().bordicKey = "new";
    stats::providers::ApplyConfig();
    CHECK(Until("Held", Tagged));
    CHECK(stats::providers::Statuses()[3].active);
    // Nor does an old key that worked.
    stats::Request("Held2");
    for (int i = 0; i < 100 && !Held("Held2"); ++i) Sleep(20);
    Cfg().bordicKey = "newer";
    stats::providers::ApplyConfig();
    Sleep(800);
    CHECK(Asked("bordictags/Held2") == 1 && stats::providers::Statuses()[3].health.level == stats::Health::Checking);
    CHECK(Until("Held2", Tagged));
    CHECK(Soon([] { return stats::providers::Statuses()[3].health.level == stats::Health::Working; }));
    Cfg().bordicKey.clear();
    stats::providers::ApplyConfig();
    SetNet([] { g_badKey.clear(); });

    // One player the service won't take in a batch doesn't cost the others their tags.
    Fail("urchin/Refused", 400);
    stats::Request("Refused");
    stats::Request("Beside");
    CHECK(Until("Beside", Tagged, 6000));
    CHECK(Until("Refused", Tagged, 6000));

    // A reply that makes no sense isn't "no tags".
    SetNet([] { g_garbled = true; });
    CHECK(Until("Garbled", [](auto& s) { return s.tagsFailed && !s.tagsPending; }));
    SetNet([] { g_garbled = false; });

    // A refused key: nothing is asked until keys are saved, the same one included.
    Fail("urchin/Locked", 403);
    CHECK(Until("Locked", [](auto& s) { return s.tagsFailed && !s.tagsPending; }));
    Fail("urchin/Locked", 0);
    CHECK(Soon([] { return !stats::providers::Statuses()[0].active; }));
    CHECK(!Until("Locked", Tagged, 500));
    const int asked = Asked("urchin/L1");
    stats::providers::ApplyConfig();
    CHECK(Until("Locked", Tagged));
    CHECK(Until("Garbled", Tagged));
    CHECK(Asked("urchin/L1") == asked);  // no longer around: not asked for nothing
    stats::providers::ApplyConfig();     // nothing changed: nobody is asked again
    const int locked = Asked("urchin/Locked");
    Until("Locked", [](auto&) { return false; }, 500);
    CHECK(Asked("urchin/Locked") == locked);

    // With few requests left, only the lobby is looked up, until there are more.
    SetNet([] { g_requestsLeft = 50; });
    CHECK(Until("Spender", Ok));
    stats::Request("Hubber");
    stats::Request("Mine", stats::Priority::Lobby);
    Sleep(900);
    CHECK(Ok(Of("Mine")) && Asked("hypixel/Hubber") == 0);
    SetNet([] { g_requestsLeft = 290; });
    CHECK(Until("Hubber", Ok, 5000));
    Sleep(2100);

    // Replies that don't count the requests still on their way don't make room for more of them.
    SetNet([] { g_requestsLeft = 3; });
    CHECK(Until("Budget", Ok));
    const std::vector<std::string> crowd = {"SlowP", "SlowQ", "SlowR", "SlowS", "SlowT", "SlowU", "SlowV", "SlowW"};
    for (const auto& n : crowd) stats::Request(n, stats::Priority::Lobby);
    Sleep(1500);
    int sent = 0;
    for (const auto& n : crowd) sent += Asked("hypixel/" + n);
    CHECK(sent >= 1 && sent <= 3);
    SetNet([] { g_requestsLeft = -1; });
    for (const auto& n : crowd) CHECK(Until(n, Ok, 8000));
}

void BackupTests() {
    using notes::Mark;
    const std::string start = notes::Export();
    notes::Set({"Kept", "id-kept", Mark::Good, "first"});
    encounters::Start();
    encounters::Record({{"Mate", "id-mate"}}, "mini70", "Me", stats::GameMode::Bedwars);
    encounters::Record({{"Mate", "id-mate"}}, "mini71", "Me", stats::GameMode::Bedwars);
    const std::string file = backup::Export();
    CHECK(!file.empty() && backup::List() == std::vector<std::string>{file});

    CHECK(backup::Import(file) == "Nothing new in it");  // the same games aren't counted twice
    CHECK(encounters::TimesBefore("Mate", "id-mate", "") == 2);
    // On another PC, with a newer note on one of them and fewer games.
    auto j = json::parse(std::ifstream(Folder() / "backups" / file));
    for (auto& n : j["notes"])
        if (n["name"] == "Kept") n["at"] = 5, n["text"] = "older";
    j["notes"].push_back({{"name", "Added"}, {"uuid", "id-added"}, {"mark", "avoid"}, {"text", "from there"}, {"at", 7}});
    for (auto& e : j["encounters"])
        if (e["name"] == "Mate") e["games"] = 9, e["first"] = 3;
    std::ofstream(Folder() / "backups" / "other.json") << j;
    CHECK(backup::Import("other.json") == "Added or updated 1 note and 1 player");
    CHECK(notes::Find("Kept")->text == "first" && notes::Find("Added")->mark == Mark::Avoid);
    CHECK(encounters::TimesBefore("Mate", "id-mate", "") == 9);
    encounters::Stop();
    const auto disk = json::parse(std::ifstream(Folder() / "encounters.json"));
    CHECK(std::any_of(disk.begin(), disk.end(), [](const json& e) { return e["name"] == "Mate" && e["games"] == 9 && e["first"] == 3; }));

    // Another game has saved since: its newer note stays, and its games aren't added to the backup's.
    encounters::Start();
    auto saved = disk;
    for (auto& e : saved)
        if (e["name"] == "Mate") e["games"] = 12;
    std::ofstream(Folder() / "encounters.json") << saved;
    auto written = json::parse(notes::Export());
    for (auto& n : written)
        if (n["name"] == "Added") n["at"] = 300, n["text"] = "newest";
    std::ofstream(Folder() / "notes.json") << written;
    for (auto& n : j["notes"])
        if (n["name"] == "Added") n["at"] = 200;
    for (auto& e : j["encounters"])
        if (e["name"] == "Mate") e["games"] = 15;
    std::ofstream(Folder() / "backups" / "other.json") << j;
    CHECK(backup::Import("other.json").rfind("Added or updated", 0) == 0);
    CHECK(notes::Find("Added")->text == "newest");
    encounters::Record({{"Mate", "id-mate"}}, "mini72", "Me", stats::GameMode::Bedwars);  // a game after it does count
    encounters::Stop();
    CHECK(encounters::TimesBefore("Mate", "id-mate", "") == 16);
    encounters::Start();  // and it's saved only once
    encounters::Record({{"Mate", "id-mate"}}, "mini73", "Me", stats::GameMode::Bedwars);
    encounters::Stop();
    CHECK(encounters::TimesBefore("Mate", "id-mate", "") == 17);

    std::ofstream(Folder() / "backups" / "bad.json") << "{}";
    CHECK(backup::Import("bad.json") == "bad.json isn't a Gooseify backup");
    CHECK(backup::Import("gone.json") == "Couldn't read gone.json");
    encounters::Clear();
    for (const auto& n : notes::All()) notes::Remove(n);
    notes::Import(start);
}

void EncounterTests() {
    constexpr auto Bed = stats::GameMode::Bedwars;
    std::ofstream(Folder() / "encounters.json") << R"([{"name": "Old", "games": 3, "first": 1, "last": 2, "server": "mini0"}])";  // before M8
    encounters::Start();
    const std::vector<stats::LobbyPlayer> two = {{"Me", ""}, {"Them", ""}};
    encounters::Record(two, "mini1", "Me", Bed);
    encounters::Record(two, "m1", "Me", Bed);  // the same game, by the sidebar's name for it
    encounters::Record(two, "mini2", "Me", Bed);
    encounters::Record(two, "mini2", "Me", stats::GameMode::Duels);  // the mode came late
    CHECK(encounters::Count() == 2);
    CHECK(encounters::Recent("old", 9).at(0).mode == Bed);
    CHECK(encounters::TimesBefore("them", "", "mini2") == 1);

    // An account keeps its history under a new name; whoever has the old name starts without one.
    encounters::Record({{"Them", "id-1"}}, "mini3", "Me", Bed);
    encounters::Record({{"Renamed", "id-1"}}, "mini4", "Me", Bed);
    CHECK(encounters::Count() == 2);
    CHECK(encounters::TimesBefore("Renamed", "id-1", "m4") == 3);
    CHECK(encounters::TimesBefore("Them", "id-2", "m4") == 0);

    auto disk = [] { return json::parse(std::ifstream(Folder() / "encounters.json"), nullptr, false); };
    auto games = [&](const std::string& name) {
        for (const auto& e : disk())
            if (e["name"] == name) return e["games"].get<int>();
        return 0;
    };
    encounters::Stop();  // saves
    CHECK(disk().is_array() && disk().size() == 2);
    CHECK(games("Old") == 3 && games("Renamed") == 4);

    // Another game met them too, and someone else: both games' are added up.
    encounters::Start();
    auto j = disk();
    for (auto& e : j)
        if (e["name"] == "Renamed") e["games"] = 6;
    j.push_back({{"name", "Other"}, {"uuid", "id-3"}, {"games", 1}, {"first", 5}, {"last", (long long)std::time(nullptr)}, {"server", "m9"}, {"mode", "bedwars"}});
    std::ofstream(Folder() / "encounters.json") << j;
    encounters::Record({{"Renamed", "id-1"}}, "mini5", "Me", Bed);
    encounters::Stop();
    CHECK(games("Renamed") == 7 && games("Other") == 1);
    CHECK(encounters::Count() == 3);  // and this game has them now
    CHECK(encounters::TimesBefore("Renamed", "id-1", "m5") == 6);
    encounters::Start();
    encounters::Record({{"Renamed", "id-1"}}, "mini6", "Me", Bed);
    encounters::Stop();
    CHECK(games("Renamed") == 8);

    // Someone known under another name, met by the new one before their account was known: one history,
    // whichever of the two is first in the file.
    for (bool accountFirst : {true, false}) {
        const long long now = (long long)std::time(nullptr);
        const json account = {{"name", "New"}, {"uuid", "id-5"}, {"games", 11}, {"first", 5}, {"last", now - 90}, {"server", "m1"}};
        const json byName = {{"name", "New"}, {"uuid", ""}, {"games", 1}, {"first", 9}, {"last", now}, {"server", "m2"}};
        std::ofstream(Folder() / "encounters.json") << (accountFirst ? json{account, byName} : json{byName, account});
        encounters::Start();
        CHECK(encounters::TimesBefore("New", "id-5", "") == 12);
        encounters::Stop();
    }
    std::ofstream(Folder() / "encounters.json") << json::array({{{"name", "Old"}, {"uuid", "id-6"}, {"games", 5}, {"first", 5}, {"last", 6}, {"server", "m1"}},
                                                                {{"name", "Renamed"}, {"uuid", "id-1"}, {"games", 8}, {"first", 5}, {"last", (long long)std::time(nullptr)}, {"server", "m6"}}});
    encounters::Start();
    encounters::Record({{"Newer", ""}}, "mini20", "Me", Bed);
    encounters::Record({{"Newer", "id-6"}}, "mini21", "Me", Bed);
    CHECK(encounters::TimesBefore("Newer", "id-6", "") == 7);
    encounters::Stop();
    CHECK(games("Newer") == 7);

    // It can't be read at the start: what's in it stays. Unreadable for good: it's kept aside.
    Block(Folder() / "encounters.json", [&] {
        encounters::Start();
        encounters::Record({{"Late", "id-4"}}, "mini7", "Me", Bed);
    });
    encounters::Stop();
    CHECK(games("Renamed") == 8 && games("Late") == 1);
    std::ofstream(Folder() / "encounters.json") << "[{";
    encounters::Start();
    int kept = 0;
    for (const auto& f : fs::directory_iterator(Folder())) kept += f.path().filename().string().rfind("encounters.damaged-", 0) == 0;
    CHECK(kept == 1);
    encounters::Record({{"\xC3", ""}}, "mini8", "Me", Bed);  // half a character mustn't make the save throw
    encounters::Clear();
    encounters::Stop();
    CHECK(disk().empty());
}

void StatsTests() {
    const long long now = (long long)std::time(nullptr);
    std::ofstream(Folder() / "stats_cache.json")
        << json{{"version", 1},
                {"players", {{{"name", "Cached"}, {"uuid", "id-Cached"}, {"finals", 1}, {"fetchedAt", now}, {"skywars", {{"stars", 7.5}}}, {"duels", {{"sumo", {5, 1, 5, 1, 2, 3}}}}, {"bedwarsModes", {{"eight_two", {{"finals", 6}, {"finalDeaths", 2}}}}}},
                             {{"name", "Outdated"}, {"uuid", "id-Outdated"}, {"finals", 1}, {"fetchedAt", now}},
                             {{"name", "Ageing"}, {"uuid", "id-Ageing"}, {"finals", 1}, {"fetchedAt", now - 2 * 3600 + 2}, {"skywars", json::object()}, {"duels", json::object()}, {"bedwarsModes", json::object()}},
                             {{"name", "Hour"}, {"uuid", "id-Hour"}, {"finals", 1}, {"fetchedAt", now - 3600}, {"skywars", json::object()}, {"duels", json::object()}, {"bedwarsModes", json::object()}},
                             {{"name", "OldNick"}, {"nicked", true}, {"fetchedAt", now - 3600}, {"skywars", json::object()}, {"duels", json::object()}, {"bedwarsModes", json::object()}}}}};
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
    CHECK(Of("Cached").sky.stars == 7.5);
    CHECK(Of("Cached").modes[2].Fkdr() == 3);
    CHECK(Of("Cached").duels.Of(stats::DuelTypeFrom("sumo")).bestWinstreak == 3);
    // Saved before SkyWars and Duels were: looked up again, and one reply fills every mode.
    CHECK(Until("Outdated", Ok));
    CHECK(Asked("hypixel/Outdated") == 1);
    CHECK(Of("Outdated").finals == 10 && Of("Outdated").sky.all.wins == 4 && Of("Outdated").duels.Of(0).wins == 8);

    // A tag service that fails says so, instead of looking like "no tags".
    Fail("urchin/Unlucky", 502);
    CHECK(Until("Unlucky", [](auto& s) { return s.tagsFailed && !s.tagsPending; }));
    CHECK(Of("Unlucky").tags.empty());
    CHECK(stats::providers::Names(Of("Unlucky").tagsFailed) == "Urchin");

    // Stats are good for 2 hours; a nick for half an hour, since somebody else may have it by now.
    CHECK(Until("Hour", [](auto& s) { return s.tags.size() == 1 && !s.tagsPending; }));
    CHECK(Asked("hypixel/Hour") == 0 && Of("Hour").finals == 1);
    CHECK(Until("OldNick", Ok));
    CHECK(Asked("hypixel/OldNick") == 1);
#ifndef _WIN32
    // The tag services are asked again after 30 minutes, though the stats are still good.
    g_later += 29 * 60'000;
    stats::Request("Hour");
    Sleep(300);
    CHECK(Asked("urchin/Hour") == 1);
    g_later += 2 * 60'000;
    stats::Request("Hour");
    for (int i = 0; i < 100 && Asked("urchin/Hour") < 2; ++i) Sleep(20);
    CHECK(Until("Hour", [](auto& s) { return s.tags.size() == 1 && !s.tagsPending; }));
    CHECK(Asked("urchin/Hour") == 2 && Asked("hypixel/Hour") == 0);
#endif

    // Stats that turn 2 hours old are refreshed. If that fails, the old ones stay.
    CHECK(Until("Ageing", [](auto& s) { return s.finals == 10; }, 6000));

    // The status indicators: what the last answer said, not how many failed before it.
    using stats::Health;
    auto urchin = [] { return stats::providers::Statuses()[0].health; };
    CHECK(stats::HypixelHealth().level == Health::Working && stats::HypixelHealth().answeredAgo < 30);
    SetNet([] { g_badHypixel = true; });
    CHECK(Until("Mangled", [](auto& s) { return s.state == State::Error; }));
    CHECK(stats::HypixelHealth().level == Health::Trouble && stats::HypixelHealth().error == "Bad Hypixel reply");
    SetNet([] { g_badHypixel = false; });
    CHECK(Until("Clear", Ok));
    CHECK(stats::HypixelHealth().level == Health::Working);
    Fail("urchin/Unlucky2", 502);
    CHECK(Until("Unlucky2", [](auto& s) { return s.tagsFailed && !s.tagsPending; }));
    CHECK(urchin().level == Health::Trouble && urchin().error == "HTTP 502");
    CHECK(Until("Lucky", [](auto& s) { return s.tags.size() == 1 && !s.tagsPending; }));
    CHECK(urchin().level == Health::Working && urchin().error.empty());
    CHECK(stats::providers::Statuses()[1].health.level == Health::Off);

    // A failed lookup is tried again by itself, but not at once.
    auto failed = [](const stats::PlayerStats& s) { return s.state == State::Error; };
    Fail("mojang/Flaky", 400);
    CHECK(Until("Flaky", failed));
    CHECK(!Until("Flaky", Ok, 500));
    CHECK(Asked("mojang/Flaky") == 1);
    Fail("mojang/Flaky", 0);
    CHECK(Until("Flaky", Ok, 8000));

    // A service that's down for a moment looks like loading, and is asked again soon. Down for longer,
    // the player says so, until it's back.
    CHECK(!Of("Blip").requested);
    Fail("hypixel/Blip", 502);
    Fail("hypixel/Outage", 502);
    CHECK(!Until("Blip", failed, 1000));
    CHECK(Of("Blip").state == State::Pending && Of("Blip").requested);
    CHECK(Asked("hypixel/Blip") == 1);
    Fail("hypixel/Blip", 0);
    CHECK(Until("Blip", Ok, 4000));
    CHECK(Until("Outage", failed, 9000));
    CHECK(Asked("hypixel/Outage") == 3);
    CHECK(Of("Outage").error == "Hypixel is down");
    CHECK(stats::HypixelHealth().level == Health::Trouble && stats::HypixelHealth().error == "Hypixel is down");
    Fail("hypixel/Outage", 0);
    CHECK(Until("Outage", Ok, 10000));

    // Clearing the cache looks players up again.
    const int before = Asked("hypixel/Flaky");
    stats::ClearCache();
    CHECK(Until("Flaky", Ok));
    CHECK(Asked("hypixel/Flaky") == before + 1);

    // Bordic hears about nobody until it's asked for: a key alone only gets its tags.
    Cfg().bordicKey = "bkey";
    stats::providers::ApplyConfig();
    CHECK(Until("Flaky", [](auto& s) { return Asked("bordictags/Flaky") > 0 && !s.tagsPending; }));
    CHECK(Asked("bordic/Flaky") == 0);
    Cfg().bordicWinstreak = true;
    stats::providers::ApplyConfig();
    CHECK(Until("Flaky", [](auto& s) { return s.pingAvg == 40; }));
    Cfg().bordicWinstreak = false;
    Cfg().bordicKey.clear();
    stats::providers::ApplyConfig();
    CHECK(Until("Flaky", [](auto& s) { return s.pingAvg == -1; }));

    LobbyTests();
    LookupTests();
    TagQueueTests();

    // A refused key stops all lookups until there's a new one. Stats already loaded stay.
    auto noKey = [](const stats::PlayerStats& s) { return s.state == State::NoKey; };
    CHECK(stats::Key() == stats::KeyState::Ok);
    stats::SetApiKey("expired");
    CHECK(stats::HypixelHealth().level == Health::Checking);
    CHECK(Until("Newcomer", noKey));
    CHECK(stats::Key() == stats::KeyState::Refused && stats::HypixelHealth().level == Health::Refused);
    CHECK(Until("Another", noKey));
    Until("Newcomer", Ok, 500);
    CHECK(Asked("hypixel/Newcomer") == 1);
    CHECK(Asked("mojang/Another") == 0);
    CHECK(Ok(Of("Flaky")));
    stats::SetApiKey("");
    CHECK(stats::Key() == stats::KeyState::Missing && stats::HypixelHealth().level == Health::Off);
    stats::SetApiKey("good");
    CHECK(Until("Newcomer", Ok));
    CHECK(Until("Another", Ok));

    // A key with no requests left doesn't hold up a new one.
    SetNet([] { g_noRequestsLeft = true; });
    CHECK(Until("Spent", Ok));
    stats::Request("Fresh", stats::Priority::Lobby);
    Sleep(300);
    CHECK(Asked("hypixel/Fresh") == 0);
    SetNet([] { g_noRequestsLeft = false, g_goodKey = "good2"; });
    stats::SetApiKey("good2");
    CHECK(Until("Fresh", Ok));

    // Unloading doesn't wait for the rate limit to reset.
    {
        std::lock_guard lock(g_netMu);
        g_noRequestsLeft = true;
    }
    CHECK(Until("Last", Ok));
    stats::Request("Waiting", stats::Priority::Lobby);
    stats::Request("Talker");
    Sleep(500);
    CHECK(Asked("mojang/Talker") == 0);  // someone in chat doesn't get as far as asking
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
    NoteTests();
    BackupTests();
    CardTests();
    AutoplayTests();
    StatsTests();
    std::error_code ec;
    fs::remove_all(Folder(), ec);
    std::printf("%d checks, %d failed\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
