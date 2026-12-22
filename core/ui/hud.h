#pragma once
#include <string>
#include <vector>

#include "config.h"
#include "imgui.h"

// The one HUD component every HUD uses: a panel placed by its layout (anchored to the nearest screen
// corner), a header (icon, title, detail), rows, and an empty state. Also the HUD editor, where HUDs
// are dragged with snapping and given their own size and opacity, and layout profiles.
namespace goose::ui::hud {

enum Id { Overlay, Session, Game, Quests, Notify, Count };

struct Spec {
    const char* key;         // in config.json
    const char* name;        // in the editor and menu
    const char* title;       // in the HUD's header
    const char* icon;        // icons.h
    const char* legacyName;  // the ImGui window name it had before layouts (positions are read from imgui.ini once)
    HudLayout layout;        // where it starts
};
const Spec& Get(Id id);
HudLayout& Layout(Id id);  // created from the defaults (or an old imgui.ini position) on first use
bool& Visible(Id id);      // the HUD's on/off setting

// A HUD panel. hasData: there is live data to show. Returns false when the panel is collapsed or
// off-screen; call End either way. Inside, Sample() says whether to draw sample data (in the editor,
// and while the menu is open with nothing live to show, so settings can be seen right away).
bool Begin(Id id, bool menuOpen, bool hasData);
bool Sample();
void Header(const std::string& detail = {}, const char* title = nullptr);  // title: instead of the HUD's own
void Empty(const char* text);  // what will appear, and when
void End();
// Where the HUD was last frame (for HUDs that place more windows around themselves).
ImVec2 LastPos(Id id);
ImVec2 LastSize(Id id);
// Where a HUD of this size sits under its layout (top-left, in pixels).
ImVec2 PlacedPos(Id id, ImVec2 size);
// For a stack of windows running down (or up) the screen: y moved past any other HUD that a window of
// this size at x, y would cover. y is its top edge, or its bottom edge going up.
float PastOthers(Id id, float x, float y, ImVec2 size, bool up);
// Extra windows a HUD places itself (each notification), with the same panel look as Begin and the
// HUD's size and opacity. pivot as in ImGui::SetNextWindowPos. Call EndExtra either way.
bool BeginExtra(Id id, const char* name, ImVec2 pos, ImVec2 pivot, float alpha);
void EndExtra();

// The editor: the game dimmed, every HUD shown with sample data and draggable. Turned off when the
// menu closes. Draw: Backdrop before the HUDs, Chrome after.
bool Editing();
const char* MenuPage(Id id);  // the menu page with this HUD's settings
void SetEditing(bool on);
void EditorBackdrop();
void EditorChrome();

// Layout profiles: built-in ones first, then the user's.
std::vector<std::string> ProfileNames();
bool IsBuiltInProfile(const std::string& name);
void ApplyProfile(const std::string& name);
void SaveProfile(const std::string& name);  // the current layout and visibility; replaces one with that name
void DeleteProfile(const std::string& name);
// Applying, replacing and deleting a profile can each be undone, until the next one.
std::string UndoText();  // what would be undone, e.g. "Applied Streaming"; empty when there's nothing
void Undo();

float MaxScale();  // the largest per-HUD size, so fonts are made big enough for it

}  // namespace goose::ui::hud
