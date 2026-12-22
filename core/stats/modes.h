#pragma once
#include <array>
#include <string>

#include <nlohmann/json_fwd.hpp>

// SkyWars and Duels figures: levels, duel types and titles, and reading them from Hypixel's reply.
// Pure, so the unit tests can run it. Bed Wars' own are in hypixel.h.
namespace goose::stats {

enum class GameMode { Bedwars, SkyWars, Duels };
constexpr int kGameModes = 3;
const char* Name(GameMode m);  // "Bed Wars"
const char* Id(GameMode m);    // "bedwars", as saved in files
GameMode ModeFromId(const std::string& id);  // Bed Wars for anything unknown

// What is being played, and so which of a player's figures to show.
struct Playing {
    GameMode mode = GameMode::Bedwars;
    int duel = 0;  // the duel type (DuelName) in Duels
    bool operator==(const Playing&) const = default;
};
std::string Title(const Playing& p);          // "Bed Wars", "SkyWars", "Bridge Duels", "Duels"
const char* RatioName(GameMode m);            // the ratio that says most in it: "FKDR", "KDR", "WLR"

struct Record {
    int wins = 0, losses = 0, kills = 0, deaths = 0;
    int winstreak = -1, bestWinstreak = -1;  // -1: hidden, or the mode has none (SkyWars)
    double Wlr() const { return losses ? (double)wins / losses : wins; }
    double Kdr() const { return deaths ? (double)kills / deaths : kills; }
    int Games() const { return wins + losses; }
    bool operator==(const Record&) const = default;
};

struct SkyWarsStats {
    double stars = 0;  // the level; its fraction is the progress to the next
    Record all;
    std::string shown = {};  // the same as Hypixel writes it, colours and emblem included: "\u00a7b[24\u272f]"
};

// A Bed Wars level as Hypixel shows it by default, in its prestige's colours: "\u00a7f[100\u272b]" (section-sign codes).
std::string BedwarsLevelText(int level);
// The same for a SkyWars level: Hypixel's own text, or plain grey if it sent none.
std::string SkyWarsLevelText(const SkyWarsStats& s);

// Duel types, each with all of its sizes together (Bridge is 1v1, doubles, 3v3...), which is how
// Hypixel gives titles. 0 is every duel together.
constexpr int kDuelTypes = 18;
struct DuelsStats {
    std::array<Record, kDuelTypes> types;
    const Record& Of(int type) const { return types[type > 0 && type < kDuelTypes ? type : 0]; }
};
const char* DuelId(int type);    // "bridge", as saved in files; "overall" for 0
const char* DuelName(int type);  // "Bridge"; "Overall" for 0
// The duel type a sidebar line or /locraw mode names ("Bridge Doubles", "DUELS_SW_DUEL"); 0 if none.
int DuelTypeFrom(const std::string& text);

struct DuelTitle {
    std::string text;  // "Legend III"; empty below the first title
    char color = '7';  // section-sign colour code
};
DuelTitle TitleFor(int type, int wins);

// SkyWars level from Hypixel's skywars_experience value.
double SkyWarsLevel(long long experience);

// From the player's "stats" object. Missing or odd values count as 0.
SkyWarsStats ReadSkyWars(const nlohmann::json& stats);
DuelsStats ReadDuels(const nlohmann::json& stats);

// For the disk cache and the session file.
nlohmann::json ToJson(const Record& r);
Record RecordFromJson(const nlohmann::json& j);
nlohmann::json ToJson(const DuelsStats& d);
DuelsStats DuelsFromJson(const nlohmann::json& j);

}  // namespace goose::stats
