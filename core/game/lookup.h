#pragma once
#include <string>

// Players looked up for a line in chat: /gs <name>. Game thread only.
namespace goose::lookup {

// Looks the player up and prints their card in your chat (nobody else sees it) once it's there.
void Card(const std::string& name);
// What was typed after /gs: a name, or nothing usable (says how it's used).
void Command(const std::string& name);
void Tick();  // prints what has arrived

}  // namespace goose::lookup
