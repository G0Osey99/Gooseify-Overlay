#pragma once

namespace goose::render {
bool Install();     // hooks opengl32!wglSwapBuffers
void Uninstall();   // call only after ShutdownDone()
bool ShutdownDone();
bool MenuOpen();
}  // namespace goose::render
