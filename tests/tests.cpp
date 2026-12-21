// Unit tests for Gooseify's pure functions: reading Hypixel's text, stats maths, and each blacklist
// service's reply format. No test framework: CHECK records failures and main returns non-zero.
// Built by CMake as gooseify_tests and run with ctest.
#include <chrono>
#include <cstdio>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "game/parse.h"
#include "stats/hypixel.h"
#include "stats/quests.h"
#include "stats/tag_parse.h"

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
}

void SidebarTests() {
    std::string id;
    CHECK(chat::ClassifySidebar({}, id) == chat::Place::Unknown);
    CHECK(chat::ClassifySidebar({"12/21/26 m181CJ", "Map: Lighthouse", "Players: 3/8", "Waiting..."}, id) ==
          chat::Place::Pregame);
    CHECK_EQ(id, std::string("m181CJ"));
    CHECK(chat::ClassifySidebar({"12/21/26 m181CJ", "R Red: 12", "B Blue: 9", "Kills: 0"}, id) == chat::Place::Game);
    CHECK(chat::ClassifySidebar({"Rank: VIP", "Level: 120", "Lobby: 3"}, id) == chat::Place::Hub);
    CHECK_EQ(id, std::string());
}

void TrapTests() {
    CHECK(chat::TrapWentOff("your alarm trap was set off!"));
    CHECK(chat::TrapWentOff("trap triggered! your it's a trap! has been set off"));
    CHECK(!chat::TrapWentOff("notch purchased it's a trap"));
    CHECK(!chat::TrapWentOff("trap queue: 1/3"));
    CHECK_EQ(chat::TrapName("your miner fatigue trap was set off"), std::string("Miner Fatigue Trap"));
    CHECK_EQ(chat::TrapName("trap triggered!"), std::string());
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
    const auto tags = stats::parse::UrchinTags(json::parse(R"j({"tags":[{"tag_type":"blatant_cheater","reason":"fly"},{"tag_type":""}]})j"));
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
    const auto tags = stats::parse::XadiaTags(json::parse(
        R"j({"tags":[{"type":"legit_sniper","color":"#00FF00","verified":false},{"type":"closet_cheater","label":"Closet"}]})j"));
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
    const auto tags = stats::parse::WatcherTags(reply, "0123456789AB");
    CHECK_EQ(tags.size(), (size_t)1);
    if (tags.size() == 1) {
        CHECK_EQ(tags[0].shortText, std::string("BC"));
        CHECK(tags[0].verified);
        CHECK_EQ(tags[0].reason, std::string("killaura"));
    }
    CHECK(stats::parse::WatcherTags(reply, "ffffffffffff").empty());  // someone else with that name
    CHECK(stats::parse::WatcherTags(json::parse(R"j({"blacklisted":false})j"), "0123456789ab").empty());
}

void BordicTests() {
    const auto tags = stats::parse::BordicTags(json::parse(R"j([
        {"text":"59ms","tooltip":"Average ping"},
        {"text":"EN","tooltip":"Alternative language: ENGLISH"},
        {"text":"SL","tooltip":"Safelisted by System (8mo1w ago)","color":16711680},
        {"text":"19d","tooltip":"Playtime gap (ended 1mo8h ago)"},
        {"icon":"mdi-alpha-s-circle","tooltip":"Sniper","color":16733525}
    ])j"));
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

int main() {
    StripColorsTests();
    ChatSenderTests();
    SidebarTests();
    TrapTests();
    TeamColorTests();
    StarTests();
    QuestResetTests();
    UrchinTests();
    XadiaTests();
    WatcherTests();
    BordicTests();
    std::printf("%d checks, %d failed\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
