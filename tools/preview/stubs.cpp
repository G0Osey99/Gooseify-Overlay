// The rest of Gooseify, as far as the UI can see it, answered with sample data (core/ui/sample.cpp).
#include <windows.h>

#include <string>
#include <vector>

#include "util/perf.h"
#include "config.h"
#include "core.h"
#include "game/autoplay.h"
#include "game/chat.h"
#include "game/game.h"
#include "game/jvm.h"
#include "game/log_watcher.h"
#include "net/updates.h"
#include "notify.h"
#include "stats/backup.h"
#include "stats/encounters.h"
#include "stats/hypixel.h"
#include "stats/notes.h"
#include "stats/providers.h"
#include "stats/quests.h"
#include "stats/session.h"
#include "util/report.h"
#include "ui/sample.h"

#ifndef _WIN32
unsigned long long g_previewNow = 10'000'000;  // advanced by main, one frame at a time
unsigned long long GetTickCount64() { return g_previewNow; }
#else
unsigned long long g_previewNow = 0;  // Windows has the real clock
#endif

// Players besides the sample eight, on the other four teams (and more, for a hub's tab list). Set by main.
int g_previewExtra = 0;
goose::chat::Place g_previewPlace = goose::chat::Place::Game;
namespace {
std::vector<std::string> Everyone() {
    auto names = goose::ui::sample::LobbyNames();
    for (int i = 0; i < g_previewExtra; ++i) names.push_back("Wanderer" + std::to_string(1000 + i * 37));
    return names;
}
int Extra(const std::string& name) { return name.rfind("Wanderer", 0) == 0 ? (std::stoi(name.substr(8)) - 1000) / 37 : -1; }
}  // namespace

namespace goose {
Config& Cfg() {
    static Config c = [] {
        Config c;
        c.hypixelApiKey = "sample";
        c.urchinKey = "sample";
        c.watcherKey = "sample";
        c.bordicWinstreak = true;
        return c;
    }();
    return c;
}
bool SaveConfig() { return true; }
bool g_saveFailed = false;  // set by main
bool SaveFailed() { return g_saveFailed; }
void RequestUnload() {}
void OpenPage(const wchar_t*) {}
}  // namespace goose

std::string g_previewUpdate;  // set by main
namespace goose::updates {
std::string Found() { return g_previewUpdate; }
void Start() {}
}  // namespace goose::updates
namespace goose::perf {
std::string Summary() { return "7300 frames, 8.2 ms each; 3 slow (up to 31 ms), 0 of them because of Gooseify. Gooseify: 0.42 ms a frame, at most 1.9 ms (tab list: 1.6 ms)"; }
}
namespace goose::report {
std::string Collect() { return {}; }
}  // namespace goose::report

namespace goose::autoplay {
std::string Mode() { return "bedwars_eight_two"; }
std::string ModeName(const std::string&) { return "Doubles"; }
}  // namespace goose::autoplay

namespace goose::chat {
std::string CurrentGameKey() { return "m181CJ"; }
Place CurrentPlace() { return g_previewPlace; }
Life LifeOf(const std::string& name) { return ui::sample::LifeOf(name); }
bool InParty(const std::string& name) { return name == "pondhopper"; }
int CurrentBedwars() { return 0; }
stats::GameMode g_mode = stats::GameMode::Bedwars;
int g_duel = 0;
stats::GameMode CurrentMode() { return g_mode; }
int CurrentDuel() { return g_duel; }
Source CurrentSource() { return Source::Game; }
const char* Name(Place) { return "game"; }
const char* Name(Source) { return "game chat"; }
std::vector<PartyJoin> Parties() { return {}; }
std::vector<std::string> Players() { return Everyone(); }
std::string Server() { return "mini181CJ"; }
}  // namespace goose::chat

namespace goose::encounters {
void Clear() {}
size_t Count() { return 214; }
std::vector<Entry> Recent(const std::string&, size_t) {
    return {{"Larkspur_", "", 5, 1766000000, 1766300000, "m181CJ"}, {"EmberVale", "", 2, 1765000000, 1766200000, "m77A", stats::GameMode::SkyWars}};
}
int TimesBefore(const std::string& name, const std::string&, const std::string&) { return name == "Larkspur_" ? 4 : name == "EmberVale" ? 1 : 0; }
}  // namespace goose::encounters

namespace goose::backup {
std::string Export() { return "Gooseify-backup-2026-12-21-190412.json"; }
std::vector<std::string> List() { return {"Gooseify-backup-2026-12-20-213055.json"}; }
std::string Import(const std::string&) { return {}; }
void OpenFolder() {}
}  // namespace goose::backup

namespace goose::notes {
std::optional<Note> Find(const std::string& name, const std::string&, bool) {
    for (const auto& n : All())
        if (n.name == name) return n;
    return std::nullopt;
}
void Set(Note) {}
void Remove(const Note&) {}
std::vector<Note> All(const std::string&) {
    return {{"tidewater", "", Mark::Good, "Rushes well, talks in party chat", 1766300000},
            {"Mossbank", "", Mark::Avoid, "Left mid-game twice", 1766200000},
            {"quietfern", "", Mark::None, "Friend of a guild mate", 1765000000}};
}
size_t Count() { return 3; }
bool Unsaved() { return false; }
stats::Tag AsTag(const Note& n) {
    const bool avoid = n.mark == Mark::Avoid, good = n.mark == Mark::Good;
    return {"You", avoid ? "Avoid" : good ? "Good" : "Note", avoid ? "Avoid" : good ? "Good teammate" : "Your note", n.text,
            avoid ? 0xFF5555u : good ? 0x55FF55u : 0x55FFFFu, true, !avoid};
}
}  // namespace goose::notes

