// Unit tests for Gooseify's pure functions: reading Hypixel's text, stats maths, and each blacklist
// service's reply format. No test framework: CHECK records failures and main returns non-zero.
// Built by CMake as gooseify_tests and run with ctest.
#include <chrono>
#include <cstdio>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "render/menu_key.h"
#include "util/text.h"
#include "game/live_game.h"
#include "game/parse.h"
#include "game/party.h"
#include "stats/hypixel.h"
#include "stats/quests.h"
#include "stats/session_base.h"
#include "stats/session_counts.h"
#include "stats/tag_parse.h"
#include "ui/overlay_gate.h"
#include "../launcher/auto_inject.h"
#include "../launcher/title.h"
#include "net/updates.h"
#include "ui/contrast.h"
#include "ui/place.h"
#include "ui/rows.h"
#include "ui/search.h"
#include "util/frame_log.h"
#include "util/frame_test.h"
#include "util/report.h"

namespace {
int g_checks = 0, g_failures = 0;

#define CHECK(cond)                                                                \
    do {                                                                           \
        ++g_checks;                                                                \
        if (!(cond)) {                                                             \
            ++g_failures;                                                          \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);           \
        }                                                                          \
    } while (0)

#define CHECK_EQ(a, b)                                                             \
    do {                                                                           \
        ++g_checks;                                                                \
        const auto va = (a);                                                       \
        const auto vb = (b);                                                       \
        if (!(va == vb)) {                                                         \
            ++g_failures;                                                          \
            std::printf("FAIL %s:%d: %s == %s\n", __FILE__, __LINE__, #a, #b);    \
        }                                                                          \
    } while (0)

using namespace goose;
using nlohmann::json;
const std::string S = "\xC2\xA7";  // the section sign

void StripColorsTests() {
    CHECK_EQ(chat::StripColors(S + "6[Gooseify] " + S + "rhello"), std::string("[Gooseify] hello"));
    CHECK_EQ(chat::StripColors("no codes"), std::string("no codes"));
    CHECK_EQ(chat::StripColors(S), S);  // a sign with no code after it stays
}

void ChatSenderTests() {
    CHECK_EQ(chat::ChatSender("[150\xE2\x9C\xAB] [MVP+] Notch: gg"), std::string("Notch"));
    CHECK_EQ(chat::ChatSender("Party > [VIP] Some_Guy: hi"), std::string("Some_Guy"));
    CHECK_EQ(chat::ChatSender("Guild > Player1 [TAG]: hello"), std::string("Player1"));
    CHECK_EQ(chat::ChatSender("From [MVP+] Friend: yo"), std::string("Friend"));
    CHECK_EQ(chat::ChatSender("Plain: no rank"), std::string("Plain"));
    CHECK_EQ(chat::ChatSender("ONLINE: a, b, c"), std::string());          // /who
    CHECK_EQ(chat::ChatSender("[NPC] Bed Wars: welcome"), std::string());  // NPC
    CHECK_EQ(chat::ChatSender("Someone has joined (3/8)!"), std::string());
    CHECK_EQ(chat::ChatSender("Protect your bed and destroy the enemy beds."), std::string());
    for (const char* line : {"Winner: Red", "Winners: Bob, Al", "Kills: 3", "Leader: [MVP+] X", "Discord: https://x", "Team: hi"})
        CHECK_EQ(chat::ChatSender(line), std::string());
    CHECK_EQ(chat::ChatSender("TEAM > [RED] [VIP] Bob: hi"), std::string("Bob"));
    CHECK_EQ(chat::ChatSender("[SHOUT] [RED] [MVP+] Dog: hi"), std::string("Dog"));
    // A server line isn't something a player typed.
    CHECK(chat::ServerLine("Red Bed: Reveal trap set off by Bob from Blue team!"));
    CHECK(!chat::ServerLine("[RED] Bed: Reveal trap set off by Bob"));
    CHECK(chat::DuelEnded("                 Sumo Duel - 00:27"));
    CHECK(!chat::DuelEnded("[MVP+] Bob: WINNER!"));
    CHECK_EQ(chat::ShortServer("mini12A"), std::string("m12A"));
    // latest.log in Windows' own code page, and in UTF-8.
    CHECK_EQ(chat::StripColors(chat::FromLog("\xA7" "bHi")), std::string("Hi"));
    CHECK_EQ(chat::FromLog("\xC2\xA7" "bH\xC3\xA9"), std::string("\xC2\xA7" "bH\xC3\xA9"));
}

void PartyInviteTests() {
    using chat::ReadPartyInvite;
    const std::string dashes(53, '-'), more = "\nYou have 60 seconds to accept. Click here to join!\n" + dashes;
    const auto own = ReadPartyInvite(dashes + "\n[MVP+] Larkspur_ has invited you to join their party!" + more);
    CHECK(own && own->from == "Larkspur_" && own->leader.empty());
    const auto other = ReadPartyInvite(dashes + "\nEmberVale has invited you to join [VIP] Mossbank's party!" + more);
    CHECK(other && other->from == "EmberVale" && other->leader == "Mossbank");
    CHECK(!ReadPartyInvite("[MVP+] Troll: Larkspur_ has invited you to join their party!"));  // someone saying it
    CHECK(!ReadPartyInvite("[MVP+] Larkspur_ has invited Mossbank to the party! They have 60 seconds to accept."));
    CHECK(!ReadPartyInvite(""));
}

void LookupCommandTests() {
    using chat::LookupCommand;
    CHECK_EQ(LookupCommand("/gs Larkspur_").value_or("-"), std::string("Larkspur_"));
    CHECK_EQ(LookupCommand(" /GS   Larkspur_  ").value_or("-"), std::string("Larkspur_"));
    CHECK_EQ(LookupCommand("/gs").value_or("-"), std::string());
    CHECK_EQ(LookupCommand("/gs two names").value_or("-"), std::string());
    CHECK_EQ(LookupCommand("/gs seventeen_letters").value_or("-"), std::string());
    CHECK(!LookupCommand("/gsmith Larkspur_"));  // the server's
    CHECK(!LookupCommand("gg /gs Larkspur_"));
    CHECK(!LookupCommand(""));
}

void SidebarTests() {
    using chat::Place, chat::ReadSidebar;
    CHECK(ReadSidebar({}).place == Place::Unknown);
    const auto pregame = ReadSidebar({"12/21/26 m181CJ", "Map: Lighthouse", "Players: 3/8", "Waiting..."});
    CHECK(pregame.place == Place::Pregame);
    CHECK_EQ(pregame.serverId, std::string("m181CJ"));
    CHECK(ReadSidebar({"12/21/26 m181CJ", "R Red: 12", "B Blue: 9", "Kills: 0"}).place == Place::Game);
    const auto hub = ReadSidebar({"Rank: VIP", "Level: 120", "Lobby: 3"});
    CHECK(hub.place == Place::Hub);
    CHECK(hub.mode == stats::GameMode::Bedwars);
    CHECK_EQ(hub.serverId, std::string());
}

void BedwarsSidebarTests() {
    using chat::Place, chat::ReadSidebar;
    const auto text = [](std::vector<std::string> lines) {
        for (auto& l : lines) l = chat::SidebarText(l);
        return lines;
    };
    const auto s = ReadSidebar(text({"\xC2\xA7" "712/21/26 m1A", "Emerald II in 1:22", "\xC2\xA7" "cR \xC2\xA7" "fRed: \xC2\xA7" "a\xE2\x9C\x93 YOU", "B Blue: 1", "G Green: \xE2\x9C\x97", "Kills: 0"}), "BED WARS");
    CHECK(s.place == Place::Game && s.beds.size() == 3);
    if (s.beds.size() == 3) {
        CHECK(s.beds[0].letter == 'R' && s.beds[0].bed && s.beds[0].yours);
        CHECK(s.beds[1].letter == 'B' && !s.beds[1].bed && s.beds[1].left == 1 && !s.beds[1].yours);
        CHECK(s.beds[2].letter == 'G' && !s.beds[2].bed && s.beds[2].left == 0);
    }
    CHECK_EQ(s.event, std::string("Emerald II"));
    CHECK_EQ(s.eventIn, 82);
    CHECK_EQ(s.gameTime, 720 - 82);
    CHECK_EQ(ReadSidebar({"Bed Gone in 6:00", "R Red: +"}, "BED WARS").gameTime, 1440);
    CHECK_EQ(ReadSidebar({"Diamond III in 9:00", "R Red: +"}, "BED WARS").gameTime, -1);  // a timetable of its own
    CHECK(!s.dream && !s.privateGame);

    const auto lobby = [](const char* mode) { return ReadSidebar({"12/21/26 m1A", "Map: X", "Players: 3/16", std::string("Mode: ") + mode}, "BED WARS"); };
    CHECK_EQ(lobby("Doubles").bedwars, 2);
    CHECK_EQ(lobby("3v3v3v3").bedwars, 3);
    CHECK(!lobby("4v4").dream && lobby("4v4").bedwars == 5);
    CHECK(lobby("Rush Doubles").dream && !lobby("Rush Doubles").bedwars);
    CHECK(ReadSidebar({"12/21/26 m1A [P]", "R Red: +"}, "BED WARS").privateGame);
}

void LiveGameTests() {
    chat::LiveGame g;
    auto player = [](const std::string& n) { return n == "Me" || n == "Bob" || n == "Al"; };
    auto say = [&](const char* line, unsigned long long at = 1000) { g.OnLine(line, player, "Me", at); };
    say("Bob was killed by Me.");
    CHECK_EQ(g.Yours().kills, 1);
    CHECK_EQ(g.RespawnIn("Bob", 1000), 5);
    CHECK_EQ(g.RespawnIn("Bob", 3500), 3);
    CHECK_EQ(g.RespawnIn("Bob", 6000), 0);
    say("Al fell into the void.");
    CHECK(g.RespawnIn("Al", 1000) == 5 && g.Yours().kills == 1);
    say("Bob's heart was broken by Me. FINAL KILL!", 2000);
    CHECK(g.Yours().finals == 1 && g.Yours().kills == 1 && g.Out("Bob") && !g.RespawnIn("Bob", 2000));
    say("Me was killed by Al.");
    CHECK(g.Yours().kills == 1 && g.RespawnIn("Me", 1000) == 5);
    say("BED DESTRUCTION > Red Bed was iced by Me!");
    say("BED DESTRUCTION > Your Bed was iced by Al!");
    CHECK_EQ(g.Yours().beds, 1);
    const auto before = g.Yours();
    for (const char* other : {"Al disconnected.", "Al reconnected.", "Al purchased Sharpened Swords", "Al was removed from your party because they disconnected.", "Stranger was killed by Me.", "Me2 was killed by Al."}) say(other, 90'000);
    CHECK(g.Yours() == before && !g.RespawnIn("Al", 90'000) && !g.RespawnIn("Me2", 90'000));
    g.Clear();
    CHECK(!g.Out("Bob") && g.Yours() == chat::LiveGame::Tally{});
}

void PartyListTests() {
    chat::PartyList p;
    auto say = [&](const char* line) { p.OnLine(line, "Me"); };
    say("[MVP+] Al joined the party.");
    CHECK(p.Has("Al") && p.Size() == 1);
    say("[VIP] Bob: Cat joined the party.");  // someone typing it
    CHECK(!p.Has("Cat"));
    say("[MVP+] Al has left the party.");
    CHECK_EQ(p.Size(), (size_t)0);
    say("You have joined [MVP++] Al's party!");
    say("You'll be partying with: Bob, [VIP] Cat");
    CHECK(p.Has("Al") && p.Has("Bob") && p.Has("Cat") && p.Size() == 3);
    say("The party was transferred to Bob because [MVP++] Al left");
    CHECK(!p.Has("Al") && p.Size() == 2);
    say("Party Members (3)\n\nParty Leader: [MVP+] Dee \xE2\x97\x8F\nParty Members: Me \xE2\x97\x8F [VIP] Eve \xE2\x97\x8F");
    CHECK(p.Has("Dee") && p.Has("Eve") && !p.Has("Bob") && !p.Has("Me") && p.Size() == 2);
    say("Party > [MVP+] Fay: hi");
    CHECK(p.Has("Fay"));
    say("You left the party.");
    CHECK_EQ(p.Size(), (size_t)0);
    say("Al joined the party.");
    say("[MVP+] Al has disbanded the party!");
    CHECK_EQ(p.Size(), (size_t)0);
    say("Al joined the party.");
    p.OnLine("hello", "Alt");  // another account
    CHECK_EQ(p.Size(), (size_t)0);
}

void BedwarsModeTests() {
    const auto j = nlohmann::json::parse(R"({"Bedwars": {"final_kills_bedwars": 100, "eight_two_final_kills_bedwars": 30, "eight_two_final_deaths_bedwars": 10,
        "eight_two_wins_bedwars": 8, "eight_two_losses_bedwars": 4, "eight_two_winstreak": 3, "four_four_beds_lost_bedwars": "x"}})");
    const auto s = stats::ReadBedwarsModes(j);
    CHECK(s[2].Fkdr() == 3 && s[2].Wlr() == 2 && s[2].winstreak == 3 && s[1].winstreak == -1 && s[4].bedsLost == 0);
    CHECK(stats::BedwarsFromJson(stats::ToJson(s)) == s);
    stats::PlayerStats p;
    p.finals = 100, p.finalDeaths = 50, p.modes = s;
    stats::Playing now;
    CHECK_EQ(p.Ratio(now), 2.0);
    now.bedwars = 2;
    CHECK_EQ(p.Ratio(now), 3.0);
    CHECK_EQ(stats::Title(now), std::string("Bed Wars Doubles"));
    CHECK(stats::BedwarsModeFrom("BEDWARS_EIGHT_ONE") == 1 && stats::BedwarsModeFrom("BEDWARS_EIGHT_TWO_RUSH") == 0);
}

