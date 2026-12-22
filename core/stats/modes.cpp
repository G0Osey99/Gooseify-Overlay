#include "stats/modes.h"

#include <algorithm>
#include <cctype>
#include <initializer_list>
#include <iterator>

#include <nlohmann/json.hpp>

namespace goose::stats {

using nlohmann::json;

namespace {

struct Duel {
    const char* id;
    const char* name;
    // Wins needed for a title, in halves of the usual amount: 2 is usual, 1 the longer duels, 4 overall.
    int halves;
    std::initializer_list<const char*> keys;   // Hypixel's modes: <key>_wins, <key>_losses...
    const char* streak;                        // the type's own winstreak fields: best_<streak>_winstreak
    std::initializer_list<const char*> words;  // how text names it
};

// Longer names first where one contains another ("bow spleef" before "bow").
const Duel kDuels[kDuelTypes] = {
    {"overall", "Overall", 4, {}, nullptr, {}},
    {"bridge", "Bridge", 1,
     {"bridge_duel", "bridge_doubles", "bridge_threes", "bridge_four", "bridge_2v2v2v2", "bridge_3v3v3v3", "capture_threes"},
     "bridge", {"bridge", "capture"}},
    {"skywars", "SkyWars", 2, {"sw_duel", "sw_doubles", "sw_four"}, "skywars", {"skywars", "sky wars", "sw"}},
    {"bedwars", "Bed Wars", 2, {"bedwars_two_one_duels", "bedwars_two_one_duels_rush"}, "bedwars", {"bedwars", "bed wars", "bed rush"}},
    {"megawalls", "Mega Walls", 1, {"mw_duel", "mw_doubles", "mw_four"}, "mega_walls", {"megawalls", "mega walls", "mw"}},
    {"spleef", "Spleef", 2, {"spleef_duel", "bowspleef_duel"}, "tnt_games", {"spleef", "bowspleef"}},
    {"nodebuff", "NoDebuff", 1, {"potion_duel"}, "no_debuff", {"nodebuff", "no debuff", "potion"}},
    {"uhc", "UHC", 2, {"uhc_duel", "uhc_doubles", "uhc_four", "uhc_meetup"}, "uhc", {"uhc"}},
    {"classic", "Classic", 2, {"classic_duel", "classic_doubles"}, "classic", {"classic"}},
    {"op", "OP", 2, {"op_duel", "op_doubles"}, "op", {"op"}},
    {"sumo", "Sumo", 2, {"sumo_duel"}, "sumo", {"sumo"}},
    {"blitz", "Blitz", 2, {"blitz_duel"}, nullptr, {"blitz"}},
    {"combo", "Combo", 2, {"combo_duel"}, "combo", {"combo"}},
    {"boxing", "Boxing", 1, {"boxing_duel"}, nullptr, {"boxing"}},
    {"parkour", "Parkour", 1, {"parkour_eight"}, nullptr, {"parkour"}},
    {"quake", "Quakecraft", 2, {"quake_duel"}, nullptr, {"quake", "quakecraft"}},
    {"arena", "Arena", 2, {"duel_arena"}, nullptr, {"arena"}},
    {"bow", "Bow", 2, {"bow_duel"}, "bow", {"bow"}},
};

const Duel& At(int type) { return kDuels[type > 0 && type < kDuelTypes ? type : 0]; }

int Num(const json& j, const std::string& key, int missing = 0) {
    if (!j.is_object()) return missing;
    const auto it = j.find(key);
    if (it == j.end() || !it->is_number()) return missing;
    return (int)std::clamp(it->get<double>(), 0.0, 2e9);
}

json Section(const json& stats, const char* name) {
    if (!stats.is_object()) return json::object();
    const auto it = stats.find(name);
    return it != stats.end() && it->is_object() ? *it : json::object();
}

const char* Roman(int n) {  // titles go up to L (50)
    static std::array<std::string, 51> made = [] {
        std::array<std::string, 51> out;
        static const std::pair<int, const char*> kParts[] = {{50, "L"}, {40, "XL"}, {10, "X"}, {9, "IX"},
                                                             {5, "V"},  {4, "IV"},  {1, "I"}};
        for (int i = 1; i <= 50; ++i)
            for (int left = i; const auto& [value, text] : kParts)
                for (; left >= value; left -= value) out[i] += text;
        return out;
    }();
    return made[std::clamp(n, 0, 50)].c_str();
}

}  // namespace

const char* Name(GameMode m) { return m == GameMode::SkyWars ? "SkyWars" : m == GameMode::Duels ? "Duels" : "Bed Wars"; }
const char* Id(GameMode m) { return m == GameMode::SkyWars ? "skywars" : m == GameMode::Duels ? "duels" : "bedwars"; }
GameMode ModeFromId(const std::string& id) {
    return id == "skywars" ? GameMode::SkyWars : id == "duels" ? GameMode::Duels : GameMode::Bedwars;
}

namespace {
struct BedwarsMode {
    const char* name;
    const char* key;  // before each of its figures
} constexpr kBedwars[kBedwarsModes] = {{"Overall", ""},           {"Solo", "eight_one"},     {"Doubles", "eight_two"},
                                       {"3v3v3v3", "four_three"}, {"4v4v4v4", "four_four"}, {"4v4", "two_four"}};
struct BedwarsField {
    int BedwarsRecord::*field;
    const char* id;
    const char* key;
} constexpr kBedwarsFields[] = {{&BedwarsRecord::finals, "finals", "_final_kills_bedwars"}, {&BedwarsRecord::finalDeaths, "finalDeaths", "_final_deaths_bedwars"},
                                {&BedwarsRecord::wins, "wins", "_wins_bedwars"},            {&BedwarsRecord::losses, "losses", "_losses_bedwars"},
                                {&BedwarsRecord::beds, "beds", "_beds_broken_bedwars"},     {&BedwarsRecord::bedsLost, "bedsLost", "_beds_lost_bedwars"},
                                {&BedwarsRecord::winstreak, "ws", "_winstreak"}};
}  // namespace

const char* BedwarsModeName(int mode) { return kBedwars[mode > 0 && mode < kBedwarsModes ? mode : 0].name; }

int BedwarsModeFrom(const std::string& text) {
    std::string s;
    for (unsigned char c : text) s += (char)std::tolower(c);
    while (!s.empty() && s.back() == ' ') s.pop_back();
    if (s.rfind("bedwars_", 0) == 0) s.erase(0, 8);
    if (s == "threes") return 3;
    if (s == "fours") return 4;
    for (int i = 1; i < kBedwarsModes; ++i) {
        std::string name = kBedwars[i].name;
        std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return (char)std::tolower(c); });
        if (s == name || s == kBedwars[i].key) return i;  // the whole of it: "Rush Doubles" is a Dream
    }
    return 0;
}

