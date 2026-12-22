// Tests for what's read from the game (sidebar.cpp, hud.cpp) against a stand-in for its Java side
// (fake_jvm.h), and for Session Stats and quests against made-up replies. The real files run, with their
// real waits. In three parts that can run at the same time, by argument: none, "session" and "quests".
// About 20 seconds.
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "fake_jvm.h"
#include "game/chat.h"
#include "game/game.h"
#include "net/http.h"
#include "notify.h"
#include "stats/hypixel.h"
#include "stats/quests.h"
#include "stats/session.h"
#include "util/crash.h"
#include "util/log.h"
#include "util/paths.h"
#include "util/threads.h"

#ifndef _WIN32  // tools/preview's stand-in for windows.h leaves this to whoever uses it
unsigned long long GetTickCount64() {
    using namespace std::chrono;
    return (unsigned long long)duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count() + 10'000'000;
}
#endif

namespace fs = std::filesystem;
using namespace goose;
using chat::Place, stats::GameMode;

namespace {
int g_checks = 0, g_failed = 0;
#define CHECK(c) \
    do { \
        ++g_checks; \
        if (!(c)) ++g_failed, std::printf("%s:%d: failed: %s\n", __FILE__, __LINE__, #c); \
    } while (0)

Place g_place = Place::Unknown;
GameMode g_mode = GameMode::Bedwars;
std::string g_server;
bool g_counts = true, g_milkWoreOff = false, g_screen = false;
std::vector<std::string> g_did;
std::vector<stats::LobbyPlayer> g_players;
int g_handedOver = 0;  // times the tab list's players were passed on

std::mutex g_mu;
std::atomic<int> g_lookups{0};  // times your own stats were asked for
stats::PlayerStats g_api;     // what Hypixel answers with (guarded by g_mu, like the next two)
std::string g_questsJson;
int g_listStatus = 500;

fs::path Folder() {
    static const fs::path dir = [] {
        const auto d = fs::temp_directory_path() / ("gooseify_game_tests_" + std::to_string(GetTickCount64()));
        fs::create_directories(d);
        return d;
    }();
    return dir;
}

bool Within(int ms, const std::function<bool()>& holds) {
    const auto end = GetTickCount64() + ms;
    while (!holds()) {
        if (GetTickCount64() > end) return false;
        Sleep(20);
    }
    return true;
}
}  // namespace

namespace goose {
namespace chat {
Place CurrentPlace() { return g_place; }
GameMode CurrentMode() { return g_mode; }
bool InParty(const std::string&) { return false; }
LiveGame::Tally Tally() { return {4, 2, 1}; }
bool TakeMilkWoreOff() { return std::exchange(g_milkWoreOff, false); }
void SetPlace(Place p, const std::string& server, GameMode mode, int, bool, int, bool counts) {
    g_counts = counts;
    g_place = p;
    g_server = server;
    g_mode = mode;
}
void SetPlayersFromTab(const std::vector<stats::LobbyPlayer>& p) {
    g_players = p;
    ++g_handedOver;
}
void OnTitle(const std::string& title, const std::string& sub) { g_did.push_back("title " + title + "|" + sub); }
}  // namespace chat
namespace game {
void PrintChat(const std::string& m) { g_did.push_back("print " + m); }
bool ScreenOpen() { return g_screen; }
bool ChatReadable() { return true; }
namespace detail {  // game.cpp's
jclass g_cls[map::ClsCount]{};
jmethodID g_meth[map::MethCount]{};
jfieldID g_fld[map::FldCount]{};
jmethodID g_collToArray = nullptr;
jobject g_mc = nullptr;
bool Failed(JNIEnv* env) {
    if (!env->ExceptionCheck()) return false;
    env->ExceptionClear();
    return true;
}
std::string JavaString(JNIEnv* env, jstring s) { return s ? env->GetStringUTFChars(s, nullptr) : ""; }
bool IsNpcProfile(JNIEnv*, jobject) { return false; }
}  // namespace detail
}  // namespace game
namespace notify {
void Push(Kind, const std::string& title, const std::string& body, unsigned) { g_did.push_back("notify " + title + "|" + body); }
}  // namespace notify
namespace log {
void Write(const char*, ...) {}
}  // namespace log
namespace threads {
void Track(std::thread*) {}
}  // namespace threads
namespace crash {
void InstallTerminateHandler() {}
void LogException(const char* where, const std::exception* e) { std::printf("  (caught in %s: %s)\n", where, e ? e->what() : "?"); }
}  // namespace crash
namespace paths {
fs::path DataDir() { return Folder(); }
std::string Narrow(const std::wstring& s) { return fs::path(s).string(); }
bool WriteAtomic(const fs::path& file, const std::string& content) {
    std::ofstream(file, std::ios::binary) << content;
    return true;
}
}  // namespace paths
namespace http {
Response Get(const std::string& url, const Headers&) {
    std::lock_guard lock(g_mu);
    Response r;
    r.status = url.find("resources/quests") != std::string::npos ? g_listStatus : 404;
    r.body = R"({"quests": {"bedwars": [
        {"id": "weekly", "name": "Weekly Quest: Bed Wars Wins", "requirements": [{"type": "WeeklyResetQuestRequirement"}],
         "objectives": [{"id": "wins", "integer": 50}]},
        {"id": "first", "name": "Daily Quest: First Win of the Day", "objectives": [{"id": "win", "type": "BooleanObjective"}]},
        {"id": "two", "name": "One More Game", "objectives": [{"id": "play", "integer": 2}, {"id": "beds", "integer": 3}]},
        "nonsense"]}})";
    return r;
}
}  // namespace http
namespace stats {
PlayerStats LookupNow(const std::string& name, std::string* quests) {
    std::lock_guard lock(g_mu);
    ++g_lookups;
    PlayerStats s = g_api;
    s.name = name;
    if (quests) *quests = g_questsJson;
    return s;
}
}  // namespace stats
}  // namespace goose

