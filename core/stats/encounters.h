#pragma once
#include <string>
#include <vector>

#include "stats/hypixel.h"

// Players you've been in games with, from the tab list or /who, saved to encounters.json. Accounts are
// told apart by UUID, so someone who changes their name keeps their history. Nicks aren't kept.
namespace goose::encounters {

struct Entry {
    std::string name;
    std::string uuid;       // undashed; "" if it isn't known (from before it was kept, or no API key)
    int games = 0;          // games together, counting the current one
    long long first = 0;    // unix seconds
    long long last = 0;
    std::string lastServer;
    stats::GameMode mode = stats::GameMode::Bedwars;  // the last game's
};

void Start();  // loads the history and starts the thread that saves it
void Stop();   // saves what's left
// Players in a game on `server`. Counts each once per game, however often it's called.
void Record(const std::vector<stats::LobbyPlayer>& players, const std::string& server, const std::string& self,
            stats::GameMode mode);
// Games together before the one on `currentServer`.
int TimesBefore(const std::string& name, const std::string& uuid, const std::string& currentServer);
// Most recent first; names containing `filter` (any case) if it isn't empty.
std::vector<Entry> Recent(const std::string& filter, size_t max);
size_t Count();
void Clear();
std::string Export();  // as in encounters.json
// Adds such a history. Where both have a player, the higher count of games stays, since the games may be the
// same ones. How many players were added or updated, or -1 if it isn't a history.
int Import(const std::string& json);

}  // namespace goose::encounters