void TeamRosterTests() {
    chat::TeamRoster r;
    CHECK(r.IsPlayer("5gi0959085", 0, "Me"));  // no teams yet: anyone may be a player
    CHECK(!r.Known());
    r.See("5gi0959085", 0);
    r.See("Rival", 'R');
    CHECK(r.Known());
    CHECK(!r.IsPlayer("5gi0959085", 0, "Me"));  // a shop NPC
    CHECK(r.IsPlayer("Late", 'B', "Me"));
    CHECK(r.IsPlayer("Rival", 0, "Me"));  // eliminated, watching
    CHECK(r.IsPlayer("Me", 0, "Me"));
    r.Clear();
    CHECK(r.IsPlayer("vs08r6jxn4", 0, "Me"));
}

void SidebarTitleTests() {
    using chat::Place, chat::ReadSidebar, stats::GameMode;
    const std::vector<std::string> pregame = {"12/21/26 m181CJ", "Map: Lighthouse", "Players: 3/8"}, game = {"R Red: 12", "B Blue: 9"};
    CHECK(ReadSidebar(pregame, "BED WARS").place == Place::Pregame);
    CHECK(ReadSidebar(game, "BED WARS").place == Place::Game);
    CHECK(ReadSidebar(game, "BED WARS").mode == GameMode::Bedwars);
    CHECK(ReadSidebar(pregame, "MURDER MYSTERY").place == Place::Hub);  // a game Gooseify doesn't cover
    // Its modes can be named like a duel's.
    const auto classic = ReadSidebar({"12/21/26 m1A", "Map: Tomb", "Players: 3/16", "Mode: Classic"}, "MURDER MYSTERY");
    CHECK(classic.place == Place::Hub && classic.mode != GameMode::Duels);
    CHECK(ReadSidebar({"Map: X", "Players: 3/16", "Mode: Capture the Flag"}, "WARLORDS").mode != GameMode::Duels);
    // The generators' tiers, from the next event.
    const auto later = ReadSidebar({"Emerald III in 2:10", "R Red: 1", "B Blue: 1", "G Green: 1", "Y Yellow: 1"}, "BED WARS");
    CHECK(later.diamondTier == 3 && later.emeraldTier == 2 && later.teams == 4);
    CHECK(ReadSidebar({"Diamond II in 5:59", "R Red: 1"}, "BED WARS").diamondTier == 1);
    CHECK(!ReadSidebar({"Map: X", "Players: 3/8", "Mode: Solo"}, "BED WARS").teamMode);
    CHECK(ReadSidebar({"Map: X", "Players: 3/16", "Mode: Doubles"}, "BED WARS").teamMode);
    // Hypixel in German.
    CHECK(ReadSidebar({"21/12/26 m1A", "R Rot: ", "B Blau: ", "G Grn: "}, "BED WARS").foreign);
    CHECK(!ReadSidebar({"12/21/26 L4C", "Level: 120", "Progress: 900/5k", "Tickets: 12/75"}, "BED WARS").foreign);
    CHECK_EQ(ReadSidebar(pregame, "MURDER MYSTERY").serverId, std::string("m181CJ"));
    CHECK(chat::PrivateChat("Party > [VIP] Some_Guy: hi"));
    CHECK(!chat::PrivateChat("[MVP+] Notch: From here"));

    // SkyWars: lobby, waiting, playing.
    const auto lobby = ReadSidebar({"12/21/26 L4C", "Your Level: 12", "Total Kills: 90", "Coins: 5,120"}, "SKYWARS");
    CHECK(lobby.mode == GameMode::SkyWars && lobby.place == Place::Hub);
    CHECK(ReadSidebar({"12/21/26 m12A", "Players: 3/12", "Waiting...", "Map: Tundra", "Mode: Normal"}, "SKYWARS").place == Place::Pregame);
    const auto sky = ReadSidebar({"12/21/26 m12A", "Next Event:", "Refill 2:41", "Players left: 9", "Kills: 1", "Map: Tundra", "Mode: Insane"}, "SKYWARS");
    CHECK(sky.mode == GameMode::SkyWars && sky.place == Place::Game && sky.duel == 0);

    // Duels: the title is DUELS or the type's own, and a line names the mode.
    const std::vector<std::string> fight = {"12/21/26 m9Z", "Time Left: 06:12", "Opponent:", "Rival 20", "Mode: Sumo Duel", "Overall Winstreak: 2"};
    for (const char* title : {"DUELS", "SUMO", ""}) {
        const auto d = ReadSidebar(fight, title);
        CHECK(d.mode == GameMode::Duels && d.place == Place::Game);
        CHECK_EQ(std::string(stats::DuelName(d.duel)), std::string("Sumo"));
    }
    const auto waiting = ReadSidebar({"12/21/26 m9Z", "Map: Aquatica", "Players: 1/2", "Mode: Bridge Doubles"}, "BRIDGE");
    CHECK(waiting.mode == GameMode::Duels && waiting.place == Place::Pregame);
    CHECK_EQ(std::string(stats::DuelName(waiting.duel)), std::string("Bridge"));
    CHECK(ReadSidebar({"12/21/26 L2A", "Tokens: 10"}, "DUELS").place == Place::Hub);
    // A SkyWars or Bed Wars duel is a duel; those games' own modes aren't.
    CHECK(ReadSidebar({"Mode: SkyWars Duel", "Players left: 2"}, "SKYWARS").mode == GameMode::Duels);
    CHECK(ReadSidebar({"R Red: 1", "B Blue: 1", "Mode: Bed Wars Duel"}, "BED WARS DUEL").mode == GameMode::Duels);
    CHECK(ReadSidebar({"Players left: 9", "Mode: Doubles"}, "SKYWARS").mode == GameMode::SkyWars);
}

