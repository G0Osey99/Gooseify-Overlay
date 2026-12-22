#pragma once

namespace goose::ui {
// Called every frame on the game thread between ImGui::NewFrame and ImGui::Render.
// overlayKeyDown: the overlay's own key (Config::overlayKey) is held, with nothing else using the keyboard.
void Draw(bool menuOpen, bool overlayKeyDown = false);
// Loads the fonts for this window height and the configured HUD sizes, and applies the theme. Call
// after ImGui::CreateContext, and again (between frames) whenever FontsNeedRebuild (theme.h) says so.
void InitFonts(int screenHeight, bool menuOnly = false);  // menuOnly: the launcher has no HUDs
// Esc while the menu is open: true when it's used here (leaving a text field, clearing the settings
// search, leaving the HUD editor); false means close the menu. Window thread; acted on next frame.
bool HandleEscape();
bool FontsNeedRebuild(int screenHeight);
}
