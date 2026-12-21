#pragma once
#include <string>
#include <vector>

// Reacts to Hypixel chat lines and keeps the current lobby. Fed by one source at a time:
// the game's own chat list (JNI) when it resolves, otherwise latest.log.
namespace goose::chat {

enum class Source { Log, Game };

void OnMessage(const std::string& text);  // colour codes are stripped here
std::vector<std::string> Players();        // current lobby, in /who order

void SetSource(Source s);
Source CurrentSource();
const char* Name(Source s);

std::string StripColors(const std::string& s);

}  // namespace goose::chat
