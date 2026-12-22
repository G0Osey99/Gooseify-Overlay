#pragma once
struct ImDrawData;

namespace goose::render {
// Draws ImGui's frame and leaves the game's OpenGL state as it was, without reading any of it back.
void DrawFrame(const ImDrawData* data);
}  // namespace goose::render
