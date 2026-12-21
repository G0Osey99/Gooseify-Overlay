#pragma once
#include <vector>

#include "game/game.h"
#include "stats/hypixel.h"

// The player tables' rows: their order and the per-team averages. Nothing here draws, so the unit
// tests can run it.
namespace goose::ui::columns {

// One row's player. tab is null in the overlay.
struct Row {
    const stats::BedwarsStats* s;
    const game::TabPlayer* tab = nullptr;
    char team = 0;     // section-sign colour code, 0 when unknown
    char letter = 0;   // the team's letter, drawn before the name so the team isn't colour alone
    bool self = false;
    int seen = 0;      // earlier games together
};

// Sorts by mode (Config::overlaySort): 0 team, 1 FKDR, 2 stars, 3 tagged first. Nicks come ahead of
// known players, since they could be anyone; players without stats yet come last.
void Sort(std::vector<Row>& rows, int mode);

struct Team {
    char team = 0, letter = 0;
    int players = 0, known = 0;  // known: with stats, so in the average
    double fkdr = 0;             // average of the known players'
    bool self = false;           // yours
};
// The biggest threat first. Empty unless some team has more than one player: with teams of one it
// would only repeat the table.
std::vector<Team> Teams(const std::vector<Row>& rows);

}  // namespace goose::ui::columns
