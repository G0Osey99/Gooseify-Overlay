#pragma once

namespace goose::ui {
// Called every frame on the game thread between ImGui::NewFrame and ImGui::Render.
void Draw(bool menuOpen);
}
