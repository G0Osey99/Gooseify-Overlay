#pragma once

namespace goose::render {
bool Install();     // hooks opengl32!wglSwapBuffers; frames only pass through until Begin()
void Begin();       // everything the frames need is running
void Uninstall();   // call only after ShutdownDone()
bool ShutdownDone();  // Gooseify is out of the frame; what's left of the hook only passes frames on
bool SafeToFree();   // false if our window hook couldn't be removed: the DLL must stay loaded
bool MenuOpen();
}  // namespace goose::render
