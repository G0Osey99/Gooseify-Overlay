#pragma once

namespace goose::ui {
// Called every frame on the game thread between ImGui::NewFrame and ImGui::Render.
void Draw(bool menuOpen);
// Loads the fonts for this window height and the configured HUD sizes, and applies the theme. Call
// after ImGui::CreateContext, and again (between frames) whenever FontsNeedRebuild (theme.h) says so.
void InitFonts(int screenHeight);
bool FontsNeedRebuild(int screenHeight);
}