BedwarsStats ReadBedwarsModes(const json& stats) {
    const json bw = Section(stats, "Bedwars");
    BedwarsStats out;
    for (int i = 1; i < kBedwarsModes; ++i)
        for (const auto& f : kBedwarsFields) out[i].*f.field = Num(bw, std::string(kBedwars[i].key) + f.key, BedwarsRecord{}.*f.field);
    return out;
}

json ToJson(const BedwarsStats& s) {
    json out = json::object();
    for (int i = 1; i < kBedwarsModes; ++i) {
        if (s[i] == BedwarsRecord{}) continue;
        for (const auto& f : kBedwarsFields) out[kBedwars[i].key][f.id] = s[i].*f.field;
    }
    return out;
}

BedwarsStats BedwarsFromJson(const json& j) {
    BedwarsStats out;
    for (int i = 1; i < kBedwarsModes; ++i) {
        const json one = Section(j, kBedwars[i].key);
        for (const auto& f : kBedwarsFields) out[i].*f.field = Num(one, f.id, BedwarsRecord{}.*f.field);
    }
    return out;
}

std::string Title(const Playing& p) {
    if (p.mode == GameMode::Bedwars && p.bedwars) return std::string(Name(p.mode)) + " " + BedwarsModeName(p.bedwars);
    return p.mode == GameMode::Duels && p.duel ? std::string(DuelName(p.duel)) + " Duels" : Name(p.mode);
}
const char* RatioName(GameMode m) { return m == GameMode::SkyWars ? "KDR" : m == GameMode::Duels ? "WLR" : "FKDR"; }

const char* DuelId(int type) { return At(type).id; }
const char* DuelName(int type) { return At(type).name; }

int DuelTypeFrom(const std::string& text) {
    std::string words = " ";  // lower case, one space around each word
    for (unsigned char c : text) {
        if (std::isalnum(c)) words += (char)std::tolower(c);
        else if (words.back() != ' ') words += ' ';
    }
    if (words.back() != ' ') words += ' ';
    for (int i = 1; i < kDuelTypes; ++i)
        for (const char* w : kDuels[i].words)
            if (words.find(" " + std::string(w) + " ") != std::string::npos) return i;
    return 0;
}

