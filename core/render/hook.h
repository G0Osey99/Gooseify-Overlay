#pragma once

namespace goose::render {
bool Install();     // hooks opengl32!wglSwapBuffers
void Uninstall();   // call only after ShutdownDone()
bool ShutdownDone();
bool SafeToFree();   // false if our window hook couldn't be removed: the DLL must stay loaded
bool MenuOpen();
}  // namespace goose::render
