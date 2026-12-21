#pragma once
#include <optional>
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

// What's typed in chat, if it's Gooseify's lookup command: "/gs Name" gives "Name", and "/gs" or something
// that can't be a name gives "". Nothing for any other text.
std::optional<std::string> LookupCommand(const std::string& typed);

// A party invite: "[MVP+] Name has invited you to join their party!", or "... join [VIP] Leader's party!"
// from someone in it. Hypixel puts it between lines of dashes in one message.
struct PartyInvite {
    std::string from;
    std::string leader;  // "" when it's their own party
};
std::optional<PartyInvite> ReadPartyInvite(const std::string& plain);

// What the sidebar says, from its lines and title (colour codes and non-ASCII removed).
struct Sidebar {
    Place place = Place::Unknown;
    stats::GameMode mode = stats::GameMode::Bedwars;  // also in that mode's lobby; Bed Wars anywhere else
    int duel = 0;          // stats::DuelName's number, 0 when it doesn't say
    std::string serverId;  // from the date line: "12/21/26 m181CJ" -> "m181CJ"
};
// Pregame and game are Bed Wars, SkyWars or Duels; any other game reads as a hub. An empty title
// (unreadable) is taken for Bed Wars unless the lines say otherwise.
Sidebar ReadSidebar(const std::vector<std::string>& lines, const std::string& title = {});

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
