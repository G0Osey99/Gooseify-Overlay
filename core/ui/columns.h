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
    unsigned modes = 7;  // where it means something: a bit per stats::GameMode
    bool In(stats::GameMode m) const { return modes >> (int)m & 1; }
};
const std::vector<Column>& All();
const Column* Find(const std::string& id);

// The user's columns for a mode, in the overlay or the tab list.
std::vector<std::string>& Configured(stats::GameMode mode, bool tab);
// The short overlay's: tags go next to the name, and only stars (or the title) and the mode's ratio are left.
std::vector<const Column*> Short(stats::GameMode mode);
// After a player's name, on the same line: the party icon, seconds until they respawn, and a line through the
// name if they're out. from: where the name started.
void NameMarks(const Row& r, const ImVec2& from);
// The columns to draw, in order: the configured list minus ones that can't show anything (MFKDR
// without an Urchin key, tags without any service key or note of your own, HP outside the tab list).
std::vector<const Column*> Visible(stats::GameMode mode, bool tab);
const char* Missing(const std::string& id);  // what a column still needs before it can show anything; null: nothing

// The mode the menu's Overlay page is showing: the one being played until another is picked there.
// Sample data follows it. Closing the menu goes back to the one being played.
stats::Playing Shown();
void Show(stats::GameMode mode);
void ShowPlayed();

// Draws a row's stats cells, after the caller has drawn the player's name in the row's first column.
void DrawCells(const Row& r, const std::vector<const Column*>& cols, const stats::Playing& now, bool menuOpen);
// The team stripe at the start of the current row, inside the panel's left padding.
void TeamStripe(char team);
ImVec4 TeamColor(char team);  // Minecraft's colour for a section-sign code
// Every column is right-aligned numbers except the tags and titles.
inline bool RightAligned(const Column& c) { return std::string(c.id) != "tags" && std::string(c.id) != "title"; }
// "Average 312 stars  2.41 FKDR   2 tagged   1 nicked": the lobby on one line.
void DrawSummary(const Summary& lobby, stats::GameMode mode);
// "Teams  R 3.21  B 1.04": each team's average FKDR (WLR in Duels) on one line, strongest first with a
// trophy, yours underlined.
void DrawTeams(const std::vector<Team>& teams, stats::GameMode mode);
// Why there are no stats, when it's the API key: one line instead of an error on every row.
void DrawKeyProblem();
float RowPaddingY();  // compact or comfortable

// The chooser: every column of a mode as a chip; click to show or hide, drag to reorder.
bool Chooser(const char* id, stats::GameMode mode, bool tab);

}  // namespace goose::ui::columns
