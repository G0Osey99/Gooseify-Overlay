#include "ui/sample.h"

namespace goose::ui::sample {

namespace {
struct Row {
    const char* name;
    const char* team;  // section-sign colour code and letter
    double stars;
    int finals, finalDeaths, wins, losses, ws;
    int ping;
};
// Eight teams of two. Figures are made up but shaped like real lobbies: mostly low stars, a couple of sweats.
const Row kRows[] = {
    {"Gooseling", "\xC2\xA7" "cR", 212, 4120, 1630, 1310, 880, 4, 38},
    {"pondhopper", "\xC2\xA7" "cR", 96, 610, 590, 240, 310, 0, 61},
    {"Larkspur_", "\xC2\xA7" "9B", 1184, 51200, 3920, 9640, 2210, 37, 24},
    {"tidewater", "\xC2\xA7" "9B", 402, 9880, 2400, 2110, 1300, 6, 92},
    {"Mossbank", "\xC2\xA7" "aG", 58, 210, 330, 70, 150, -1, 140},
    {"quietfern", "\xC2\xA7" "aG", 33, 120, 260, 41, 98, 0, 0},
    {"EmberVale", "\xC2\xA7" "eY", 1035, 22100, 2950, 4810, 1720, 12, 47},
    {"Thistlewood", "\xC2\xA7" "eY", 145, 1220, 1110, 400, 470, 1, 75},
};
constexpr int kCount = sizeof kRows / sizeof kRows[0];
}  // namespace

std::vector<std::string> LobbyNames() {
    std::vector<std::string> out;
    for (const auto& r : kRows) out.push_back(r.name);
    return out;
}

std::string Self() { return kRows[0].name; }
chat::Life LifeOf(const std::string& name) {
    if (name == "EmberVale") return {true, false, 3};
    if (name == "Mossbank" || name == "quietfern") return {true, true, 0};
    return {};
}

char TeamLetterOf(const std::string& name) {
    for (const auto& r : kRows)
        if (name == r.name) return r.team[3];
    return 0;
}

char TeamOf(const std::string& name) {
    for (const auto& r : kRows)
        if (name == r.name) return r.team[2];
    return 0;
}

std::vector<stats::PlayerStats> Lobby() {
    std::vector<stats::PlayerStats> out;
    for (int i = 0; i < kCount; ++i) {
        const Row& r = kRows[i];
        stats::PlayerStats s;
        s.name = r.name;
        s.state = stats::State::Ok;
        s.stars = r.stars;
        s.finals = r.finals;
        s.finalDeaths = r.finalDeaths;
        s.wins = r.wins;
        s.losses = r.losses;
        s.winstreak = r.ws;
        s.beds = r.wins * 2;
        s.bedsLost = r.losses + r.wins / 3;
        s.pingAvg = r.ping;
        // SkyWars and Duels, on their own scales: levels in the tens, more even fights.
        s.sky.stars = r.stars / 14 + 3;
        s.sky.shown = std::string("\xC2\xA7") + "7f6b23"[i % 6] + "[" + std::to_string((int)s.sky.stars) + "\xE2\x9C\xAF]";
        s.sky.all = {r.wins / 2, r.losses * 5, r.finals * 2 / 3, r.finalDeaths * 5 / 4};
        for (int t = 0; t < stats::kDuelTypes; ++t) s.duels.types[t] = {r.wins / (t ? 2 : 1), r.losses * 2 / (t ? 3 : 1), r.finals / 2, r.losses, r.ws, r.ws < 0 ? -1 : r.ws + 9};
        for (int m = 1; m < stats::kBedwarsModes; ++m)
            s.modes[m] = {r.finals / (m + 1), r.finalDeaths / (m + 2), r.wins / (m + 1), r.losses / (m + 2), r.wins / m, r.losses / m, r.ws};
        s.fetchedAt = 1;
        out.push_back(s);
    }
    out[2].tags.push_back({"Urchin", "S", "Sniper", "queues into streamers", 0xFFAA00});
    out[4].tags.push_back({"Watcher", "BC", "Blatant cheater", "killaura", 0xFF5555});
    out[4].tags.insert(out[4].tags.begin(), {"You", "Avoid", "Avoid", "left mid-game twice", 0xFF5555});
    out[3].tags.push_back({"You", "Good", "Good teammate", "", 0x55FF55, true, true});
    out[5].state = stats::State::Nicked;
    out[7].state = stats::State::Pending;
    out[1].state = stats::State::Error;
    out[1].error = "Hypixel is down";
    out[6].tagsFailed = 1;  // a tag service that couldn't answer
    out[3].monthlyFinals = 820;
    out[3].monthlyFinalDeaths = 190;
    return out;
}

session::View Session() {
    session::View v;
    v.ready = true;
    v.seconds = 3 * 3600 + 14 * 60 + 9;
    v.updatedAgo = 12;
    v.overall = Lobby()[0];
    v.delta.finals = 46;
    v.delta.finalDeaths = 14;
    v.delta.wins = 11;
    v.delta.losses = 6;
    v.delta.beds = 19;
    v.delta.bedsLost = 7;
    v.delta.sky.all = {4, 13, 31, 14};
    for (auto& r : v.delta.duels.types) r = {9, 5, 12, 8};
    v.time = {{{17, 17 * 772}, {17, 17 * 251}, {14, 14 * 118}}};
    return v;
}

game::GameHud GameHud(unsigned long long now) {
    game::GameHud h;
    h.inGame = true;
    h.diamond = {4, 18, "II", false};
    h.emerald = {2, 41, "I", true};
    h.effects.push_back({1, "Speed", 2, now + 23000});
    h.effects.push_back({8, "Jump Boost", 4, now + 4000});
    h.event = "Emerald II";
    h.eventIn = 82;
    h.gameTime = 638;
    h.teams = {{'R', true, 0}, {'B', true, 0}, {'G', false, 0}, {'Y', false, 2}};
    h.counted = true;
    h.kills = 9;
    h.finals = 3;
    h.beds = 1;
    return h;
}

quests::View Quests() {
    using S = quests::Quest::Status;
    quests::View v;
    v.ready = true;
    v.quests = {
        {"First Win of the Day", "Win a game", false, S::Done, 1, 1},
        {"One More Game", "Play 2 games", false, S::Active, 1, 2},
        {"Bed Removal Co.", "Break 6 beds", false, S::Active, 4, 6},
        {"Weekly Bed Wars Wins", "Win 50 games", true, S::Active, 31, 50},
        {"Weekly Final Killer", "Get 250 final kills", true, S::NotStarted, 0, 250},
    };
    return v;
}

game::TabList Tab() {
    game::TabList t;
    t.visible = true;
    t.header = "\xC2\xA7" "bYou are playing on \xC2\xA7" "e\xC2\xA7" "lMC.HYPIXEL.NET";
    t.footer = "\xC2\xA7" "aRanks, Boosters & MORE! \xC2\xA7" "c\xC2\xA7" "lSTORE.HYPIXEL.NET";
    for (int i = 0; i < kCount; ++i) {
        game::TabPlayer p;
        p.name = kRows[i].name;
        const std::string code(kRows[i].team, 3);  // the section sign (2 bytes) and colour code
        p.formatted = code + "\xC2\xA7" "l" + kRows[i].team[3] + " " + code + kRows[i].name;
        p.health = i == 3 ? 6 : 20 - i;
        p.ping = 1;
        t.players.push_back(p);
    }
    return t;
}

std::vector<notify::Item> Notifications(unsigned long long now) {
    return {
        {notify::Kind::Tagged, "Mossbank is tagged", "Watcher: Blatant cheater", 0xFF5555, now - 1200, 1},
        {notify::Kind::Party, "Party of 3 joined", "Lobby now 9/16", 0xFFFF55, now - 600, 2},
    };
}

}  // namespace goose::ui::sample
