#pragma once
#include <string>

// AutoGG / AutoGL and auto requeue. Each sends at most one line per game, and only what you
// turned on in the menu. Everything here is thread-safe; Tick runs on the game thread.
namespace goose::autoplay {

void GameStarted();    // "Protect your bed..." line; in SkyWars and Duels, pregame lobby to game
void GameEnded();      // the end-of-game summary
void Eliminated();     // "You have been eliminated!"
void LeftServer();     // "Sending you to ..." line: whatever was pending is for the old server
void SetMenuOpen(bool open);  // opening it drops a pending requeue, and none is made while it's open

// A chat line that may be the answer to /locraw. True if it was, and Gooseify asked for it, so
// the caller can hide it from chat.
bool OnLocraw(const std::string& plain);

void Tick();  // game thread, once per frame

// For the menu: the current mode as /play takes it ("bedwars_eight_one"), and a readable name.
std::string Mode();
std::string ModeName(const std::string& mode);

}  // namespace goose::autoplay
