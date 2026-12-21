#pragma once
#include <string>
#include <vector>

#include "game/game.h"
#include "imgui.h"
#include "stats/hypixel.h"

// The player tables (the overlay and Gooseify's tab list): which columns exist, how each cell is
// drawn, the loading / nicked / error states, team stripes, and the column chooser.
namespace goose::ui::columns {

struct Column {
    const char* id;      // in config.json
    const char* header;  // in the table
    const char* name;    // in the chooser
    bool tabOnly = false;
};
const std::vector<Column>& All();
const Column* Find(const std::string& id);

// The columns to draw, in order: the configured list minus ones that can't show anything (MFKDR
// without an Urchin key, tags without any service key, HP outside the tab list).
std::vector<const Column*> Visible(const std::vector<std::string>& configured, bool tab);

// One row's player. tab is null in the overlay.
struct Row {
    const stats::BedwarsStats* s;
    const game::TabPlayer* tab = nullptr;
    char team = 0;     // section-sign colour code, 0 when unknown
    char letter = 0;   // the team's letter, drawn before the name so the team isn't colour alone
    bool self = false;
    int seen = 0;      // earlier games together
};

// Draws a row's stats cells, after the caller has drawn the player's name in the row's first column.
void DrawCells(const Row& r, const std::vector<const Column*>& cols, bool menuOpen);
// The team stripe at the start of the current row, inside the panel's left padding.
void TeamStripe(char team);
ImVec4 TeamColor(char team);  // Minecraft's colour for a section-sign code
// Sorts by the configured order (team, FKDR, stars, tagged first); players without stats last.
void Sort(std::vector<Row>& rows);
float RowPaddingY();  // compact or comfortable

// The chooser: every column as a chip; click to show or hide, drag to reorder.
bool Chooser(const char* id, std::vector<std::string>& configured, bool tab);

}  // namespace goose::ui::columns
