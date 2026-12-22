// Tests for what Gooseify makes of chat, the sidebar and the tab list as they come in: which lobby you're
// in, what's counted, and what AutoGG, AutoGL and requeue send. The real chat.cpp, autoplay.cpp, parse.cpp
// and generators.cpp run; the game and the network are stand-ins that write down what they're asked.
// Takes about 25 seconds, all of it waiting for the real delays.
#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

#include "config.h"
#include "game/autoplay.h"
#include "game/chat.h"
#include "game/game.h"
#include "game/generators.h"
#include "game/lookup.h"
#include "game/parse.h"
#include "notify.h"
#include "stats/encounters.h"
#include "stats/hypixel.h"
#include "stats/session.h"
#include "util/log.h"

#ifndef _WIN32  // tools/preview's stand-in for windows.h leaves this to whoever uses it
#include <chrono>
unsigned long long GetTickCount64() {
    return (unsigned long long)std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch()).count();
}
#endif

using namespace goose;
using chat::Place, stats::GameMode;

namespace {
int g_checks = 0, g_failed = 0;
#define CHECK(c) \
    do { \
        ++g_checks; \
        if (!(c)) ++g_failed, std::printf("%s:%d: failed: %s\n", __FILE__, __LINE__, #c); \
    } while (0)

Config g_cfg;
std::vector<std::string> g_did;  // everything asked of the stand-ins, in order
bool Did(const std::string& what) { return std::find(g_did.begin(), g_did.end(), what) != g_did.end(); }
}  // namespace

namespace goose {
Config& Cfg() { return g_cfg; }
namespace game {
bool ChatReadable() { return true; }
void PrintChat(const std::string& m) { g_did.push_back("print " + chat::StripColors(m)); }
void SendChat(const std::string& m) { g_did.push_back("send " + m); }
}  // namespace game
namespace notify {
void Push(Kind, const std::string& title, const std::string& body, unsigned) { g_did.push_back("notify " + title + "|" + body); }
}  // namespace notify
namespace log {
void Write(const char*, ...) {}
}  // namespace log
namespace lookup {
void Invite(const std::string& from, const std::string&) { g_did.push_back("invite " + from); }
void Mention(const std::string& from) { g_did.push_back("mention " + from); }
void Card(const std::string& name) { g_did.push_back("card " + name); }
}  // namespace lookup
namespace encounters {
void Record(const std::vector<stats::LobbyPlayer>& p, const std::string& server, const std::string&, GameMode) {
    g_did.push_back("met " + std::to_string(p.size()) + " on " + server);
}
}  // namespace encounters
namespace stats {
void Request(const std::string&, Priority) {}
void SetLobby(const std::vector<LobbyPlayer>& p) { g_did.push_back("lobby " + std::to_string(p.size())); }
void LeaveLobby() { g_did.push_back("leave"); }
std::vector<PlayerStats> Snapshot(const std::vector<std::string>& names) {
    std::vector<PlayerStats> out;
    for (const auto& n : names) {
        PlayerStats s;
        s.name = n;
        s.state = State::Ok;
        out.push_back(s);
    }
    return out;
}
}  // namespace stats
namespace session {
std::string Self() { return "Goose"; }
void Refresh() {}
void GameStarted() { g_did.push_back("started"); }
void LeftServer() {}
void DoesNotCount() { g_did.push_back("doesn't count"); }
void StartClock(GameMode) { g_did.push_back("clock"); }
void StopClock() { g_did.push_back("stop"); }
void Count(Event e) {
    static const char* const kNames[] = {"final", "final death", "bed", "bed lost"};
    g_did.push_back(std::string("count ") + kNames[(int)e]);
}
}  // namespace session
}  // namespace goose

namespace {
int g_tick = 1;
void Say(const std::string& line) {
    chat::OnMessage(line, ++g_tick);
    chat::EndBatch();
}
// Whether `what` happens within ms, with the per-frame work running.
bool Within(const std::string& what, int ms) {
    const auto end = GetTickCount64() + ms;
    do {
        autoplay::Tick();
        if (Did(what)) return true;
        Sleep(10);
    } while (GetTickCount64() < end);
    return false;
}
void Go(const std::string& server, Place p, const std::string& id, GameMode m = GameMode::Bedwars, int duel = 0, bool teams = false) {
    Say("Sending you to " + server + "!");
    chat::SetPlace(p, id, m, duel, teams);
    g_did.clear();
}
const std::string kStart = "                Protect your bed and destroy the enemy beds.";
const std::string kKiller = "            1st Killer - [VIP] Bob - 7";

void HubTests() {
    // A Housing owner's message isn't a game starting.
    Go("mini0H", Place::Hub, "m0H");
    Say(kStart);
    Say("Bob was killed by Goose. FINAL KILL!");
    CHECK(g_did.empty());
    // One odd sidebar in the middle of a game doesn't wipe it; two in a row mean you left.
    Go("mini0G", Place::Game, "m0G");
    chat::SetPlace(Place::Game, "m0G");
    chat::SetPlayersFromTab({{"Bob", ""}, {"Goose", ""}});
    Say("Bob was killed by Goose. FINAL KILL!");
    CHECK(chat::Tally().finals == 1);
    chat::SetPlace(Place::Hub, "m0G");
    CHECK(chat::CurrentPlace() == Place::Game);
    chat::SetPlace(Place::Game, "m0G");
    chat::SetPlace(Place::Hub, "");
    CHECK(chat::Tally().finals == 1 && chat::LifeOf("Bob").out);
    chat::SetPlace(Place::Hub, "");
    CHECK(chat::CurrentPlace() == Place::Hub && chat::Tally().finals == 0);
}

void CountTests() {
    Go("mini1A", Place::Game, "m1A");
    auto counts = [](const char* line) {
        g_did.clear();
        Say(line);
        return g_did.empty() ? std::string() : g_did[0];
    };
    CHECK(counts("Goose's heart was pierced by Bob. FINAL KILL!") == "count final death");
    CHECK(counts("Goose was killed by Bob. FINAL KILL!") == "count final death");
    CHECK(counts("Bob's heart was pierced by Goose. FINAL KILL!") == "count final");
    CHECK(counts("Bob was Goose's final #1,204. FINAL KILL!") == "count final");
    CHECK(counts("Goose2 was killed by Bob. FINAL KILL!") == "");
    CHECK(counts("[VIP] Bob: Goose was killed by Bob. FINAL KILL!") == "");
    CHECK(counts("BED DESTRUCTION > Red Bed was iced by Goose!") == "count bed");
}

void FollowTests() {
    g_cfg = {};
    Go("mini1D", Place::Pregame, "m1D");
    chat::SetPlace(Place::Game, "m1D");
    const std::vector<stats::LobbyPlayer> all = {{"Goose", "1"}, {"Bob", "2"}, {"Al", "3"}};
    chat::SetPlayersFromTab(all);
    Say(kStart);
    CHECK(Did("clock"));
    Say("Bob was killed by Goose.");
    Say("Al was killed by Goose. FINAL KILL!");
    Say("[VIP] Bob: Bob was killed by Goose.");
    CHECK(chat::Tally().kills == 1 && chat::Tally().finals == 1);
    CHECK(chat::LifeOf("Bob").respawnIn > 3 && !chat::LifeOf("Bob").out && chat::LifeOf("Al").out);
    g_did.clear();
    Say("BED DESTRUCTION > Red Bed was iced by Al!");
    CHECK(Did("notify Red bed destroyed|Was iced by Al!"));
    Say("All beds have been destroyed!");
    CHECK(Did("notify All beds destroyed|Nobody respawns from here on"));
    CHECK(!chat::TakeMilkWoreOff());
    Say("Your Magic Milk wore off!");
    CHECK(chat::TakeMilkWoreOff() && !chat::TakeMilkWoreOff());
    Say("[MVP+] Bob joined the party.");
    CHECK(chat::InParty("Bob"));

    // The size of the game is known from the pregame lobby, and only used when asked for.
    Go("mini1E", Place::Pregame, "m1E");
    CHECK(chat::Tally().kills == 0 && !chat::LifeOf("Al").out);
    chat::SetPlace(Place::Pregame, "m1E", GameMode::Bedwars, 0, true, 2);
    chat::SetPlace(Place::Game, "m1E");
    CHECK(chat::NowPlaying().bedwars == 0);
    g_cfg.bedwarsModeStats = true;
    CHECK(chat::NowPlaying().bedwars == 2);
    CHECK(!Did("doesn't count"));
    Go("mini1F", Place::Pregame, "m1F");
    CHECK(chat::NowPlaying().bedwars == 0);
    chat::SetPlace(Place::Pregame, "m1F", GameMode::Bedwars, 0, true, 0, false);
    CHECK(Did("doesn't count"));
}

void ChatCardTests() {
    g_cfg = {};
    Go("lobby9", Place::Hub, "L9");
    Say("[VIP] Bob: hey goose");
    CHECK(!Did("mention Bob"));  // off
    g_cfg.mentionStats = true;
    Say("[VIP] Bob: gooseling is not a name I know");
    Say("Goose: goose here");
    CHECK(g_did.empty());
    Say("[VIP] Bob: hey goose!");
    Say("[VIP] Bob: goose?");
    CHECK(std::count(g_did.begin(), g_did.end(), "mention Bob") == 1);
    Go("mini9A", Place::Pregame, "m9A");
    Say("Cat: goose");
    CHECK(!Did("mention Cat"));  // scrambled names

    const std::vector<stats::LobbyPlayer> two = {{"Goose", "1"}, {"Rival", "2"}};
    auto duel = [&](const std::string& id) {
        Go("mini" + id, Place::Pregame, "m" + id, GameMode::Duels, 1);
        chat::SetPlace(Place::Game, "m" + id, GameMode::Duels, 1);
        chat::SetPlayersFromTab(two);
        chat::SetPlayersFromTab({two[0], two[1]});
    };
    duel("9B");
    CHECK(!Did("card Rival"));  // off
    g_cfg.duelCard = true;
    duel("9C");
    duel("9C");
    CHECK(!Did("card Goose"));
    duel("9D");
    CHECK(std::count(g_did.begin(), g_did.end(), "card Rival") == 1);
}

void TrapAlertTests() {
    Go("mini1B", Place::Game, "m1B");
    Say("[VIP] Bob: Alarm Trap was set off!");
    CHECK(g_did.empty());
    Say("Red Bed: Reveal trap set off by Bob from Blue team!");
    CHECK(g_did.size() == 1 && g_did[0].find("Reveal Trap") != std::string::npos && g_did[0].find("by Bob from Blue team") != std::string::npos);
    chat::OnTitle("TRAP TRIGGERED!", "Your Blindness Trap has been set off!");  // the same moment's title
    CHECK(g_did.size() == 1);
}

void LobbyFollowsYou() {
    const std::vector<stats::LobbyPlayer> two = {{"A", "1"}, {"B", "2"}};
    Go("mini2A", Place::Pregame, "m2A");
    chat::SetPlace(Place::Game, "m2A");
    chat::SetPlayersFromTab(two);
    CHECK(chat::Players().size() == 2 && chat::CurrentGameKey() == "mini2A");

    // B dies: gone from the tab list for a while, still in the game.
    for (int i = 0; i < 5; ++i) chat::SetPlayersFromTab(two);
    chat::SetPlayersFromTab({two[0]});
    CHECK(chat::Players().size() == 2 && chat::Away("B") && !chat::Away("A"));
    chat::SetPlayersFromTab(two);
    CHECK(!chat::Away("B"));
    // A name that was only there for a moment (scrambled at the start) doesn't stay.
    chat::SetPlayersFromTab({two[0], two[1], {"x81hs9s", ""}});
    CHECK(chat::Players().size() == 3);
    chat::SetPlayersFromTab(two);
    CHECK(chat::Players().size() == 2);

    // The sidebar goes for a moment, or is caught half written: nothing changes.
    chat::SetPlace(Place::Unknown, "");
    chat::SetPlace(Place::Game, "m2");
    chat::SetPlace(Place::Game, "m2A");
    CHECK(chat::Players().size() == 2 && chat::GameHere());

    // Another server without a word in chat: the old lobby goes, and the new game isn't saved under its name.
    chat::SetPlace(Place::Pregame, "m77B");
    chat::SetPlace(Place::Pregame, "m77B");
    CHECK(chat::Players().empty() && chat::CurrentGameKey() == "m77B" && !chat::GameHere());

    // Disconnected: no sidebar at all.
    chat::SetPlace(Place::Game, "m77B");
    chat::SetPlayersFromTab(two);
    chat::SetPlace(Place::Unknown, "");
    CHECK(chat::Players().size() == 2);
    Sleep(5100);
    chat::SetPlace(Place::Unknown, "");
    CHECK(chat::Players().empty() && chat::CurrentGameKey().empty());

    // Moving normally, the old sidebar still shows for a moment.
    chat::SetPlace(Place::Game, "m77B");
    CHECK(chat::CurrentGameKey() == "m77B");
    Say("Sending you to mini3C!");
    chat::SetPlace(Place::Game, "m77B");
    chat::SetPlace(Place::Game, "m77B");
    chat::SetPlayersFromTab(two);  // so does the old tab list
    CHECK(chat::CurrentGameKey() == "mini3C" && !chat::GameHere() && chat::Players().empty());
    chat::SetPlace(Place::Pregame, "m3C");
    CHECK(chat::Players().empty());
    chat::SetPlace(Place::Game, "m3C");
    CHECK(chat::CurrentGameKey() == "mini3C" && chat::GameHere());

    // Out of the game, by way of a moment without a sidebar.
    chat::SetPlayersFromTab(two);
    chat::SetPlace(Place::Unknown, "");
    chat::SetPlace(Place::Hub, "");
    CHECK(chat::Players().empty());
}

void PartyTests() {
    Go("mini4A", Place::Pregame, "m4A");
    auto three = [] {
        ++g_tick;
        chat::OnMessage("aaa has joined (5/8)!", g_tick);
        chat::OnMessage("bbb has joined (6/8)!", g_tick);
        chat::OnMessage("ccc has joined (7/8)!", g_tick);
        chat::EndBatch();
    };
    chat::SetStalled(true);  // loading: they piled up
    three();
    CHECK(g_did.empty() && chat::Parties().empty());
    chat::SetStalled(false);
    three();
    CHECK(Did("print Party of 3 joined (7/8)") && chat::Parties().size() == 1);
}

void GreetingTests() {
    g_cfg = {};
    g_cfg.autoGG = g_cfg.autoGL = true;
    // Typed by someone, in a hub.
    Go("lobby5", Place::Hub, "L5");
    Say("[MVP+] Bob: Protect your bed and destroy the enemy beds.");
    CHECK(g_did.empty());
    CHECK(!Within("send /ac glhf", 1300));

    // Bed Wars: everyone hears you in Solo, only a shout reaches them with teams.
    Go("mini5A", Place::Pregame, "m5A");
    chat::SetPlace(Place::Game, "m5A");
    Say(kStart);
    CHECK(Did("started") && Within("send /ac glhf", 1300));
    Go("mini5B", Place::Pregame, "m5B", GameMode::Bedwars, 0, true);
    chat::SetPlace(Place::Game, "m5B");
    Say(kStart);
    CHECK(Within("send /shout glhf", 1300));
    Say(kKiller);
    CHECK(Within("send /ac gg", 1300));

    // SkyWars and Duels start without a line of their own.
    Go("mini5C", Place::Pregame, "m5C", GameMode::SkyWars);
    chat::SetPlace(Place::Game, "m5C", GameMode::SkyWars);
    CHECK(Within("send /ac glhf", 1300));
    Go("mini5D", Place::Pregame, "m5D", GameMode::Duels, 1);
    chat::SetPlace(Place::Game, "m5D", GameMode::Duels, 1);
    CHECK(Within("send /ac glhf", 1300) && !Did("send /ac gg"));
    Say("                            Bridge Duel - 05:31");
    Say("             WINNER! Goose   Bob");
    CHECK(Within("send /ac gg", 1300));
    CHECK(std::count(g_did.begin(), g_did.end(), "send /ac gg") == 1);
    // Straight from one game to the next, with the old sidebar read once more in between.
    Say("Sending you to mini5F!");
    chat::SetPlace(Place::Game, "m5D", GameMode::Duels, 1);
    chat::SetPlace(Place::Pregame, "m5F", GameMode::SkyWars);
    g_did.clear();
    chat::SetPlace(Place::Game, "m5F", GameMode::SkyWars);
    CHECK(Within("send /ac glhf", 1300));
    // Back in a game that was already going: not the start.
    Go("mini5E", Place::Game, "m5E", GameMode::SkyWars);
    CHECK(!Within("send /ac glhf", 1300));
}

void RequeueTests() {
    g_cfg = {};
    g_cfg.autoRequeue = true;
    g_cfg.requeueDelay = 0.2f;
    Go("mini6A", Place::Game, "m6A");
    CHECK(Within("send /locraw", 3000));
    CHECK(autoplay::OnLocraw(R"({"server":"mini6A","gametype":"BEDWARS","mode":"BEDWARS_EIGHT_ONE"})"));
    Say(kKiller);
    CHECK(Within("send /play bedwars_eight_one", 600));
    // A game Gooseify doesn't cover ends: its sidebar reads as a hub.
    Go("mini6B", Place::Hub, "m6B");
    Say(kKiller);
    CHECK(!Within("send /play bedwars_eight_one", 600));
    // The same, with the Bed Wars game's sidebar read once more after leaving it.
    Go("mini6E", Place::Game, "m6E");
    Say("Sending you to mini6F!");
    g_did.clear();
    chat::SetPlace(Place::Game, "m6E");
    CHECK(!Within("send /locraw", 2500));  // the server you left would answer
    chat::SetPlace(Place::Hub, "m6F");
    Say(kKiller);
    CHECK(!Within("send /play bedwars_eight_one", 600));
    // A Bed Wars game whose mode never came back mustn't send you to the last one's.
    Go("mini6C", Place::Game, "m6C");
    Say(kKiller);
    CHECK(Within("print Can't requeue: the mode isn't known yet.", 600) && !Did("send /play bedwars_eight_one"));
}

void GeneratorTests() {
    using game::Generator;
    CHECK(game::SpawnInterval(false, "II", false) == 50 && game::SpawnInterval(false, "II", true) == 40);
    CHECK(game::SpawnInterval(true, "III", true) == 12);
    auto away = [](game::GeneratorClock& c, int tier, bool four, unsigned long long now) {
        Generator g;
        c.Update(g, tier, four, now);
        return g;
    };
    auto beside = [](game::GeneratorClock& c, int seconds, const char* tier, bool four, unsigned long long now) {
        Generator g;
        g.count = 1;
        g.seconds = seconds;
        g.tier = tier;
        c.Update(g, 0, four, now);
        CHECK(g.seconds == seconds && !g.estimated);
    };
    game::GeneratorClock emerald(false);
    CHECK(away(emerald, 1, true, 1000).seconds == -1);  // never seen
    beside(emerald, 10, "I", true, 1000);
    CHECK(away(emerald, 1, true, 5000).seconds == 6 && away(emerald, 1, true, 5000).estimated);
    CHECK(away(emerald, 1, true, 16'000).seconds == 50);  // 55 s apart with four teams
    // Tier II while you're away: the emerald on its way still comes, then every 40 s.
    const auto up = away(emerald, 2, true, 56'000);
    CHECK(up.tier == "II" && up.seconds == 10);
    CHECK(away(emerald, 2, true, 71'000).seconds == 35);
    game::GeneratorClock eight(false);
    beside(eight, 10, "I", false, 1000);
    CHECK(away(eight, 1, false, 16'000).seconds == 60);
    // An interval that isn't one of the known ones is learned.
    game::GeneratorClock odd(true);
    beside(odd, 1, "I", false, 1000);
    beside(odd, 44, "I", false, 2000);
    CHECK(away(odd, 1, false, 47'000).seconds == 44);
}
}  // namespace

// Reading latest.log only: no sidebar ever says where you are. Runs first, before any test shows one.
void LogOnlyTests() {
    Say("Sending you to mini9Z!");
    Say("ONLINE: Ann, Ben");
    chat::KeepStatsFresh();
    CHECK(Did("met 2 on mini9Z"));
    Say("Sending you to lobby3!");
    Say("ONLINE: Ann, Ben");
    g_did.clear();
    Sleep(1100);
    chat::KeepStatsFresh();
    CHECK(std::none_of(g_did.begin(), g_did.end(), [](const std::string& d) { return d.rfind("met ", 0) == 0; }));
}

int main() {
    LogOnlyTests();
    HubTests();
    CountTests();
    TrapAlertTests();
    FollowTests();
    ChatCardTests();
    LobbyFollowsYou();
    PartyTests();
    GreetingTests();
    RequeueTests();
    GeneratorTests();
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed != 0;
}