namespace goose::game {
bool ChatReadable() { return true; }
const GameHud& CurrentHud() {
    static GameHud h = ui::sample::GameHud(GetTickCount64());
    return h;
}
const TabList& CurrentTab() {
    static TabList t;
    t = ui::sample::Tab();
    // Dead, so the game has taken them off its list: the tab list puts them back.
    std::erase_if(t.players, [](const TabPlayer& p) { return ui::sample::LifeOf(p.name).respawnIn > 0; });
    for (const auto& name : Everyone())
        if (Extra(name) >= 0) {
            TabPlayer p;
            p.name = name;
            p.formatted = std::string("\xC2\xA7") + TeamColor(name) + name;
            p.ping = 1;
            t.players.push_back(p);
        }
    return t;
}
int GameFramebuffer() { return 0; }
char TeamColor(const std::string& name) { return Extra(name) < 0 ? ui::sample::TeamOf(name) : "bfd8"[Extra(name) / 2 % 4]; }
char TeamLetter(const std::string& name) { return Extra(name) < 0 ? ui::sample::TeamLetterOf(name) : "AWPS"[Extra(name) / 2 % 4]; }
std::vector<MappingStatus> Mappings() { return {{"Minecraft", true}, {"GuiIngame", true}}; }
void PrintChat(const std::string&) {}
}  // namespace goose::game

namespace goose::jvm {
const char* Name(Launcher) { return "Lunar"; }
const char* Name(Naming) { return "Lunar"; }
const ProbeResult& Probe() {
    static ProbeResult p{true, true, Launcher::Lunar, Naming::Lunar, true, "sample"};
    return p;
}
}  // namespace goose::jvm

namespace goose::logwatch {
std::string ActivePath() { return "C:\\Users\\you\\.lunarclient\\logs\\latest.log"; }
void SetPathOverride(const std::string&) {}
}  // namespace goose::logwatch

namespace goose::notify {
std::vector<Item> Active(unsigned long long now, unsigned long long) { return ui::sample::Notifications(now); }
const char* Name(Kind k) {
    static const char* n[] = {"Parties joining", "Tagged players", "Bed destroyed", "Trap set off", "Potions running out", "Party invites", "Other teams' beds destroyed", "Low arrows and Magic Milk"};
    return n[(int)k];
}
void Push(Kind, const std::string&, const std::string&, unsigned) {}
void PushAlways(const std::string&, const std::string&, unsigned) {}
}  // namespace goose::notify

namespace goose::quests {
View Get() { return ui::sample::Quests(); }
}  // namespace goose::quests

namespace goose::session {
View Get() { return ui::sample::Session(); }
void Reset() {}
void Enable(bool) {}
std::string Self() { return ui::sample::Self(); }
}  // namespace goose::session

namespace goose::stats {
void ClearCache() {}
void Retry(const std::string&) {}
void Request(const std::string&, Priority) {}
KeyState g_previewKey = KeyState::Ok;  // set by main
bool g_previewLoaded = false;          // nobody still loading
KeyState Key() { return g_previewKey; }
Health HypixelHealth() {
    if (g_previewKey == KeyState::Refused) return {Health::Refused, -1, ""};
    return {Health::Working, 12, ""};
}
void SetApiKey(const std::string&) {}
std::vector<PlayerStats> Snapshot(const std::vector<std::string>& names) {
    const auto lobby = ui::sample::Lobby();
    std::vector<PlayerStats> out;
    for (const auto& n : names) {
        PlayerStats s;
        s.name = n;
        for (const auto& l : lobby)
            if (l.name == n) s = l;
        if (const int i = Extra(n); i >= 0 && g_previewExtra <= 8) {
            s = lobby[i % 5];
            s.name = n;
            s.tags.clear();
            if (i == 3) s.tags.push_back({"Urchin", "BC", "Blatant cheater", "", 0xAA0000, false});
        }
        if (g_previewLoaded && s.state == State::Pending) s.state = State::Ok;
        out.push_back(s);
    }
    return out;
}
}  // namespace goose::stats

namespace goose::stats::providers {
void ApplyConfig() {}
std::string Names(unsigned) { return "Urchin"; }
std::vector<Status> Statuses() {
    return {{"Urchin", true, 31, 0, "", {Health::Working, 3, ""}},
            {"Xadia", false, 4, 1, "key refused (403)", {Health::Refused, 900, "key refused (403)"}},
            {"Watcher", true, 29, 2, "HTTP 502", {Health::Trouble, 130, "HTTP 502"}},
            {"Bordic", false, 0, 0, "", {}},
            {"Urchin MFKDR", true, 30, 0, "", {Health::Working, 3, ""}}};
}
}  // namespace goose::stats::providers
