#pragma once
#include <string>
#include <vector>

#include "auto_inject.h"

// Finding running games, and loading gooseify.dll into one.
namespace launcher {

std::vector<Game> FindGames();
bool Loaded(unsigned long pid);  // Gooseify is running in it

struct Outcome {
    bool ok = false;
    std::string message;  // what happened, for the player
};
Outcome Inject(unsigned long pid);  // blocks, for over a minute at worst: not for the window's thread
Outcome Unload(unsigned long pid);  // asks; the game does it within a frame or two

bool DllMissing();
void DeleteOldCopies();  // of the DLL, that earlier injections left in %TEMP%

}  // namespace launcher