namespace {
using namespace goose::game::map;
using fake::List, fake::New, fake::Object, fake::String;

bool Did(const std::string& what) { return std::find(g_did.begin(), g_did.end(), what) != g_did.end(); }

// The game: one world with a scoreboard, one connection with a player list.
struct Game {
    Object *mc = New(), *world = New(), *board = New(), *objective = New(), *net = New(), *gui = New(), *player = New();

    Game() {
        using namespace goose::game::detail;
        for (int i = 0; i < ClsCount; ++i) g_cls[i] = reinterpret_cast<jclass>((intptr_t)i + 1);
        for (int i = 0; i < MethCount; ++i) g_meth[i] = reinterpret_cast<jmethodID>((intptr_t)i + 1);
        for (int i = 0; i < FldCount; ++i) g_fld[i] = reinterpret_cast<jfieldID>((intptr_t)i + 1);
        g_collToArray = reinterpret_cast<jmethodID>(fake::kToArray);
        g_mc = fake::Ref(mc);
        mc->fields = {{theWorld, world}, {ingameGUI, gui}, {thePlayer, player}};
        mc->gives[getNetHandler] = net;
        world->gives[getScoreboard] = board;
        world->fields[loadedEntityList] = List({});
        board->gives[getObjectiveInDisplaySlot] = objective;
        net->gives[getPlayerInfoMap] = List({});
        player->gives[getActivePotionEffects] = List({});
    }

