#pragma once
#include <map>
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

// Plain ASCII from a sidebar line. The tick and cross of a team's bed become '+' and 'x'; other symbols go.
std::string SidebarText(const std::string& line);

// What the sidebar says, from its lines and title (SidebarText).
struct Sidebar {
    Place place = Place::Unknown;
    stats::GameMode mode = stats::GameMode::Bedwars;  // also in that mode's lobby; Bed Wars anywhere else
    int duel = 0;          // stats::DuelName's number, 0 when it doesn't say
    std::string serverId;  // from the date line: "12/21/26 m181CJ" -> "m181CJ"
    // Bed Wars only:
    int teams = 0;            // in the game
    int diamondTier = 0, emeraldTier = 0;  // 1 to 3, from the next event ("Emerald II in 3:20"); 0 if it doesn't say
    bool teamMode = false;    // more than one player a team (known in the pregame lobby)
    bool foreign = false;     // a game or pregame lobby in a language Gooseify can't read
    struct Team {
        char letter = 0;
        bool bed = false;
        int left = 0;  // players still in, once the bed is gone; 0: out, or the bed still stands
        bool yours = false;
    };
    std::vector<Team> beds;  // each team's line, those that say
    std::string event;       // the next one: "Emerald II"; "" if it doesn't say
    int eventIn = -1;        // seconds until it
    int gameTime = -1;       // seconds since the start, going by the event; -1: can't be told
    int bedwars = 0;         // stats::BedwarsModeName's number, from a pregame lobby; 0 if it doesn't say
    // Hypixel doesn't count it towards your stats: a Dream, or a private game.
    bool dream = false, privateGame = false;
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

// What may be sent to the server as chat: without colour codes and control characters, which it disconnects
// you for, or characters Java's strings take differently (emoji); at most the 100 bytes it takes. "" if nothing is left.
std::string Sendable(const std::string& utf8);

// Trap announcements, given the line or title in lower case. Buying a trap mentions it too; only
// "set off" / "triggered" mean it went off.
bool TrapWentOff(const std::string& lower);
std::string TrapName(const std::string& lower);  // "Alarm Trap (...)", or "" if it doesn't say
std::string TrapSetOffBy(const std::string& plain);  // "Bob from Red team" or "Red team"; "" if it doesn't say

// Whether a line is the server's own. Anyone can type what the server says, but then it has "name: " first.
bool ServerLine(const std::string& plain);
// The summary at the end of a duel: "Bridge Duel - 05:31", or "WINNER!" next to a name.
bool DuelEnded(const std::string& plain);

// "mini12A" and "m12A" are one server: the first from "Sending you to", the second from the sidebar.
std::string ShortServer(const std::string& server);

// A line of latest.log as UTF-8. Java writes it in Windows' own code page on some set-ups, where the
// colour-code sign is a single byte.
std::string FromLog(const std::string& raw);

// Everyone who has been in the current game. The tab list drops players while they're dead, but they're
// still in the game.
class GameRoster {
public:
    void Clear() { players_.clear(); }
    // now: the tab list. Returns the whole roster, by name.
    std::vector<stats::LobbyPlayer> See(const std::vector<stats::LobbyPlayer>& now);
    bool Away(const std::string& name) const;  // in the game, but not in the last list

private:
    struct Seen {
        std::string uuid;
        int times = 0;
        bool here = false;
    };
    std::map<std::string, Seen> players_;
};

}  // namespace goose::chat
