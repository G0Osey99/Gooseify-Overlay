#pragma once
#include <string>
#include <unordered_set>
#include <vector>

#include "game/chat.h"

// Reading Hypixel's text: chat lines, the sidebar, trap announcements. Pure functions with no game
// or Windows dependencies, so the unit tests (tests/) can run them anywhere.
namespace goose::chat {

// The sender of a player chat line ("[150✫] [MVP+] Name: hi" -> "Name"), or "" for server lines.
std::string ChatSender(const std::string& plain);
// Party, guild and direct messages. Hypixel shows real names in these even in pregame lobbies.
bool PrivateChat(const std::string& plain);

// Hub, pregame or game from the sidebar's lines (colour codes and non-ASCII removed). serverId
// gets the id from the date line ("12/21/26 m181CJ" -> "m181CJ") when there is one. Pregame and game
// mean Bed Wars: with another game's title it's a hub. An empty title (unreadable) isn't held against it.
Place ClassifySidebar(const std::vector<std::string>& lines, std::string& serverId, const std::string& title = {});

// The colour code of a team-formatted name ("§c§lR §cName" -> 'c'): its first colour code, or 0.
char TeamColorCode(const std::string& formatted);
// Its team letter ("§c§lR §cName" -> 'R'), so the team doesn't rest on colour alone; 0 if none.
char TeamLetter(const std::string& formatted);

// Tells players from NPCs in a game's tab list. For its first seconds a game also lists its shop NPCs,
// under random names. Every player has a team letter before their name and the NPCs don't.
class TeamRoster {
public:
    void Clear() { players_.clear(); }  // a new game
    bool Known() const { return !players_.empty(); }  // teams have been given out
    void See(const std::string& name, char letter) {
        if (letter) players_.insert(name);
    }
    // Before teams are given out, everyone may be a player. Someone who had a team this game stays one
    // without it (eliminated and watching).
    bool IsPlayer(const std::string& name, char letter, const std::string& self) const {
        return letter || players_.empty() || name == self || players_.count(name) > 0;
    }

private:
    std::unordered_set<std::string> players_;
};

// Trap announcements, given the line or title in lower case. Buying a trap mentions it too; only
// "set off" / "triggered" mean it went off.
bool TrapWentOff(const std::string& lower);
std::string TrapName(const std::string& lower);  // "Alarm Trap (...)", or "" if it doesn't say

}  // namespace goose::chat