void DuelTypeTests() {
    auto type = [](const char* text) { return std::string(stats::DuelId(stats::DuelTypeFrom(text))); };
    CHECK_EQ(type("DUELS_SW_DUEL"), std::string("skywars"));
    CHECK_EQ(type("DUELS_MW_DOUBLES"), std::string("megawalls"));
    CHECK_EQ(type("DUELS_POTION_DUEL"), std::string("nodebuff"));
    CHECK_EQ(type("DUELS_CAPTURE_THREES"), std::string("bridge"));
    CHECK_EQ(type("BEDWARS_TWO_ONE_DUELS_RUSH"), std::string("bedwars"));
    CHECK_EQ(type("OP Doubles"), std::string("op"));
    CHECK_EQ(type("Bow Spleef Duel"), std::string("spleef"));
    CHECK_EQ(type("Bow Duel"), std::string("bow"));
    CHECK_EQ(type("Stop the Elbow"), std::string("overall"));  // whole words only
    CHECK_EQ(type("Insane"), std::string("overall"));
}

void TitleTests() {
    const int classic = stats::DuelTypeFrom("classic"), bridge = stats::DuelTypeFrom("bridge");
    CHECK_EQ(stats::TitleFor(classic, 49).text, std::string());
    CHECK_EQ(stats::TitleFor(classic, 50).text, std::string("Rookie"));
    CHECK_EQ(stats::TitleFor(classic, 60).text, std::string("Rookie II"));
    CHECK_EQ(stats::TitleFor(classic, 99).text, std::string("Rookie V"));
    CHECK_EQ(stats::TitleFor(classic, 100).text, std::string("Iron"));
    CHECK_EQ(stats::TitleFor(classic, 2000 + 1200).text, std::string("Legend III"));
    CHECK_EQ(stats::TitleFor(bridge, 25).text, std::string("Rookie"));    // half as many wins
    CHECK_EQ(stats::TitleFor(bridge, 124).text, std::string("Iron V"));
    CHECK_EQ(stats::TitleFor(0, 99).text, std::string());                 // twice as many overall
    CHECK_EQ(stats::TitleFor(0, 100).text, std::string("Rookie"));
    CHECK_EQ(stats::TitleFor(classic, 230000).text, std::string("Ascended XIV"));
    CHECK_EQ(stats::TitleFor(classic, 2000000000).text, std::string("Ascended L"));
    CHECK_EQ(stats::TitleFor(classic, 1000).color, '2');
}

void ModeStatsTests() {
    CHECK_EQ((int)stats::SkyWarsLevel(0), 1);
    CHECK_EQ((int)stats::SkyWarsLevel(9), 1);
    CHECK_EQ((int)stats::SkyWarsLevel(10), 2);
    CHECK_EQ((int)stats::SkyWarsLevel(26759), 18);
    CHECK_EQ((int)stats::SkyWarsLevel(26760), 19);
    CHECK_EQ(stats::SkyWarsLevel(26760 + 7500), 20.5);

    const json reply = {
        {"SkyWars", {{"skywars_experience", 31760.0}, {"wins", 10}, {"losses", 20}, {"kills", 90}, {"deaths", 30}}},
        {"Duels", {{"wins", 300}, {"losses", 100}, {"kills", 5}, {"deaths", 4}, {"current_winstreak", 3}, {"best_overall_winstreak", 21},
                   {"bridge_duel_wins", 100}, {"bridge_duel_losses", 40}, {"bridge_duel_bridge_kills", 700}, {"bridge_duel_kills", 1},
                   {"bridge_doubles_wins", 50}, {"bridge_doubles_losses", 10}, {"best_bridge_winstreak", 12}, {"current_bridge_winstreak", 2},
                   {"boxing_duel_wins", 7}, {"best_winstreak_mode_boxing_duel", 4}, {"current_winstreak_mode_boxing_duel", 1},
                   {"sumo_duel_wins", 9}, {"wins_bedwars", 6}, {"uhc_duel_losses", 2}}}};
    const auto sky = stats::ReadSkyWars(reply);
    CHECK_EQ(sky.stars, 20.0);
    CHECK_EQ(sky.all.Kdr(), 3.0);
    CHECK_EQ(sky.all.Wlr(), 0.5);
    const auto duels = stats::ReadDuels(reply);
    auto of = [&](const char* t) { return duels.Of(stats::DuelTypeFrom(t)); };
    CHECK_EQ(duels.Of(0).Wlr(), 3.0);
    CHECK_EQ(duels.Of(0).bestWinstreak, 21);
    CHECK_EQ(of("bridge").wins, 150);  // every size together
    CHECK_EQ(of("bridge").kills, 700);
    CHECK_EQ(of("bridge").bestWinstreak, 12);
    CHECK_EQ(of("boxing").winstreak, 1);
    CHECK_EQ(of("boxing").bestWinstreak, 4);
    CHECK_EQ(of("sumo").bestWinstreak, -1);  // has wins but no streak: hidden
    CHECK_EQ(of("uhc").bestWinstreak, 0);    // never won: nothing to hide
    CHECK_EQ(of("bed wars").wins, 6);
    CHECK(stats::DuelsFromJson(json::parse(stats::ToJson(duels).dump())).types == duels.types);

    // Hypixel's own level wins over the one counted from XP; its colours aren't part of the number.
    auto level = [](const std::string& shown) { return stats::ReadSkyWars(json{{"SkyWars", {{"skywars_experience", 31760}, {"levelFormatted", shown}}}}).stars; };
    CHECK_EQ(level(S + "6" + S + "l24" + "\xE2\x9C\xAF"), 24.0);
    CHECK_EQ(level(S + "1" + S + "61" + S + "e4o...0"), 14.0);  // each digit in its own colour
    CHECK_EQ(level(S + "7?"), 20.0);

    // Levels in Hypixel's colours. SkyWars' come from Hypixel.
    const std::string open = "\xE2\x9C\xAB", circled = "\xE2\x9C\xAA", emblem = "\xE2\x9C\xAF";
    auto shown = [&](json sw) {
        sw["skywars_experience"] = 31760;
        return stats::SkyWarsLevelText(stats::ReadSkyWars(json{{"SkyWars", sw}}));
    };
    CHECK_EQ(shown({{"levelFormatted", S + "b24" + emblem}, {"levelFormattedWithBrackets", S + "b[24" + emblem + "] "}}), S + "b[24" + emblem + "]");
    CHECK_EQ(shown({{"levelFormatted", S + "b24" + emblem}}), S + "b24" + emblem);
    CHECK_EQ(shown(json::object()), S + "7[20" + emblem + "]");
    CHECK_EQ(stats::BedwarsLevelText(0), S + "7[0" + open + "]");
    CHECK_EQ(stats::BedwarsLevelText(99), S + "7[99" + open + "]");
    CHECK_EQ(stats::BedwarsLevelText(362), S + "b[362" + open + "]");
    CHECK_EQ(stats::BedwarsLevelText(1035), S + "c[" + S + "61" + S + "e0" + S + "a3" + S + "b5" + S + "d" + open + S + "5]");
    CHECK_EQ(stats::BedwarsLevelText(1184), S + "7[" + S + "f1184" + S + "7" + circled + "]");
    CHECK_EQ(stats::BedwarsLevelText(2100), S + "f[2" + S + "e10" + S + "60\xE2\x9A\x9D]");
    CHECK_EQ(stats::BedwarsLevelText(3456), S + "2[" + S + "a3" + S + "d45" + S + "56\xE2\x9C\xA5" + S + "2]");
    CHECK_EQ(stats::BedwarsLevelText(10000), S + "9[" + S + "b1" + S + "f0000" + S + "c\xE2\x9C\xA5" + S + "4]");
    CHECK_EQ(stats::BedwarsLevelText(123456), S + "9[" + S + "b1" + S + "f23456" + S + "c\xE2\x9C\xA5" + S + "4]");

    // Never played, or an odd reply.
    CHECK_EQ(stats::ReadDuels(json::object()).Of(0).wins, 0);
    CHECK_EQ(stats::ReadSkyWars(json{{"SkyWars", {{"wins", "many"}, {"skywars_experience", nullptr}}}}).all.wins, 0);
    CHECK_EQ(stats::ReadDuels(json(nullptr)).Of(3).losses, 0);
    CHECK(stats::ModeFromId("duels") == stats::GameMode::Duels);
    CHECK(stats::ModeFromId("?") == stats::GameMode::Bedwars);
}