    // Each line split around a symbol, as Hypixel sends them: a team's prefix and suffix, and a made-up player.
    void Sidebar(const std::string& title, const std::vector<std::string>& lines) {
        objective->gives[objectiveTitle] = String("\xC2\xA7" "e\xC2\xA7" "l" + title);
        std::vector<Object*> scores;
        for (size_t i = 0; i < lines.size(); ++i) {
            const std::string who = "\xF0\x9F\x8E\x82" + std::string("\xC2\xA7") + char('a' + i % 6);
            Object *team = New(), *score = New();
            const size_t cut = std::min<size_t>(lines[i].size(), 11);
            team->prefix = "\xC2\xA7" "f" + lines[i].substr(0, cut);
            team->suffix = lines[i].substr(cut);
            score->gives[scorePlayerName] = String(who);
            board->teams[who] = team;
            scores.push_back(score);
        }
        board->gives[getSortedScores] = List(scores);
    }
    Object* Player(const std::string& name, const std::string& prefix) {
        Object *info = New(), *profile = New(), *id = New();
        profile->gives = {{profileName, String(name)}, {profileId, id}};
        id->gives[uuidToString] = String("00000000-0000-4000-8000-" + name);
        info->gives[getGameProfile] = profile;
        if (!prefix.empty()) {
            Object* team = New();
            team->prefix = prefix;
            info->gives[getPlayerTeam] = team;
        }
        return info;
    }
    void Players(const std::vector<Object*>& p) { net->gives[getPlayerInfoMap] = List(p); }
    void Stands(const std::vector<std::tuple<std::string, double, double>>& texts) {
        std::vector<Object*> all;
        for (const auto& [text, x, z] : texts) {
            Object* s = New();
            s->cls = EntityArmorStand;
            s->gives[getCustomNameTag] = String(text);
            s->values = {{posX, x}, {posZ, z}};
            all.push_back(s);
        }
        Object* cow = New();  // something else, and a stand without a name
        cow->cls = Entity;
        Object* bare = New();
        bare->cls = EntityArmorStand;
        all.push_back(cow);
        all.push_back(bare);
        world->fields[loadedEntityList] = List(all);
    }
    void Inventory(const std::vector<std::pair<int, int>>& items, bool using_ = false) {  // id, count
        std::vector<Object*> slots = {nullptr};  // empty slots are null
        for (const auto& [id, count] : items) {
            Object *stack = New(), *item = New();
            item->numbers[getIdFromItem] = id;
            stack->gives[getItem] = item;
            stack->values[stackSize] = count;
            slots.push_back(stack);
        }
        Object* inventory = New();
        inventory->fields[mainInventory] = List(slots);
        player->fields[playerInventory] = inventory;
        player->numbers[isUsingItem] = using_;
    }
    void Effects(const std::vector<std::tuple<int, int, int>>& effects) {  // id, seconds, amplifier
        std::vector<Object*> all;
        for (const auto& [id, seconds, amp] : effects) {
            Object* e = New();
            e->numbers = {{getPotionID, id}, {getDuration, seconds * 20}, {getAmplifier, amp}};
            all.push_back(e);
        }
        player->gives[getActivePotionEffects] = List(all);
    }
};

std::vector<std::string> Names() {
    std::vector<std::string> out;
    for (const auto& p : g_players) out.push_back(p.name);
    return out;
}

const std::vector<std::string> kPregame = {"12/21/26 m181CJ", "Map: Lighthouse", "Players: 2/8", "Waiting..."};
const std::vector<std::string> kPlaying = {"12/21/26 m181CJ", "Diamond II in 4:10", "R Red: 1", "B Blue: 1", "Kills: 0"};
const char *kRed = "\xC2\xA7" "c\xC2\xA7" "lR \xC2\xA7" "c", *kBlue = "\xC2\xA7" "9\xC2\xA7" "lB \xC2\xA7" "9";

void NextFrame() { game::detail::g_readThisFrame = false; }

void PlaceTests(Game& g) {
    JNIEnv* env = fake::Env();
    auto read = [&] {
        Sleep(1020);  // it looks once a second
        NextFrame(), game::detail::UpdatePlace(env);
    };
    session::SetSelf("Me");
    // No sidebar yet.
    NextFrame(), game::detail::UpdatePlace(env);
    CHECK(g_place == Place::Unknown);

    g.Sidebar("BED WARS", kPregame);
    g.Players({g.Player("x1scrambled", ""), g.Player("Me", "")});
    read();
    CHECK(g_place == Place::Pregame && g_server == "m181CJ" && g_mode == GameMode::Bedwars);
    CHECK(g_handedOver == 0);

    // The game has started, but the list still has the scrambled names.
    g.Sidebar("BED WARS", kPlaying);
    read();
    CHECK(g_place == Place::Game);
    CHECK(g_handedOver == 0);
    // The real names, with a shop NPC among them, and someone whose name isn't one.
    g.Players({g.Player("Me", kRed), g.Player("Rival", kBlue), g.Player("5gi0959085", ""), g.Player("[NPC] Shop", "")});
    read();
    CHECK(g_handedOver == 1);
    CHECK((Names() == std::vector<std::string>{"Me", "Rival"}));
    CHECK(!g_players.empty() && g_players[0].uuid.find('-') == std::string::npos);
    CHECK(game::TeamColor("Rival") == '9' && game::TeamLetter("Rival") == 'B');
    CHECK(game::detail::IsGamePlayer("Rival", "Rival") && !game::detail::IsGamePlayer("5gi0959085", "5gi0959085"));
    CHECK(game::detail::LastSidebar().diamondTier == 1 && game::detail::LastSidebar().teams == 2);

    // Dead for a moment: still on their team.
    g.Players({g.Player("Me", kRed), g.Player("Rival", "")});
    read();
    CHECK((Names() == std::vector<std::string>{"Me", "Rival"}));
    CHECK(game::TeamLetter("Rival") == 'B');

    // A method that throws leaves no exception behind, and no frame open.
    g.board->throws[getPlayersTeam] = true;
    read();
    CHECK(!fake::pending);
    g.board->throws.clear();

    // Another game's teams are its own.
    g.Sidebar("BED WARS", {"12/21/26 m7B", "Diamond II in 5:59", "R Red: 1", "B Blue: 1"});
    read();
    CHECK(g_server == "m7B" && game::TeamLetter("Rival") == 0);

    g.Sidebar("BED WARS", {"12/21/26 L4C", "Level: 120", "Progress: 900/5k"});
    read();
    CHECK(g_place == Place::Hub);

    // The usual start: the real names came along with the game's sidebar. They're used at once, and the start is
    // seen within a moment.
    g.Sidebar("BED WARS", {"12/21/26 m9Z", "Map: Lighthouse", "Players: 2/8", "Starting in 1s"});
    g.Players({g.Player("k2scrambled", ""), g.Player("Me", "")});
    read();
    CHECK(g_place == Place::Pregame);
    g_handedOver = 0;
    g.Sidebar("BED WARS", {"12/21/26 m9Z", "Diamond II in 5:59", "R Red: 1", "B Blue: 1"});
    g.Players({g.Player("Me", kRed), g.Player("Other", kBlue)});
    Sleep(270);
    NextFrame(), game::detail::UpdatePlace(env);
    CHECK(g_place == Place::Game && g_handedOver == 1);
    CHECK((Names() == std::vector<std::string>{"Me", "Other"}));
    g.Sidebar("BED WARS", {"12/21/26 L4C", "Level: 120", "Progress: 900/5k"});
    read();

    // In German: said once.
    g.Sidebar("BED WARS", {"21/12/26 m1A", "R Rot: 1", "B Blau: 1", "G Grn: 1"});
    read();
    CHECK(g_did.empty());
    read();
    read();
    CHECK(std::count_if(g_did.begin(), g_did.end(), [](const auto& d) { return d.rfind("print Hypixel isn't in English", 0) == 0; }) == 1);
    g_did.clear();
}

void HudTests(Game& g) {
    JNIEnv* env = fake::Env();
    auto read = [&] {
        Sleep(520);
        NextFrame(), game::detail::UpdateGameHud(env);
    };
    g.Sidebar("BED WARS", kPlaying);
    Sleep(1020);
    NextFrame(), game::detail::UpdatePlace(env);

    g.Stands({{"\xC2\xA7" "b\xC2\xA7" "lDiamond", 10, 10}, {"\xC2\xA7" "eTier \xC2\xA7" "cII", 10, 10}, {"\xC2\xA7" "eSpawns in \xC2\xA7" "c23\xC2\xA7" "e seconds!", 10, 10},
              {"Diamond", 50, 10}, {"Tier II", 50, 10}, {"Spawns in 23 seconds!", 50, 10},
              {"Emerald", 0, 0}, {"Tier I", 0, 0}, {"Spawns in 41 seconds!", 0.4, 0}, {"Spawns in 5 seconds!", 90, 90}});
    g.Effects({{1, 7, 1}, {14, 30, 0}, {8, 4000, 4}});
    read();
    const auto& hud = game::CurrentHud();
    CHECK(hud.inGame);
    CHECK(hud.diamond.count == 2 && hud.diamond.seconds == 23 && hud.diamond.tier == "II" && !hud.diamond.estimated);
    CHECK(hud.emerald.count == 1 && hud.emerald.seconds == 41 && hud.emerald.tier == "I");
    CHECK(hud.effects.size() == 2);  // a lobby's endless Jump Boost isn't a potion
    CHECK(hud.effects.size() == 2 && hud.effects[0].name == "Speed" && hud.effects[0].level == 2 && hud.effects[1].name == "Invisibility");
    CHECK(g_did.empty());

    // Walked away: counted on. Speed is about to end, and a trap went off.
    g.Stands({});
    g.Effects({{1, 4, 1}, {14, 28, 0}, {4, 10, 0}});
    read();
    CHECK(hud.diamond.estimated && hud.diamond.seconds >= 21 && hud.diamond.seconds <= 23);
    CHECK(Did("notify Speed 2 ending|Runs out in 5 seconds"));
    CHECK(Did("notify Mining Fatigue|You walked into a trap"));
    CHECK(g_did.size() == 2);
    read();
    CHECK(g_did.size() == 2);  // once each
    g_did.clear();

    // The sidebar's event and beds, and this game's counts.
    g.Sidebar("BED WARS", {"12/21/26 m181CJ", "Diamond II in 4:10", "R Red: \xE2\x9C\x93 YOU", "B Blue: 1", "Kills: 0"});
    Sleep(1020);
    NextFrame(), game::detail::UpdatePlace(env);
    read();
    CHECK(hud.event == "Diamond II" && hud.eventIn == 250 && hud.gameTime == 110);
    CHECK(hud.teams.size() == 2 && hud.teams[0].bed && hud.teams[1].left == 1);
    CHECK(hud.counted && hud.kills == 4 && hud.finals == 2 && hud.beds == 1);
    CHECK(g_counts);

    // Arrows: only with a bow, once at five and once at none, and not into a chest.
    g_did.clear();
    auto have = [&](const std::vector<std::pair<int, int>>& items, bool using_ = false) {
        g.Inventory(items, using_);
        read();
    };
    have({{262, 9}});
    have({{262, 4}});
    CHECK(g_did.empty());
    have({{261, 1}, {262, 6}});
    have({{261, 1}, {262, 5}});
    CHECK(g_did.size() == 1 && Did("notify Low on arrows|5 left"));
    have({{261, 1}, {262, 4}});
    have({{261, 1}});
    CHECK(g_did.size() == 2 && Did("notify Out of arrows|"));
    have({{261, 1}, {262, 16}});
    g_screen = true;
    have({{261, 1}});
    g_screen = false;
    CHECK(g_did.size() == 2);

    // Magic Milk: drunk, not dropped. The game says when it's over.
    auto milk = [&] { return std::any_of(hud.effects.begin(), hud.effects.end(), [](const auto& e) { return e.name == "Magic Milk"; }); };
    have({{335, 2}});
    have({{335, 1}});
    CHECK(!milk());
    have({{335, 1}}, true);
    have({});
    CHECK(milk());
    read();
    CHECK(milk());
    g_milkWoreOff = true;
    read();
    CHECK(!milk());
    g_did.clear();

    // Titles.
    auto title = [&](const char* t, const char* sub, int timer) {
        g.gui->fields = {{displayedTitle, t ? String(t) : nullptr}, {displayedSubTitle, sub ? String(sub) : nullptr}};
        g.gui->values[titlesTimer] = timer;
        Sleep(220);
        game::detail::WatchTitles(env);
    };
    title("TRAP TRIGGERED!", "Your Alarm trap has been set off!", 50);
    title("TRAP TRIGGERED!", "Your Alarm trap has been set off!", 40);
    CHECK(g_did.size() == 1 && Did("title TRAP TRIGGERED!|Your Alarm trap has been set off!"));
    title(nullptr, nullptr, 0);
    title("TRAP TRIGGERED!", "Your Alarm trap has been set off!", 50);  // another one
    CHECK(g_did.size() == 2);
    title("VICTORY!", nullptr, 50);
    CHECK(Did("title VICTORY!|"));
    g_did.clear();

    // Due, but another read has this frame: it waits for the next.
    read();
    const int before = hud.stands;
    g.Stands({{"One", 1, 1}, {"Two", 2, 2}, {"Three", 3, 3}, {"Four", 4, 4}});
    Sleep(520);
    NextFrame();
    using game::detail::TakeTurn;
    CHECK(!TakeTurn(10'400, 10'000, 500));
    CHECK(TakeTurn(10'500, 10'000, 500) && !TakeTurn(10'500, 10'000, 500));
    CHECK(TakeTurn(11'000, 10'000, 500));  // a frame a second: nobody is left out
    game::detail::UpdateGameHud(env);
    CHECK(hud.stands == before);
    read();
    CHECK(hud.stands > before);

    // Out of the game, everything goes.
    g_place = Place::Hub;
    NextFrame(), game::detail::UpdateGameHud(env);
    CHECK(!hud.inGame && hud.effects.empty() && hud.diamond.seconds < 0);
    CHECK(fake::frames == 0);
    CHECK(fake::broken == 0);
}

void QuestTests() {
    using quests::Quest;
    quests::Update("");
    CHECK(!quests::Get().ready && !quests::Get().status.empty());  // the list couldn't be loaded; not asked again at once
    {
        std::lock_guard lock(g_mu);
        g_listStatus = 200;
    }
    quests::Update("");
    CHECK(!quests::Get().ready);
}

// The quest list is asked for again after five minutes, so these need a program of their own.
void QuestProgressTests() {
    using quests::Quest;
    g_listStatus = 200;
    const long long now = (long long)std::time(nullptr) * 1000;
    quests::Update(nlohmann::json{{"first", {{"completions", {{{"time", now}}}}}},
                                  {"two", {{"active", {{"objectives", {{"play", 1}, {"beds", 9}}}}}, {"completions", {{{"time", 1}}}}}},
                                  {"weekly", {{"completions", {{{"time", now - 15LL * 86'400'000}}}}}}}.dump());
    auto v = quests::Get();
    CHECK(v.ready && v.quests.size() == 3);
    if (v.quests.size() != 3) return;
    CHECK(v.quests[0].name == "First Win of the Day" && v.quests[0].status == Quest::Status::Done && v.quests[0].progress == 1);
    CHECK(v.quests[1].status == Quest::Status::Active && v.quests[1].progress == 4 && v.quests[1].target == 5);  // 9 beds count as 3
    CHECK(v.quests[2].weekly && v.quests[2].status == Quest::Status::NotStarted && v.quests[2].target == 50);  // done two weeks ago
    for (const char* odd : {"", "not json", "[]", R"({"first": 3, "two": {"active": [], "completions": {}}})"}) {
        quests::Update(odd);
        v = quests::Get();
        CHECK(v.ready && v.quests.size() == 3 && v.quests[0].status == Quest::Status::NotStarted);
    }
}

std::string Text(const fs::path& file) {
    std::ifstream in(file);
    return {std::istreambuf_iterator<char>(in), {}};
}

void SessionTests() {
    auto api = [](int finals, int deaths, int wins) {
        std::lock_guard lock(g_mu);
        g_api.state = stats::State::Ok;
        g_api.finals = finals;
        g_api.finalDeaths = deaths;
        g_api.wins = wins;
    };
    {
        std::lock_guard lock(g_mu);
        g_api.state = stats::State::NoKey;
    }
    // Session Stats is off: Hypixel isn't asked.
    session::SetSelf("Goose");
    session::Start();
    Sleep(2500);
    CHECK(g_lookups == 0);
    session::Enable(true);
    CHECK(Within(4000, [] { return session::Get().status.find("add your Hypixel API key") != std::string::npos; }));
    CHECK(!session::Get().ready);
    // It starts as soon as there's a key.
    api(100, 40, 20);
    CHECK(Within(4000, [] { return session::Get().ready; }));
    CHECK(session::Get().delta.finals == 0 && session::Get().overall.finals == 100 && session::Get().status.empty());

    // A final in chat shows at once; Hypixel's numbers don't count it again.
    session::Count(session::Event::Final);
    CHECK(session::Get().delta.finals == 0);  // not in a game
    session::GameStarted();
    session::Count(session::Event::Final);
    session::Count(session::Event::Final);
    CHECK(session::Get().live && session::Get().delta.finals == 2);
    api(102, 41, 21);
    session::LeftServer();
    session::Refresh();
    CHECK(session::Get().delta.wins == 0);
    CHECK(Within(9000, [] { return session::Get().delta.wins == 1; }));
    CHECK(session::Get().delta.finals == 2 && session::Get().delta.finalDeaths == 1 && !session::Get().live);

    // A Dream or private game: nothing in it counts, not even its time.
    session::DoesNotCount();
    session::GameStarted();
    session::StartClock(GameMode::Bedwars);
    session::Count(session::Event::Final);
    session::StopClock();
    CHECK(session::Get().uncounted && !session::Get().live && session::Get().delta.finals == 2 && session::Get().time[0].games == 0);
    session::LeftServer();
    CHECK(!session::Get().uncounted);
    // Game time: once per game, and it's still there when the session goes on.
    session::StartClock(GameMode::Bedwars);
    Sleep(2100);
    session::StopClock();
    session::StopClock();
    CHECK(session::Get().time[0].games == 1 && session::Get().time[0].Average() >= 2);

    // Switched off: nothing more is asked, not even after a game. Back on soon after, the session goes on.
    session::Enable(false);
    const int before = g_lookups;
    session::Refresh();
    Sleep(7000);
    CHECK(g_lookups == before);
    session::Enable(true);
    CHECK(Within(4000, [&] { return g_lookups == before + 1; }));
    CHECK(session::Get().ready && session::Get().delta.wins == 1);

    // Loaded again soon after: the same session goes on.
    session::Stop();
    session::SetSelf("Somebody");
    session::SetSelf("Goose");
    CHECK(!session::Get().ready);
    session::Start();
    CHECK(Within(4000, [] { return session::Get().ready; }));
    CHECK(session::Get().delta.finals == 2 && session::Get().delta.wins == 1);
    CHECK(session::Get().time[0].games == 1 && session::Get().time[0].seconds >= 2);
    session::Reset();
    CHECK(session::Get().time[0].games == 0);
    CHECK(session::Get().delta.finals == 0 && session::Get().delta.wins == 0);
    // Another account starts its own.
    session::SetSelf("Alt");
    CHECK(!session::Get().ready && session::Self() == "Alt");
    CHECK(Within(4000, [] { return session::Get().ready; }));
    CHECK(session::Get().delta.finals == 0 && session::Get().overall.name == "Alt");
    // While the file can't be read, it isn't written over; what's new is saved after.
    const auto file = Folder() / "session.json", kept = Folder() / "session.kept";
    CHECK(Within(4000, [&] { return Text(file).find("\"Alt\"") != std::string::npos; }));
    fs::rename(file, kept);
    fs::create_directories(file);
    session::Reset();
    Sleep(2500);
    CHECK(fs::is_directory(file));
    fs::remove(file);
    fs::rename(kept, file);
    session::Stop();
    CHECK(Text(file).find("\"Goose\"") != std::string::npos && Text(file).find("\"Alt\"") != std::string::npos);

    // The first account's is still there: each has its own.
    api(110, 41, 21);
    session::SetSelf("Goose");
    session::Start();
    CHECK(Within(4000, [] { return session::Get().ready; }));
    CHECK(session::Get().delta.finals == 8);
    // An answer without any stats isn't taken for real.
    {
        std::lock_guard lock(g_mu);
        g_api = {};
        g_api.state = stats::State::Ok;
    }
    const int asked = g_lookups;
    session::Refresh();
    CHECK(Within(9000, [&] { return g_lookups > asked; }));
    Sleep(200);
    CHECK(session::Get().delta.finals == 8);
    session::Stop();
    api(110, 41, 21);

    // A value of the wrong kind is no session either.
    std::ofstream(Folder() / "session.json") << R"({"players": {"Third": {"lastSeen": 99999999999, "base": null}}})";
    session::SetSelf("Third");
    session::Start();
    CHECK(Within(4000, [] { return session::Get().ready; }));
    CHECK(session::Get().delta.finals == 0);
    session::Stop();

    // A damaged file is no session.
    std::ofstream(Folder() / "session.json") << "{\"player\": \"Goose\", \"base\"";
    session::SetSelf("Goose");
    session::Start();
    CHECK(Within(4000, [] { return session::Get().ready; }));
    CHECK(session::Get().delta.finals == 0);
    session::Stop();
}
}  // namespace

int main(int argc, char** argv) {
    const std::string part = argc > 1 ? argv[1] : "";
    if (part == "session") {
        SessionTests();
    } else if (part == "quests") {
        QuestProgressTests();
    } else {
        Game game;
        QuestTests();
        PlaceTests(game);
        HudTests(game);
    }
    std::error_code ec;
    fs::remove_all(Folder(), ec);
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