DuelTitle TitleFor(int type, int wins) {
    struct Tier {
        const char* name;
        int wins, step, most;  // first at `wins`, the next number every `step`, up to `most`
        char color;
    };
    static const Tier kTiers[] = {
        {"Rookie", 50, 10, 5, '7'},          {"Iron", 100, 30, 5, 'f'},          {"Gold", 250, 50, 5, '6'},
        {"Diamond", 500, 100, 5, '3'},       {"Master", 1000, 200, 5, '2'},      {"Legend", 2000, 600, 5, '4'},
        {"Grandmaster", 5000, 1000, 5, 'e'}, {"Godlike", 10000, 3000, 5, '5'},   {"Celestial", 25000, 5000, 5, 'b'},
        {"Divine", 50000, 10000, 5, 'd'},    {"Ascended", 100000, 10000, 50, 'c'},
    };
    const long long halves = At(type).halves, have = 2LL * wins;
    const Tier* tier = nullptr;
    for (const Tier& t : kTiers)
        if (have >= t.wins * halves) tier = &t;
    if (!tier) return {};
    const int number = (int)std::min<long long>(tier->most, (have - tier->wins * halves) / (tier->step * halves) + 1);
    return {std::string(tier->name) + (number > 1 ? std::string(" ") + Roman(number) : ""), tier->color};
}

double SkyWarsLevel(long long xp) {
    // What each of the first levels costs; every one after them costs 5,000.
    constexpr int kEarly[] = {0,    10,   25,   50,   75,   100,  250,  500,  750, 1000,
                              1250, 1500, 1750, 2000, 2500, 3000, 3500, 4000, 4500};
    long long rest = (std::max)(xp, 0LL);
    double level = 0;
    for (const int cost : kEarly) {
        if (rest < cost) return level + (double)rest / cost;
        rest -= cost;
        level += 1;
    }
    return level + (double)rest / 5000.0;
}

namespace {
// Colour codes per prestige (every 100 levels): the bracket, four digits, the star, the bracket. Up to 5000 it's been
// compared with several open-source stats tools; the few players above that have two to go by.
constexpr const char* kPrestiges[] = {
    "7777777", "fffffff", "6666666", "bbbbbbb", "2222222", "3333333", "4444444", "ddddddd", "9999999", "5555555",
    "c6eabd5", "7ffff77", "7eeee67", "7bbbb37", "7aaaa27", "7333397", "7cccc47", "7dddd57", "7999917", "7555587",
    "87ff778", "ffee666", "66ffb33", "55dd6ee", "bbff778", "ffaa222", "44ccdd5", "eeff888", "aa2266e", "bb33991",
    "ee66cc4", "993366e", "c4774cc", "999dcc4", "2add552", "cc442aa", "aaab991", "44ccb33", "11955d1", "ccaa399",
    "55cc66e", "ee6cdd5", "193bf77", "0588550", "22ae65d", "ffbb333", "3bee6d5", "f4cc919", "55c6eb3", "2affaa2",
    "4459910", "4cc6ef4", "193bfe1", "5defed5", "3a282a3", "2aefbd5", "4cefec4", "4623958", "5c6fb39", "7087ff7",
    "cffffcf", "6efffb3", "efe66fe", "aeeeeaa", "bbcccaa", "33aafa3", "9ddddb9", "5ddddf5", "066eeff", "aaaa228",
    "3bbbbf3", "4c6ec6e", "2af2af8", "233bba2", "88888d8", "6622fff", "fff77c8", "dcccc6d", "87fffe8", "6f262f6",
    "2aaac42", "87fb391", "fffffaf", "8844cc8", "fdddaaf", "36666e3", "dffffed", "8666668", "444ccff", "9bbb339",
    "ddddd58", "0c66cc4", "2dddda2", "f8888ff", "e648888", "008877f", "eee00e0", "dddeebe", "0888880", "87fffef",
    "9bfffc4",
};

// The section sign and a colour code, unless the text is that colour already.
void Color(std::string& out, char& current, char code) {
    if (code != current) out += std::string("\xC2\xA7") + code;
    current = code;
}
}  // namespace

std::string BedwarsLevelText(int level) {
    level = (std::max)(level, 0);
    const std::string colors = kPrestiges[(std::min)(level / 100, (int)std::size(kPrestiges) - 1)];
    const std::string digits = std::to_string(level);
    const char* star = level < 1100 ? "\xE2\x9C\xAB" : level < 2100 ? "\xE2\x9C\xAA" : level < 3100 ? "\xE2\x9A\x9D" : "\xE2\x9C\xA5";
    std::string out;
    char current = 0;
    Color(out, current, colors[0]);
    out += '[';
    for (size_t i = 0; i < digits.size(); ++i) {
        Color(out, current, colors[(std::min)(i + 1, (size_t)4)]);
        out += digits[i];
    }
    Color(out, current, colors[5]);
    out += star;
    Color(out, current, colors[6]);
    return out + ']';
}

std::string SkyWarsLevelText(const SkyWarsStats& s) {
    return s.shown.empty() ? "\xC2\xA7" "7[" + std::to_string((int)s.stars) + "\xE2\x9C\xAF]" : s.shown;
}