// Played through as the session sees it. Times are in seconds.
void SessionCountTests() {
    using session::Counts;
    session::LiveCounts c;
    c.Fetched({100, 50, 10, 5}, 0);
    c.Count(&Counts::finals);  // not in a game
    CHECK_EQ(c.Now().finals, 100);

    c.GameStarted(10);
    c.Count(&Counts::finals);
    c.Count(&Counts::finals);
    CHECK_EQ(c.Now().finals, 102);
    c.Fetched({100, 50, 10, 5}, 60);  // Hypixel hasn't saved it yet
    CHECK_EQ(c.Now().finals, 102);
    c.LeftServer(100);
    c.Fetched({100, 50, 10, 5}, 105);
    CHECK_EQ(c.Now().finals, 102);
    c.Fetched({102, 50, 10, 5}, 110);  // saved: not added twice
    CHECK_EQ(c.Now().finals, 102);

    // One too many counted: Hypixel's number wins once it surely has the game.
    c.GameStarted(200);
    c.Count(&Counts::finals);
    c.Count(&Counts::finals);
    c.LeftServer(300);
    c.Fetched({103, 50, 10, 5}, 305);
    CHECK_EQ(c.Now().finals, 104);
    c.Fetched({103, 50, 10, 5}, 390);
    CHECK_EQ(c.Now().finals, 103);

    // The same with the next game already on: its own finals stay.
    c.GameStarted(400);
    c.Count(&Counts::finals);
    c.LeftServer(500);
    c.GameStarted(520);
    c.Count(&Counts::finals);
    c.Count(&Counts::beds);
    c.Fetched({103, 50, 10, 5}, 600);  // a private game: never saved
    CHECK_EQ(c.Now().finals, 104);
    CHECK_EQ(c.Now().beds, 11);
}

void OverlayGateTests() {
    ui::OverlayGate g;
    ui::OverlayRules toggle{true, false, false, 0};
    CHECK(g.Update(toggle, false, true, 0));
    CHECK(!g.Update(toggle, true, true, 10));   // pressed: hidden
    CHECK(!g.Update(toggle, true, true, 20));   // still down
    CHECK(!g.Update(toggle, false, true, 30));
    CHECK(!g.Update(toggle, false, false, 40));
    CHECK(!g.Update(toggle, false, true, 50));  // hidden stays hidden in the next game
    CHECK(g.Update(toggle, true, true, 60));

    ui::OverlayGate h;
    const ui::OverlayRules autoHide{true, false, true, 1000};
    CHECK(h.Update(autoHide, false, false, 0));
    CHECK(h.Update(autoHide, false, true, 5000));
    CHECK(!h.Update(autoHide, false, true, 6000));
    CHECK(h.Update(autoHide, true, true, 7000));  // brought back
    CHECK(h.Update(autoHide, false, true, 9000));
    CHECK(h.Update(autoHide, false, false, 10000));
    CHECK(h.Update(autoHide, false, true, 11000));
    CHECK(!h.Update(autoHide, false, true, 12000));  // a new game hides it again

    ui::OverlayGate k;
    const ui::OverlayRules hold{true, true, false, 0};
    CHECK(!k.Update(hold, false, true, 0));
    CHECK(k.Update(hold, true, true, 10));
    CHECK(!k.Update(hold, false, true, 20));
}

void RowTests() {
    using namespace ui::columns;
    auto player = [](stats::State state, int finals, double stars, bool tag = false) {
        stats::PlayerStats s;
        s.state = state;
        s.finals = finals;
        s.finalDeaths = 1;
        s.stars = stars;
        if (tag) s.tags.push_back({});
        return s;
    };
    using enum stats::State;
    const auto weak = player(Ok, 1, 900, true), strong = player(Ok, 9, 100), nick = player(Nicked, 0, 0), waiting = player(Pending, 0, 0);
    auto order = [&](int mode) {
        std::vector<Row> rows = {{&waiting}, {&weak}, {&nick}, {&strong}};
        Sort(rows, mode);
        std::string out;
        for (const auto& r : rows) out += r.s == &weak ? 'w' : r.s == &strong ? 's' : r.s == &nick ? 'n' : '-';
        return out;
    };
    {
        // While stats come in the order holds, then settles; newcomers go last; a new order applies at once.
        auto a = player(Ok, 1, 100), b = player(Pending, 0, 0), c = player(Pending, 0, 0);
        a.name = "a"; b.name = "b"; c.name = "c";
        b.requested = c.requested = true;
        SteadyOrder steady;
        std::vector<const stats::PlayerStats*> in = {&a, &b, &c};
        auto names = [&](int by, unsigned long long ms) {
            std::vector<Row> rows;
            for (const auto* p : in) rows.push_back({p});
            steady.Sort(rows, by, {}, ms);
            std::string out;
            for (const auto& r : rows) out += r.s->name;
            return out;
        };
        CHECK_EQ(names(1, 1000), std::string("abc"));
        b = player(Ok, 9, 5);
        b.name = "b";
        CHECK_EQ(names(1, 1500), std::string("abc"));
        CHECK_EQ(names(2, 1600), std::string("abc"));
        CHECK_EQ(names(1, 1700), std::string("bac"));
        auto d = player(Ok, 20, 5);
        d.name = "d";
        in.insert(in.begin(), &d);
        CHECK_EQ(names(1, 1800), std::string("bacd"));
        CHECK_EQ(names(1, 4000), std::string("dbac"));
        c = player(Ok, 99, 5);
        c.name = "c";
        CHECK_EQ(names(1, 4100), std::string("cdba"));
    }
    CHECK_EQ(order(1), std::string("nsw-"));
    CHECK_EQ(order(2), std::string("nws-"));
    CHECK_EQ(order(3), std::string("wns-"));

    const std::vector<Row> duos = {{&weak, nullptr, 'c', 'R', true}, {&strong, nullptr, 'c', 'R'}, {&strong, nullptr, '9', 'B'}, {&nick, nullptr, '9', 'B'}};
    const auto teams = Teams(duos);
    CHECK_EQ(teams.size(), (size_t)2);
    CHECK_EQ(teams[0].letter, 'B');
    CHECK_EQ(teams[0].ratio, 9.0);  // the nick isn't in the average
    CHECK_EQ(teams[0].known, 1);
    CHECK_EQ(teams[1].ratio, 5.0);
    CHECK(teams[1].self && !teams[0].self);
    CHECK(teams[0].strongest && !teams[1].strongest);
    // Stars count too: 9 FKDR at 100 stars is no match for 8 at 900.
    const auto veteran = player(Ok, 8, 900);
    const std::vector<Row> close = {{&strong, nullptr, 'c'}, {&strong, nullptr, 'c'}, {&veteran, nullptr, '9'}, {&veteran, nullptr, '9'}};
    CHECK_EQ(Teams(close)[0].team, '9');
    auto unsure = close;
    unsure.push_back({&waiting, nullptr, 'a'});
    CHECK(!Teams(unsure)[0].strongest);  // someone's still loading
    CHECK(!Teams({{&weak, nullptr, 'c'}, {&weak, nullptr, 'c'}, {&weak, nullptr, '9'}})[0].strongest);  // level

    const auto lobby = Summarize({{&strong, nullptr, 0, 0, true}, {&weak}, {&veteran}, {&nick}, {&waiting}});
    CHECK_EQ(lobby.players, 4);  // not you
    CHECK_EQ(lobby.known, 2);
    CHECK_EQ(lobby.ratio, 4.5);
    CHECK_EQ(lobby.experience, 900.0);
    CHECK(lobby.tagged == 1 && lobby.nicked == 1);
    CHECK_EQ(Summarize({}).known, 0);
    CHECK(Teams({{&weak, nullptr, 'c', 'R'}, {&strong, nullptr, '9', 'B'}}).empty());  // solos
    // With the sidebar's beds they're there, without averages. Eliminated teams come last and are never the strongest.
    const auto solos = Teams({{&weak, nullptr, 'c', 'R'}, {&strong, nullptr, '9', 'B'}}, {}, {{'R', true, 0}, {'B', false, 0}});
    CHECK(solos.size() == 2 && solos[0].letter == 'R' && solos[0].bed && !solos[0].known && !solos[0].strongest && solos[1].Out());

    // Each mode by its own figures.
    using stats::GameMode;
    auto fighter = [](int skyKills, double skyStars, int bridgeWins, int losses) {
        stats::PlayerStats s;
        s.state = Ok;
        s.sky.stars = skyStars;
        s.sky.all = {0, 0, skyKills, 1};
        s.duels.types[stats::DuelTypeFrom("bridge")] = {bridgeWins, losses, 0, 0};
        return s;
    };
    const auto a = fighter(9, 5, 100, 100), b = fighter(2, 50, 60, 10);
    auto first = [&](int by, stats::Playing now) {
        std::vector<Row> rows = {{&a}, {&b}};
        Sort(rows, by, now);
        return rows[0].s == &a ? 'a' : 'b';
    };
    const stats::Playing sky{GameMode::SkyWars}, bridge{GameMode::Duels, stats::DuelTypeFrom("bridge")};
    CHECK_EQ(first(1, sky), 'a');
    CHECK_EQ(first(2, sky), 'b');
    CHECK_EQ(first(1, bridge), 'b');
    CHECK_EQ(first(2, bridge), 'a');
    const std::vector<Row> doubles = {{&a, nullptr, 'a', 0, true}, {&b, nullptr, 'c'}, {&b, nullptr, 'c'}};
    CHECK_EQ(Teams(doubles, bridge).at(0).ratio, 6.0);
    CHECK(Teams(doubles, sky).empty());  // red is every enemy there, not a team
    CHECK_EQ(stats::Title(bridge), std::string("Bridge Duels"));
    CHECK_EQ(stats::Title({GameMode::Duels}), std::string("Duels"));
}

