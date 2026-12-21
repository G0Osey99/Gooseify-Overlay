#pragma once
#include <string>
#include <vector>

#include "game/game.h"
#include "imgui.h"
#include "stats/hypixel.h"
#include "ui/rows.h"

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

// Draws a row's stats cells, after the caller has drawn the player's name in the row's first column.
void DrawCells(const Row& r, const std::vector<const Column*>& cols, bool menuOpen);
// The team stripe at the start of the current row, inside the panel's left padding.
void TeamStripe(char team);
ImVec4 TeamColor(char team);  // Minecraft's colour for a section-sign code
// Every column is right-aligned numbers except the tags.
inline bool RightAligned(const Column& c) { return std::string(c.id) != "tags"; }
// "Teams  R 3.21  B 1.04": each team's average FKDR on one line, yours underlined.
void DrawTeams(const std::vector<Team>& teams);
// Why there are no stats, when it's the API key: one line instead of an error on every row.
void DrawKeyProblem();
float RowPaddingY();  // compact or comfortable

// The chooser: every column as a chip; click to show or hide, drag to reorder.
bool Chooser(const char* id, std::vector<std::string>& configured, bool tab);

}  // namespace goose::ui::columns
