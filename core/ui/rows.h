#pragma once
#include <string>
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
    bool out = false;  // eliminated
    int respawn = 0;   // back in this many seconds; 0: not waiting
    bool party = false;  // in your party
};

// Sorts by order (Config::overlaySort): 0 team, 1 the mode's ratio, 2 stars (wins in Duels), 3 tagged
// first. Nicks come ahead of known players, since they could be anyone; players without stats yet come last.
void Sort(std::vector<Row>& rows, int order, const stats::Playing& now = {});

// Sort, without the rows jumping about while stats come in: the order holds for a couple of seconds at a
// time until nobody is loading, with newcomers at the end. A new order or mode applies at once.
class SteadyOrder {
public:
    void Sort(std::vector<Row>& rows, int order, const stats::Playing& now, unsigned long long ms);

private:
    std::vector<std::string> names_;
    int order_ = -1, mode_ = -1, duel_ = -1;
    unsigned long long at_ = 0;
};

struct Team {
    char team = 0, letter = 0;
    int players = 0, known = 0;  // known: with stats, so in the average
    double ratio = 0;            // average of the known players' (FKDR; WLR in Duels)
    bool self = false;           // yours
    double experience = 0;       // average stars (wins in Duels)
    double strength = 0;         // average of ratio squared times experience: long experience at a poor ratio counts for little
    bool strongest = false;      // the best team still in, once nobody's stats are still loading
    bool live = false;           // the sidebar says how it's doing:
    bool bed = false;
    int left = 0;                // players, once the bed is gone
    bool Out() const { return live && !bed && left <= 0; }
};
// The biggest threat (strength) first, eliminated teams last. state: what the sidebar says of each team in Bed
// Wars. Without it, empty unless some team has more than one player: with teams of one it would only repeat the
// table, so there the averages are left out (known is 0). Empty in SkyWars too, where every enemy has the same colour.
std::vector<Team> Teams(const std::vector<Row>& rows, const stats::Playing& now = {}, const std::vector<game::TeamState>& state = {});

// The lobby at a glance, without you in it.
struct Summary {
    int players = 0, known = 0;         // known: with stats, so in the averages
    double ratio = 0, experience = 0;   // averages: FKDR and stars (KDR in SkyWars; WLR and wins in Duels)
    int tagged = 0, nicked = 0;         // tagged: with a verified warning, or your own "avoid"
};
Summary Summarize(const std::vector<Row>& rows, const stats::Playing& now = {});

}  // namespace goose::ui::columns