// A session covers every mode, and one saved before SkyWars and Duels were read starts those from now.
void SessionBaseTests() {
    using namespace goose;
    const int bridge = stats::DuelTypeFrom("bridge");
    stats::PlayerStats start;
    start.finals = 10;
    start.sky = {12.5, {3, 40, 90, 41}};
    start.duels.types[bridge] = {20, 10, 0, 0, 4, 9};
    stats::PlayerStats now = start;
    now.sky.all = {4, 42, 97, 43};
    now.duels.types[bridge] = {22, 11, 0, 0, 1, 9};

    const auto back = session::FromJson(session::ToJson(start), now);
    CHECK_EQ(back.finals, 10);
    CHECK_EQ(back.sky.stars, 12.5);
    CHECK((session::Since(now.sky.all, back.sky.all) == stats::Record{1, 2, 7, 2, -1, -1}));
    CHECK((session::Since(now.duels.Of(bridge), back.duels.Of(bridge)) == stats::Record{2, 1, 0, 0, 1, 9}));

    const auto old = session::FromJson({{"finals", 10}, {"wins", 2}}, now);
    CHECK_EQ(old.finals, 10);
    CHECK_EQ(session::Since(now.sky.all, old.sky.all).Games(), 0);
    CHECK_EQ(session::Since(now.duels.Of(bridge), old.duels.Of(bridge)).Games(), 0);
}

void TrapTests() {
    CHECK(chat::TrapWentOff("your alarm trap was set off!"));
    CHECK(chat::TrapWentOff("trap triggered! your it's a trap! has been set off"));
    CHECK(!chat::TrapWentOff("notch purchased it's a trap"));
    CHECK(!chat::TrapWentOff("trap queue: 1/3"));
    CHECK_EQ(chat::TrapName("your miner fatigue trap was set off"), std::string("Miner Fatigue Trap"));
    CHECK_EQ(chat::TrapName("trap triggered!"), std::string());
    CHECK_EQ(chat::TrapName("your blindness trap has been set off!"), std::string("Blindness Trap"));
    CHECK(chat::TrapName("it's a trap! (blindness and slowness) was set off").find("It's a Trap") == 0);
    CHECK_EQ(chat::TrapSetOffBy("Reveal trap set off by Red team!"), std::string("Red team"));
    CHECK_EQ(chat::TrapSetOffBy("Your Alarm Trap has been set off!"), std::string());
}

void TeamColorTests() {
    CHECK_EQ(chat::TeamColorCode(S + "c" + S + "lR " + S + "cGooseling"), 'c');
    CHECK_EQ(chat::TeamColorCode(S + "lB " + S + "9Name"), '9');  // bold isn't a colour
    CHECK_EQ(chat::TeamColorCode("Plain"), (char)0);
    CHECK_EQ(chat::TeamColorCode(S + "A" + "x"), 'a');
    CHECK_EQ(chat::TeamLetter(S + "c" + S + "lR " + S + "cGooseling"), 'R');
    CHECK_EQ(chat::TeamLetter(S + "7Gooseling"), (char)0);           // no team prefix
    CHECK_EQ(chat::TeamLetter(S + "6[MVP+] Gooseling"), (char)0);    // a rank isn't a team
    CHECK_EQ(chat::TeamLetter("B Name"), 'B');
}

void StarTests() {
    CHECK_EQ(stats::BedwarsStar(0), 0.0);
    CHECK_EQ(stats::BedwarsStar(500), 1.0);
    CHECK_EQ(stats::BedwarsStar(500 + 1000 + 2000 + 3500), 4.0);
    CHECK_EQ(stats::BedwarsStar(487000), 100.0);
    CHECK_EQ(stats::BedwarsStar(487000 * 3 + 500 + 1000), 302.0);
    CHECK(stats::BedwarsStar(250) > 0.49 && stats::BedwarsStar(250) < 0.51);
}

long long Ms(int y, unsigned m, unsigned d, int h) {
    using namespace std::chrono;
    return duration_cast<milliseconds>((sys_days{year{y} / month{m} / day{d}} + hours{h}).time_since_epoch()).count();
}

void QuestResetTests() {
    // Monday 21 December 2026, 18:00 UTC (13:00 Eastern standard time).
    CHECK_EQ(quests::ResetStartMs(false, Ms(2026, 12, 21, 18)), Ms(2026, 12, 21, 5));
    CHECK_EQ(quests::ResetStartMs(true, Ms(2026, 12, 21, 18)), Ms(2026, 12, 18, 5));  // the Friday before
    // 03:00 UTC is still the previous day in New York.
    CHECK_EQ(quests::ResetStartMs(false, Ms(2026, 12, 21, 3)), Ms(2026, 12, 20, 5));
    // Summer: daylight saving, midnight Eastern is 04:00 UTC.
    CHECK_EQ(quests::ResetStartMs(false, Ms(2026, 7, 1, 12)), Ms(2026, 7, 1, 4));
    // A Friday after the reset counts from that same Friday.
    CHECK_EQ(quests::ResetStartMs(true, Ms(2026, 12, 25, 12)), Ms(2026, 12, 25, 5));
}

void UrchinTests() {
    auto reply = stats::parse::UrchinTags(json::parse(R"j({"displaynames":{},"players":{"AB-CD":[{"tag_type":"blatant_cheater","reason":"fly"},{"tag_type":""}],
        "ef":[{"tag_type":"confirmed_cheater"},{"tag_type":"closet_cheater"},{"tag_type":"replays_needed"}]}})j"));
    CHECK(reply.has_value());
    if (!reply) return;
    const auto tags = (*reply)["abcd"];
    const auto more = (*reply)["ef"];
    CHECK_EQ(more.size(), (size_t)3);
    if (more.size() == 3) {
        CHECK(more[0].shortText != more[1].shortText);  // confirmed and closet can be told apart
        CHECK(!more[0].info && more[2].info);           // asking for replays isn't a warning
    }
    CHECK(!stats::parse::UrchinTags(json::parse(R"j({"error":"x"})j")));  // not "no tags"
    CHECK(!stats::parse::UrchinTags(json::parse("<html>", nullptr, false)));
    CHECK_EQ(tags.size(), (size_t)1);
    if (tags.size() == 1) {
        CHECK_EQ(tags[0].shortText, std::string("BC"));
        CHECK_EQ(tags[0].label, std::string("Blatant cheater"));
        CHECK_EQ(tags[0].reason, std::string("fly"));
        CHECK_EQ(tags[0].color, 0xFF5555u);
    }
    long long v = 0;
    CHECK_EQ(stats::parse::FindDelta(json::parse(R"j({"stats":{"Bedwars":{"final_kills_bedwars":12}}})j"), "final_kills_bedwars", v), 1);
    CHECK_EQ(v, 12LL);
    CHECK_EQ(stats::parse::FindDelta(json::parse(R"j({"a":{"final_kills_bedwars":{"old":10,"new":25}}})j"), "final_kills_bedwars", v), 1);
    CHECK_EQ(v, 15LL);
    CHECK_EQ(stats::parse::FindDelta(json::parse(R"j({"a":{"final_kills_bedwars":{"old":null,"new":25}}})j"), "final_kills_bedwars", v), -1);
    CHECK_EQ(stats::parse::FindDelta(json::parse(R"j({"a":{"wins_bedwars":3}})j"), "final_kills_bedwars", v), 0);
}