SkyWarsStats ReadSkyWars(const json& stats) {
    const json sw = Section(stats, "SkyWars");
    SkyWarsStats s;
    const auto xp = sw.find("skywars_experience");
    s.stars = SkyWarsLevel(xp != sw.end() && xp->is_number() ? (long long)xp->get<double>() : 0);
    // Hypixel's own number, when it's there, beats counting: "§b24✯" (the emblem comes after it).
    if (const auto shown = sw.find("levelFormatted"); shown != sw.end() && shown->is_string()) {
        const std::string text = shown->get<std::string>();
        std::string digits;
        for (size_t i = 0; i < text.size(); ++i) {
            if ((unsigned char)text[i] == 0xC2 && i + 2 < text.size() && (unsigned char)text[i + 1] == 0xA7) i += 2;
            else if (std::isdigit((unsigned char)text[i])) digits += text[i];
            else if (!digits.empty()) break;
        }
        if (!digits.empty() && digits.size() < 7) {
            if (std::stoi(digits) != (int)s.stars) s.stars = std::stoi(digits);
            const auto bracketed = sw.find("levelFormattedWithBrackets");
            s.shown = bracketed != sw.end() && bracketed->is_string() ? bracketed->get<std::string>() : text;
            while (!s.shown.empty() && s.shown.back() == ' ') s.shown.pop_back();
        }
    }
    s.all = {Num(sw, "wins"), Num(sw, "losses"), Num(sw, "kills"), Num(sw, "deaths")};
    return s;
}

DuelsStats ReadDuels(const json& stats) {
    const json d = Section(stats, "Duels");
    DuelsStats out;
    for (int i = 0; i < kDuelTypes; ++i) {
        const Duel& duel = kDuels[i];
        Record& r = out.types[i];
        if (i == 0) {
            r = {Num(d, "wins"),   Num(d, "losses"),
                 Num(d, "kills"),  Num(d, "deaths"),
                 Num(d, "current_winstreak", -1), Num(d, "best_overall_winstreak", -1)};
        } else {
            for (const char* key : duel.keys) {
                const std::string k = key;
                r.wins += Num(d, k + "_wins");
                r.losses += Num(d, k + "_losses");
                // The Bridge counts its kills under names of its own.
                r.kills += Num(d, k + "_bridge_kills", Num(d, k + "_kills"));
                r.deaths += Num(d, k + "_bridge_deaths", Num(d, k + "_deaths"));
                r.bestWinstreak = (std::max)(r.bestWinstreak, Num(d, "best_winstreak_mode_" + k, -1));
                // Only right for the whole type when it has a single mode.
                if (duel.keys.size() == 1) r.winstreak = Num(d, "current_winstreak_mode_" + k, -1);
            }
            if (std::string(duel.id) == "bedwars") {  // these have totals too
                r.wins = (std::max)(r.wins, Num(d, "wins_bedwars"));
                r.losses = (std::max)(r.losses, Num(d, "losses_bedwars"));
                r.kills = (std::max)(r.kills, Num(d, "kills_bedwars"));
                r.deaths = (std::max)(r.deaths, Num(d, "deaths_bedwars"));
            }
            if (duel.streak) {
                const std::string s = duel.streak;
                r.bestWinstreak = (std::max)(r.bestWinstreak, Num(d, "best_" + s + "_winstreak", -1));
                r.winstreak = Num(d, "current_" + s + "_winstreak", r.winstreak);
            }
        }
        if (!r.wins) r.winstreak = r.bestWinstreak = 0;  // no wins, so there's nothing hidden
    }
    return out;
}

json ToJson(const Record& r) { return json::array({r.wins, r.losses, r.kills, r.deaths, r.winstreak, r.bestWinstreak}); }

Record RecordFromJson(const json& j) {
    Record r;
    int* const fields[] = {&r.wins, &r.losses, &r.kills, &r.deaths, &r.winstreak, &r.bestWinstreak};
    if (j.is_array())
        for (size_t i = 0; i < std::size(fields) && i < j.size(); ++i)
            if (j[i].is_number_integer()) *fields[i] = j[i].get<int>();
    return r;
}

json ToJson(const DuelsStats& d) {
    json out = json::object();
    for (int i = 0; i < kDuelTypes; ++i)
        if (d.types[i].Games() || d.types[i].kills || d.types[i].deaths) out[DuelId(i)] = ToJson(d.types[i]);
    return out;
}

DuelsStats DuelsFromJson(const json& j) {
    DuelsStats d;
    for (int i = 0; i < kDuelTypes; ++i) {
        d.types[i].winstreak = d.types[i].bestWinstreak = 0;  // never played
        if (j.is_object() && j.contains(DuelId(i))) d.types[i] = RecordFromJson(j[DuelId(i)]);
    }
    return d;
}

}  // namespace goose::stats
