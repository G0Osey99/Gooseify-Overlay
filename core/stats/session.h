#pragma once
#include <string>

#include <array>

#include "stats/hypixel.h"
#include "stats/session_counts.h"

// Session Stats: your own stats now, in every mode, minus what they were when the session started.
// Saved to session.json, so re-injecting within 2 hours continues the same session.
namespace goose::session {

struct View {
    bool ready = false;
    std::string status;            // shown while not ready, or the last error
    long long seconds = 0;         // session length
    long long updatedAgo = -1;     // seconds since the last successful refresh
    bool live = false;             // in a Bed Wars game, counting finals and beds from chat
    stats::PlayerStats overall;   // latest numbers from Hypixel
    stats::PlayerStats delta;     // this session only (winstreaks are the current ones)
    std::array<GameTime, stats::kGameModes> time;  // finished games, by mode
    bool uncounted = false;       // this game is a Dream or a private one, which Hypixel doesn't count
};

void Start();
void Stop();
void Enable(bool on);                   // off until told otherwise: nothing is asked of Hypixel. Cheap to call again
void SetSelf(const std::string& name);  // from the game's session; another name starts another session
void Refresh();                         // refresh in a few seconds (a game ended, you were eliminated, you left)
void Reset();                           // start a new session from the latest numbers

// Live counting from chat (Bed Wars only), so the HUD moves the moment something happens instead of when
// Hypixel saves the game. Once the API catches up, its numbers take over (no double counting).
enum class Event { Final, FinalDeath, Bed, BedLost };
void GameStarted();   // "Protect your bed..." line
void LeftServer();    // "Sending you to ..." line
void DoesNotCount();  // this server's game is a Dream or a private one. Cheap to call again
void StartClock(stats::GameMode mode);  // a game of any mode begins
void StopClock();     // it's over for you. Only the first call after a start does anything
void Count(Event e);  // ignored outside a game
std::string Self();   // your username, or empty
View Get();

}  // namespace goose::session