void XadiaTests() {
    auto reply = stats::parse::XadiaTags(json::parse(
        R"j({"results":[{"query":"AB-CD","found":true,"uuid":"abcd","tags":[{"type":"legit_sniper","color":"#00FF00","verified":false},{"type":"closet_cheater","label":"Closet"}]},{"query":"ef","found":false}]})j"));
    CHECK(reply.has_value());
    if (!reply) return;
    CHECK(!stats::parse::XadiaTags(json::parse("{}")));
    CHECK((*reply)["ef"].empty());
    const auto tags = (*reply)["abcd"];
    CHECK_EQ(tags.size(), (size_t)2);
    if (tags.size() == 2) {
        CHECK_EQ(tags[0].shortText, std::string("LS"));
        CHECK_EQ(tags[0].color, 0x00FF00u);
        CHECK(!tags[0].verified);
        CHECK_EQ(tags[1].shortText, std::string("CC"));
        CHECK_EQ(tags[1].label, std::string("Closet"));
        CHECK(tags[1].verified);  // no "verified" field: the type has no voting
    }
}

void WatcherTests() {
    const auto reply = json::parse(R"j({"blacklisted":true,"entry":{"uuid":"0123-4567-89ab","type":["blatant"],"status":["evidenced"],"detail":"killaura"}})j");
    const auto tags = stats::parse::WatcherTags(reply, "0123456789AB").value();
    CHECK_EQ(tags.size(), (size_t)1);
    if (tags.size() == 1) {
        CHECK_EQ(tags[0].shortText, std::string("BC"));
        CHECK(tags[0].verified);
        CHECK_EQ(tags[0].reason, std::string("killaura"));
    }
    CHECK(stats::parse::WatcherTags(reply, "ffffffffffff")->empty());  // someone else
    CHECK(stats::parse::WatcherTags(json::parse(R"j({"blacklisted":false})j"), "0123456789ab")->empty());
    CHECK(!stats::parse::WatcherTags(json::parse(R"j({"error":true})j"), "0123456789ab"));
    // Every type they're listed for, and the other word Watcher uses for a checked report.
    const auto both = stats::parse::WatcherTags(
        json::parse(R"j({"blacklisted":true,"entry":{"uuid":"0123456789ab","type":["blatant","sniper"],"status":["confirmed"]}})j"), "0123456789ab");
    CHECK(both && both->size() == 2 && (*both)[0].verified && (*both)[1].shortText == "S");
    const auto reported = stats::parse::WatcherTags(
        json::parse(R"j({"blacklisted":true,"entry":{"uuid":"0123456789ab","type":["blatant"],"status":["reported"]}})j"), "0123456789ab");
    CHECK(reported && reported->size() == 1 && !(*reported)[0].verified);
    // The documented example: no type or status, the cheats and "[BC]".
    const auto documented = stats::parse::WatcherTags(
        json::parse(R"j({"blacklisted":true,"entry":{"ign":"PlayerA","uuid":"0123456789ab","cheats":["reach","killaura"],"tag_display":"[BC]"}})j"), "0123456789ab");
    CHECK(documented && documented->size() == 1);
    if (documented && documented->size() == 1) {
        CHECK_EQ((*documented)[0].shortText, std::string("BC"));
        CHECK_EQ((*documented)[0].reason, std::string("reach, killaura"));
        CHECK((*documented)[0].verified);
    }
}

void BordicTests() {
    const auto tags = stats::parse::BordicTags(json::parse(R"j({"tags":[
        {"text":"59ms","tooltip":"Average ping"},
        {"text":"EN","tooltip":"Alternative language: ENGLISH"},
        {"text":"SL","tooltip":"Safelisted by System (8mo1w ago)","color":16711680},
        {"text":"19d","tooltip":"Playtime gap (ended 1mo8h ago)"},
        {"icon":"mdi-alpha-s-circle","tooltip":"Sniper","color":16733525}
    ]})j")).value();
    CHECK(!stats::parse::BordicTags(json::parse("{}")));
    CHECK_EQ(tags.size(), (size_t)3);
    if (tags.size() == 3) {
        CHECK_EQ(tags[0].shortText, std::string("SL"));
        CHECK(tags[0].info);
        CHECK_EQ(tags[0].color, 0x55FF55u);
        CHECK_EQ(tags[1].shortText, std::string("19d"));
        CHECK(tags[1].info);
        CHECK_EQ(tags[2].shortText, std::string("S"));
        CHECK(!tags[2].info);
        CHECK_EQ(tags[2].color, 0xFF5555u);
    }
}
}  // namespace

void TestMenuKey() {
    using goose::render::MenuKey;
    using W = MenuKey::Where;
    MenuKey k;
    CHECK(k.Down(true, false, W::Playing, 1000) && !k.Up(true, 1100));  // opens on the press, not again on the release
    CHECK(!k.Down(true, false, W::Typing, 2000) && !k.Up(true, 2100));  // chat: a capital
    CHECK(!k.Down(true, false, W::Screen, 3000) && k.Up(true, 3100));   // the inventory: tapped
    CHECK(!k.Down(true, false, W::Screen, 4000));
    CHECK(!k.Down(false, true, W::Screen, 4050) && !k.Up(false, 4080) && !k.Up(true, 4100));  // Shift+letter on a sign
    CHECK(!k.Down(true, false, W::Screen, 5000));
    k.Cancel();
    CHECK(!k.Up(true, 5100));                                           // Shift+click
    CHECK(!k.Down(true, false, W::Screen, 6000) && !k.Up(true, 6900));  // held
    CHECK(!k.Down(true, true, W::Screen, 7000) && !k.Up(true, 7050));   // a letter is typed there
}

void TestCut() {
    CHECK(goose::text::Cut("abcdef", 3) == "abc" && goose::text::Cut("ab", 3) == "ab");
    CHECK(goose::text::Cut("abc\xE2\x9C\xAB", 5) == "abc" && goose::text::Cut("abc\xE2\x9C\xAB", 6) == "abc\xE2\x9C\xAB");
}

void PlaceTests() {
    using namespace ui::place;
    const Box chat{0, 0, 0, 0};
    // Clear already: left alone. Covered: the nearest clear place.
    CHECK_EQ(Apart({10, 300, 100, 50}, {{10, 10, 100, 200}}, chat, 800, 600, 10, 5).y, 300.f);
    CHECK_EQ(Apart({10, 200, 100, 50}, {{10, 10, 100, 200}}, chat, 800, 600, 10, 5).y, 215.f);
    // A lobby of 16 at the sizes people play at: Session Stats, Game HUD and Quests all find room.
    for (const auto& [w, h] : {std::pair{854.f, 480.f}, {1280.f, 720.f}, {1920.f, 1080.f}}) {
        const float k = h / 1080;
        std::vector<Box> taken = {{5, 5, w * 0.54f, h * 0.72f}, {w - 230 * k - 5, 5, 230 * k, 50}};
        for (Box want : {Box{w - 330 * k, h - 220 * k, 320 * k, 210 * k}, Box{5, h * 0.4f, w * 0.27f, h * 0.33f}, Box{w - 400 * k, 200 * k, 390 * k, 200 * k}}) {
            const Box b = Apart(want, taken, {0, h - 300 * k, w * 0.35f, 300 * k}, w, h, 12 * k, 8 * k);
            for (const Box& t : taken) CHECK_EQ(Overlap(b, t), 0.f);
            CHECK(b.x >= 0 && b.y >= 0 && b.x + b.w <= w && b.y + b.h <= h);
            taken.push_back(b);
        }
    }
    // No room anywhere: still on the screen.
    const Box tight = Apart({0, 0, 90, 90}, {{0, 0, 100, 100}}, chat, 100, 100, 2, 2);
    CHECK(tight.x >= 0 && tight.x + tight.w <= 100);
}

void ColourAndSearchTests() {
    const unsigned panel = 0x222223;  // a HUD over snow
    for (unsigned c : {0x000000u, 0x0000AAu, 0xAA0000u, 0x555555u, 0x5555FFu, 0xFF5555u, 0xFFFFFFu}) CHECK(ui::Contrast(ui::Legible(c, panel), panel) >= 4.5f);
    CHECK_EQ(ui::Legible(0x55FF55, panel), 0x55FF55u);  // bright enough: the game's own colour
    CHECK(ui::Contrast(0x000000, 0xFFFFFF) > 20.9f);

    using ui::search::Matches;
    CHECK(Matches("color", "Columns and colours"));
    CHECK(Matches("COLOUR", "color"));
    CHECK(Matches("hud scale", "HUDs\nHUD size"));
    CHECK(Matches("transparency", "its own size and opacity"));
    CHECK(Matches("/gs", "Type /gs and a name in chat"));
    CHECK(Matches("midnight", "Preset\nGooseify Dark\nMidnight"));
    CHECK(!Matches("hud requeue", "HUD size"));
    CHECK(!Matches("sc", "HUD size"));  // too short to guess from
}

