#pragma once

namespace goose::ui {
// Called every frame on the game thread between ImGui::NewFrame and ImGui::Render.
void Draw(bool menuOpen);
// Loads the fonts and applies the theme; call once after ImGui::CreateContext, before the first frame.
void InitFonts(int screenHeight);
}
