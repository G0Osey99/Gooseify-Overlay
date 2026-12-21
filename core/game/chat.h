#pragma once
#include <string>
#include <vector>

#include "stats/hypixel.h"

// Reacts to Hypixel chat lines and keeps the current lobby. Fed by one source at a time:
// the game's own chat list (JNI) when it resolves, otherwise latest.log.
namespace goose::chat {

enum class Source { Log, Game };

// Colour codes are stripped here. `tick` is the game tick the line arrived on (game chat only;
// -1 from latest.log). Lines that share a tick arrived together, which is how parties show up.
void OnMessage(const std::string& text, int tick = -1);
// End of one poll of game chat: every line of a tick has been seen, so join groups are complete.
void EndBatch();
// The game froze a moment ago (it was loading), so lines on one tick needn't have arrived together.
void SetStalled(bool stalled);
std::vector<std::string> Players();        // current lobby, in /who order
std::string Server();                      // e.g. "mini115K", from "Sending you to ..."; "" if unknown

// Groups of players who joined the pregame lobby at the same moment: parties.
struct PartyJoin {
    int size = 0;
    int lobbyCount = 0, lobbyMax = 0;  // the "(n/m)" after the last of them joined
    bool includesYou = false;
};
std::vector<PartyJoin> Parties();  // this server's, oldest first

// Where you are, read from the sidebar scoreboard. In a game the lobby fills from the tab list,
// so /who isn't needed. Pregame tab names are scrambled by Hypixel, so those aren't used.
enum class Place { Unknown, Hub, Pregame, Game };
// serverId: from the sidebar, e.g. "m181CJ". duel: the duel type (stats::DuelName), 0 if not known.
void SetPlace(Place p, const std::string& serverId, stats::GameMode mode = stats::GameMode::Bedwars, int duel = 0,
              bool teamMode = false);
Place CurrentPlace();
bool GameHere();  // there has been a game on this server that Gooseify covers
bool TeamMode();  // Bed Wars with more than one player a team, going by its pregame lobby
bool Away(const std::string& name);  // in your game but not in its tab list now: dead, watching or gone
// The mode of the game or lobby you're in; Bed Wars where there's no telling.
stats::GameMode CurrentMode();
int CurrentDuel();  // 0 outside Duels too
inline stats::Playing NowPlaying() { return {CurrentMode(), CurrentDuel()}; }
bool Arriving();  // you've moved, and the game still shows the server you left
std::string CurrentGameKey();  // what encounters counts this game under ("" outside games)
const char* Name(Place p);
void SetPlayersFromTab(const std::vector<stats::LobbyPlayer>& players);  // game thread, only while in a game
// Once a second, every frame's call: asks for the lobby's stats again, so failed, old or cleared ones
// are looked up. Costs nothing for players whose stats are fine.
void KeepStatsFresh();

// A title shown on screen (the big centred text), colour codes included. Game thread.
void OnTitle(const std::string& title, const std::string& subtitle);

void SetSource(Source s);
Source CurrentSource();
const char* Name(Source s);

std::string StripColors(const std::string& s);

}  // namespace goose::chat
