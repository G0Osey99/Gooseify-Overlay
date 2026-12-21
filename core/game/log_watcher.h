#pragma once
#include <string>
#include <vector>

// Follows the game's latest.log and passes chat lines to goose::chat.
// Fallback for when the game's own chat list can't be read through JNI.
namespace goose::logwatch {

void Start();
void Stop();

std::string ActivePath();            // the latest.log being followed, or empty
void SetPathOverride(const std::string& path);

}  // namespace goose::logwatch
