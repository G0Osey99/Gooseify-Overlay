#pragma once
#include <windows.h>

namespace goose {
// Runs on its own thread after injection; returns only by unloading the DLL.
void Run(HMODULE self);
void RequestUnload();
bool UnloadRequested();
}  // namespace goose
