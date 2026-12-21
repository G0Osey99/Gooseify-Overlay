#pragma once
#include <windows.h>

namespace goose {
// Runs on its own thread after injection; returns only by unloading the DLL.
void Run(HMODULE self);
void RequestUnload();
bool UnloadRequested();
void OpenPage(const wchar_t* url);  // in the browser. Only ever our own fixed addresses
}  // namespace goose
