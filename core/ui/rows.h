#pragma once
#include <vector>

#include "game/game.h"
#include "stats/hypixel.h"

// The player tables' rows: their order and the per-team averages. Nothing here draws, so the unit
// tests can run it.
namespace goose::ui::columns {

// One row's player. tab is null in the overlay.
struct Row {
    const stats::PlayerStats* s;
    const game::TabPlayer* tab = nullptr;
    char team = 0;     // section-sign colour code, 0 when unknown
    char letter = 0;   // the team's letter, drawn before the name so the team isn't colour alone
    bool self = false;
    int seen = 0;      // earlier games together
    bool away = false; // dead, watching or gone: still in the game, not in its tab list
};

// Sorts by order (Config::overlaySort): 0 team, 1 the mode's ratio, 2 stars (wins in Duels), 3 tagged
// first. Nicks come ahead of known players, since they could be anyone; players without stats yet come last.
void Sort(std::vector<Row>& rows, int order, const stats::Playing& now = {});

struct Team {
    char team = 0, letter = 0;
    int players = 0, known = 0;  // known: with stats, so in the average
    double ratio = 0;            // average of the known players' (FKDR; WLR in Duels)
    bool self = false;           // yours
    double experience = 0;       // average stars (wins in Duels)
    double strength = 0;         // average of ratio squared times experience: long experience at a poor ratio counts for little
    bool strongest = false;      // the lobby's best team, once nobody's stats are still loading
};
// The biggest threat (strength) first. Empty unless some team has more than one player: with teams of one it
// would only repeat the table. Empty in SkyWars too, where every enemy has the same colour.
std::vector<Team> Teams(const std::vector<Row>& rows, const stats::Playing& now = {});

// The lobby at a glance, without you in it.
struct Summary {
    int players = 0, known = 0;         // known: with stats, so in the averages
    double ratio = 0, experience = 0;   // averages: FKDR and stars (KDR in SkyWars; WLR and wins in Duels)
    int tagged = 0, nicked = 0;         // tagged: with a verified warning, or your own "avoid"
};
Summary Summarize(const std::vector<Row>& rows, const stats::Playing& now = {});

}  // namespace goose::ui::columns