void LauncherTests() {
    using launcher::WrongVersion;
    CHECK(WrongVersion(L"Minecraft 1.8.9").empty());
    CHECK(WrongVersion(L"Lunar Client 1.8.9 (v2.16.1-2446/master)").empty());
    CHECK(WrongVersion(L"Minecraft 1.8.9 (Badlion Client v4.3.0)").empty());
    CHECK(WrongVersion(L"Minecraft 1.21.4") == L"1.21.4");
    CHECK(WrongVersion(L"Minecraft* 1.20.1 - Multiplayer (3rd-party Server)") == L"1.20.1");
    CHECK(WrongVersion(L"Lunar Client 1.7.10 (v2.16.1-2446/master)") == L"1.7.10");
    // Can't be told: let it try.
    CHECK(WrongVersion(L"").empty());
    CHECK(WrongVersion(L"My Modpack 2.4").empty());
    CHECK(WrongVersion(L"Badlion Client v3.5").empty());
    CHECK_EQ(text::Trim(" \"abc-123\"\r\n"), std::string("abc-123"));
    CHECK_EQ(text::Trim(" \n"), std::string());

    using launcher::RightVersion;
    CHECK(RightVersion(L"Minecraft 1.8.9"));
    CHECK(RightVersion(L"Lunar Client 1.8.9 (v2.16.1-2446/master)"));
    CHECK(RightVersion(L"Badlion (1.8.9)"));
    CHECK(!RightVersion(L"Minecraft 1.21.4"));
    CHECK(!RightVersion(L"My Modpack"));
    CHECK(!RightVersion(L"Minecraft 11.8.9"));
    CHECK(!RightVersion(L"Client v1.8.9"));
    CHECK(!RightVersion(L"Minecraft 1.8.90"));
    CHECK(!RightVersion(L"Minecraft 1.8.9.1"));
}

