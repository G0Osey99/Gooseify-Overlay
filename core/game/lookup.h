#pragma once
#include <string>

// Players looked up for a line in chat: /gs <name>, and whoever invites you to a party. Game thread only.
namespace goose::lookup {

// Looks the player up and prints their card in your chat (nobody else sees it) once it's there.
void Card(const std::string& name);
// What was typed after /gs: a name, or nothing usable (says how it's used).
void Command(const std::string& name);
// Someone invited you to a party (leader: whose it is, if not their own): prints their Bed Wars stats and
// tags, and notifies you unless they're under the minimum set in the menu. Answering is left to you.
void Invite(const std::string& from, const std::string& leader);
void Mention(const std::string& from);  // someone said your name in chat: prints a line with their stats
void Tick();  // prints what has arrived

}  // namespace goose::lookup