void AutoInjectTests() {
    using namespace launcher;
    using Pids = std::vector<unsigned long>;
    auto game = [](unsigned long pid, State s = State::Ready, bool known = true) {
        Game g;
        g.pid = pid;
        g.state = s;
        g.knownVersion = known;
        return g;
    };
    AutoInject a;
    CHECK(a.Due({game(1)}, true, 3000, 1000).empty());       // just opened
    CHECK(a.Due({game(1)}, true, 3000, 3999).empty());
    CHECK(a.Due({game(1)}, true, 3000, 4000) == Pids{1});    // open long enough
    CHECK(a.Due({game(1)}, true, 3000, 5000).empty());       // once
    CHECK(a.Due({game(1, State::Injecting)}, true, 3000, 6000).empty());
    CHECK(a.Due({game(1, State::Loaded)}, true, 3000, 7000).empty());
    CHECK(a.Due({game(1)}, true, 3000, 60'000).empty());     // unloaded by the player: left alone
    CHECK(a.Due({}, true, 3000, 61'000).empty());            // F11: no window for a moment
    CHECK(a.Due({game(1)}, true, 3000, 62'000).empty());
    CHECK(a.Due({game(1)}, true, 3000, 66'000).empty());     // still the one it was unloaded from
    CHECK(a.Due({}, true, 3000, 76'000).empty());            // closed
    CHECK(a.Due({game(1)}, true, 3000, 77'000).empty());     // another game with its number starts afresh
    CHECK(a.Due({game(1)}, true, 3000, 80'000) == Pids{1});

    AutoInject b;  // off; then switched on with a game already open
    CHECK(b.Due({game(2)}, false, 3000, 0).empty());
    CHECK(b.Due({game(2)}, false, 3000, 9000).empty());
    CHECK(b.Due({game(2)}, true, 3000, 9001) == Pids{2});

    AutoInject c;  // injected by hand, then unloaded
    CHECK(c.Due({game(3, State::Loaded)}, true, 0, 0).empty());
    CHECK(c.Due({game(3)}, true, 0, 1000).empty());

    AutoInject d;  // never these, and a failure isn't tried over and over
    CHECK(d.Due({game(4, State::WrongVersion), game(5, State::Java32), game(6, State::NeedsAdmin), game(7, State::Ready, false), game(8, State::Failed)}, true, 0, 0).empty());
    CHECK(d.Due({game(8)}, true, 0, 1000).empty());
    CHECK((d.Due({game(9), game(10)}, true, 0, 2000) == Pids{9, 10}));

    AutoInject e;  // unloading, then gone: left alone
    CHECK(e.Due({game(11, State::Unloading)}, true, 0, 0).empty());
    CHECK(e.Due({game(11)}, true, 0, 1000).empty());

    Unloads u;
    std::vector<Game> open{game(1, State::Loaded), game(2, State::Loaded)};
    CHECK(u.Update(open, 0).empty());
    CHECK(open[0].state == State::Loaded);  // nobody asked
    u.Asked(1, 1000);
    CHECK(u.Update(open, 1000).empty());
    CHECK(open[0].state == State::Unloading && open[0].detail.empty());
    CHECK(open[1].state == State::Loaded);
    open[0] = game(1, State::Loaded);  // looked at again, and it hasn't left
    CHECK(u.Update(open, 6000).empty());
    CHECK(open[0].state == State::Unloading && !open[0].detail.empty());
    open[0] = game(1);
    CHECK(u.Update(open, 7000) == Pids{1});
    CHECK(open[0].state == State::Ready);
    open[0] = game(1, State::Loaded);  // injected again: that's over
    CHECK(u.Update(open, 8000).empty());
    CHECK(open[0].state == State::Loaded);
    u.Asked(2, 10'000);  // closed while unloading, and its number given to another game
    std::vector<Game> none;
    CHECK(u.Update(none, 20'000).empty());
    std::vector<Game> other{game(2, State::Loaded)};
    CHECK(u.Update(other, 21'000).empty());
    CHECK(other[0].state == State::Loaded);
    u.Asked(3, 30'000);  // waiting a long time, then without a window for a moment
    std::vector<Game> slow{game(3, State::Loaded)};
    CHECK(u.Update(slow, 45'000).empty());
    CHECK(u.Update(none, 46'000).empty());
    slow[0] = game(3, State::Loaded);
    CHECK(u.Update(slow, 47'000).empty());
    CHECK(slow[0].state == State::Unloading && !slow[0].detail.empty());
}

void UpdateTests() {
    using updates::Newer;
    auto list = [](std::initializer_list<const char*> tags) {
        std::string j = "[";
        for (const std::string t : tags) j += std::string(j.size() > 1 ? "," : "") + "{\"tag_name\":\"" + t + "\",\"prerelease\":" + (t.find("beta") != t.npos ? "true" : "false") + "}";
        return j + "]";
    };
    const std::string none;
    CHECK_EQ(Newer("v0.9.0-beta.1", list({"v0.9.0-beta.1"})), none);
    CHECK_EQ(Newer("v0.9.0-beta.1", list({"v0.9.0-beta.2", "v0.9.0-beta.1"})), std::string("v0.9.0-beta.2"));
    CHECK_EQ(Newer("v0.9.0-beta.9", list({"v0.9.0-beta.10"})), std::string("v0.9.0-beta.10"));
    CHECK_EQ(Newer("v0.9.0-beta.2", list({"v0.9.0"})), std::string("v0.9.0"));  // the full release beats its betas
    CHECK_EQ(Newer("v0.9.0", list({"v0.9.0-beta.2"})), none);
    CHECK_EQ(Newer("v1.0.0", list({"v1.1.0-beta.1"})), none);  // betas only for betas
    CHECK_EQ(Newer("v1.0.0", list({"v1.0.1", "v1.10.0", "v1.9.0"})), std::string("v1.10.0"));
    // Built after a release; from no release at all.
    CHECK_EQ(Newer("v0.9.0-beta.1-4-gabc1234", list({"v0.9.0-beta.1"})), none);
    CHECK_EQ(Newer("v0.9.0-beta.1-4-gabc1234-dirty", list({"v0.9.0-beta.2"})), std::string("v0.9.0-beta.2"));
    CHECK_EQ(Newer("f92372c", list({"v1.0.0"})), none);
    CHECK_EQ(Newer("unknown", list({"v1.0.0"})), none);
    // Nonsense.
    CHECK_EQ(Newer("v1.0.0", "{\"message\":\"rate limited\"}"), none);
    CHECK_EQ(Newer("v1.0.0", "not json"), none);
    CHECK_EQ(Newer("v1.0.0", "[1,{},{\"tag_name\":3},{\"tag_name\":\"nightly\"},{\"tag_name\":\"v9999999999.0.0\"}]"), none);
    CHECK_EQ(Newer("v1.0.0", "[{\"tag_name\":\"v2.0.0\",\"draft\":true}]"), none);
}

void ReportTests() {
    const std::string log =
        "[10:00:00] ---- Gooseify v0.1 loaded ----\n[10:00:01] error in oldest (recovered)\n"
        "[11:00:00] ---- Gooseify v0.2 loaded ----\r\n[11:00:00] game folder: C:\\Users\\Jane Doe\\AppData\\Roaming\\.minecraft\r\n"
        "[11:00:01] jvm probe: launcher=Lunar naming=mcp ok\r\n[11:00:02] stats Notch: 100 stars\r\n[11:00:03] sent: /msg Friend hi\r\n"
        "[11:00:04] notify: Notch - joined\r\n[11:00:05] error in tab list: bad thing (recovered)\r\n"
        "[12:00:00] ---- Gooseify v0.3 loaded ----\n[12:00:01] game folder: D:\\mc\n"
        "[12:00:02] FATAL: std::terminate (key 01234567-89ab-cdef-0123-456789abcdef), thread 5. Stack:\n    gooseify.dll+0x123\n    C:\\Users\\Jane Doe\\x.dll+0x4\n"
        "[12:00:03] nick Steve: gone\n    not a frame\n";
    const std::string got = report::FromLog(log);
    auto has = [](const std::string& in, const char* what) { return in.find(what) != std::string::npos; };
    CHECK(!has(got, "v0.1") && !has(got, "oldest"));  // two runs back is too old
    CHECK(has(got, "v0.2") && has(got, "v0.3") && has(got, "launcher=Lunar") && has(got, "bad thing"));
    CHECK(has(got, "FATAL") && has(got, "gooseify.dll+0x123"));
    CHECK(!has(got, "Notch") && !has(got, "Friend") && !has(got, "Steve") && !has(got, "not a frame") && !has(got, "game folder"));
    CHECK_EQ(report::GameFolder(log), std::string("D:\\mc"));
    CHECK_EQ(report::GameFolder(""), std::string());

    const std::string java =
        "#\n# A fatal error has been detected by the Java Runtime Environment:\n#\n#  EXCEPTION_ACCESS_VIOLATION (0xc0000005) at pc=0x1\n#\n"
        "\n---------------  T H R E A D  ---------------\n\nsecret stack\nNative frames: (J=compiled Java code)\nC  [gooseify.dll+0x55]\nC  [ig9icd64.dll+0x7]\n\n"
        "Java frames:\nj  x.y()\nCommand Line: --username Jane --accessToken eyJhbGciOi --uuid 0123456789abcdef0123456789abcdef\n";
    const std::string top = report::FromJava(java);
    CHECK(has(top, "EXCEPTION_ACCESS_VIOLATION") && has(top, "gooseify.dll+0x55") && has(top, "ig9icd64.dll"));
    CHECK(!has(top, "accessToken") && !has(top, "Jane") && !has(top, "secret") && !has(top, "x.y"));

    const std::string all = report::Build("v0.3", log, java);
    CHECK(has(all, "v0.3") && has(all, "gooseify.dll+0x55") && !has(all, "Jane") && !has(all, "01234567-89ab") && !has(all, "eyJ"));
    CHECK(has(all, "C:\\Users\\...\\x.dll+0x4"));
    CHECK(has(report::Build("v0.3", "", ""), "nothing in it"));
    CHECK_EQ(report::Redact("dpapi:AQAAANCMnd8= c:/users/bob/x 0x00007ff6a1b2c3d4"), std::string("(removed) c:/users/.../x 0x00007ff6a1b2c3d4"));
    // Not endless.
    std::string many = "[10:00:00] ---- Gooseify v1 loaded ----\n";
    for (int i = 0; i < 500; ++i) many += "[10:00:01] error in thing " + std::to_string(i) + "\n";
    const std::string few = report::FromLog(many);
    CHECK(std::count(few.begin(), few.end(), '\n') == 80 && has(few, "thing 499"));
}

// Which frames were slow, and whose fault it was.
void FrameLogTests() {
    goose::perf::FrameLog log;
    auto steady = [&](int n) { for (int i = 0; i < n; ++i) log.Add(7 + i % 3, 0.4, "HUDs", 0.3); };
    CHECK(log.Line() == "no frames yet");
    steady(300);
    CHECK(log.Slow() == 0);
    log.Add(40, 0.5, "HUDs", 0.3);  // the game's own
    CHECK(log.Slow() == 1 && log.SlowOurs() == 0);
    log.Add(40, 31, "tab list", 30);
    CHECK(log.Slow() == 2 && log.SlowOurs() == 1);
    CHECK(log.Line().find("2 slow (up to 40 ms), 1 of them because of Gooseify") != std::string::npos);
    CHECK(log.Line().find("at most 31.0 ms (tab list: 30.0 ms)") != std::string::npos);
    log.Add(4000, 1, "HUDs", 1);  // a world loading
    log.Add(12, 0.4, "HUDs", 0.3);  // not enough to feel
    CHECK(log.Slow() == 2);
    // The next minute starts empty, but knows what a frame usually takes.
    log.Clear();
    CHECK(log.Slow() == 0 && log.Line() == "no frames yet");
    log.Add(40, 0.5, "HUDs", 0.3);
    CHECK(log.Slow() == 1);
    // A lower frame rate from here on isn't slow frames for ever.
    for (int i = 0; i < 600; ++i) log.Add(33, 0.4, "HUDs", 0.3);
    log.Clear();
    for (int i = 0; i < 100; ++i) log.Add(33, 0.4, "HUDs", 0.3);
    CHECK(log.Slow() == 0);
}

void FrameTestTests() {
    using goose::perf::FrameTest;
    using goose::perf::FrameTimes;
    FrameTimes times;
    CHECK(times.Average() == 0 && times.Slowest(0.01) == 0);
    for (int i = 0; i < 990; ++i) times.Add(2);
    for (int i = 0; i < 10; ++i) times.Add(6);  // three times as long, and never "slow" by the minute's count
    CHECK(times.Slowest(0.01) > 5.9 && times.Slowest(0.01) < 6.1 && times.Slowest(0.02) < 2.1);
    times.Add(5000);
    CHECK(times.Slowest(0.0001) > 99);

    FrameTest test;
    double now = 1000;
    // Runs until a stage ends, and says how long that took.
    auto run = [&](double frame, bool inFront, std::string* line) {
        const double from = now;
        line->clear();
        while (line->empty() && now - from < 100'000) *line = test.Frame(now += frame, inFront, 0.5);
        return now - from;
    };
    std::string line;
    CHECK(test.Frame(now, true, 0).empty() && test.Now() == FrameTest::Off);  // not asked for
    test.Begin();
    for (int i = 0; i < 1000; ++i) test.Frame(now += 10, false, 0);  // the launcher is in front: doesn't count
    CHECK(test.Now() == FrameTest::Before);
    const double took = run(2, true, &line);
    CHECK(took > 12'900 && took < 13'200 && test.Now() == FrameTest::With);
    CHECK(line.find("before Gooseify: 2.00 ms a frame") == 0 && line.find("0.50 ms in the driver") != std::string::npos);
    run(3, true, &line);
    CHECK(line.find("with Gooseify: 3.00 ms a frame") == 0 && test.Now() == FrameTest::Waiting);
    CHECK(run(3, true, &line) >= 100'000);  // nothing until it's unloaded
    test.Unloaded();
    run(2.5, true, &line);
    CHECK(line.find("after unloading: 2.50 ms a frame") == 0 && test.Now() == FrameTest::Done);
    // Never in front: it gives up, so Gooseify still loads.
    test.Begin();
    CHECK(run(10, false, &line) < 61'000 && line.find("not measured") != std::string::npos && test.Now() == FrameTest::With);
    // Unloaded before it did anything: nothing to compare.
    test.Begin();
    test.Unloaded();
    CHECK(test.Now() == FrameTest::Done);
}

void SendableTests() {
    CHECK_EQ(chat::Sendable("gg wp"), std::string("gg wp"));
    CHECK_EQ(chat::Sendable("/ac \xC2\xA7" "agg\n"), std::string("/ac agg"));  // the server disconnects you for these
    CHECK_EQ(chat::Sendable("/ac \xF0\x9F\xA7\xA1"), std::string());           // an emoji, and nothing else
    CHECK_EQ(chat::Sendable("caf\xC3\xA9 \xE2\x9C\x93"), std::string("caf\xC3\xA9 \xE2\x9C\x93"));
    CHECK_EQ(chat::Sendable("cut \xE2\x9C"), std::string("cut"));
    CHECK_EQ(chat::Sendable(std::string(150, 'a')).size(), (size_t)100);
}

int main() {
    SendableTests();
    FrameLogTests();
    FrameTestTests();
    TestMenuKey();
    TestCut();
    StripColorsTests();
    ChatSenderTests();
    PartyInviteTests();
    LookupCommandTests();
    SidebarTests();
    SidebarTitleTests();
    DuelTypeTests();
    TitleTests();
    ModeStatsTests();
    BedwarsSidebarTests();
    LiveGameTests();
    PartyListTests();
    BedwarsModeTests();
    TeamRosterTests();
    SessionCountTests();
    OverlayGateTests();
    RowTests();
    SessionBaseTests();
    TrapTests();
    TeamColorTests();
    StarTests();
    QuestResetTests();
    UrchinTests();
    XadiaTests();
    WatcherTests();
    BordicTests();
    PlaceTests();
    ColourAndSearchTests();
    LauncherTests();
    AutoInjectTests();
    UpdateTests();
    ReportTests();
    std::printf("%d checks, %d failed\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
