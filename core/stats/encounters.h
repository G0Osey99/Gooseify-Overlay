#pragma once
#include <string>
#include <vector>

#include "stats/modes.h"

// Players you've been in games with, from /who, saved to encounters.json.
namespace goose::encounters {

struct Entry {
    std::string name;
    int games = 0;          // games together, counting the current one
    long long first = 0;    // unix seconds
    long long last = 0;
    std::string lastServer;
    stats::GameMode mode = stats::GameMode::Bedwars;  // the last game's
};

void Start();  // loads the history and starts the thread that saves it
void Stop();   // saves what's left
// Players in a game on `server` (a /who or the tab list). Counts each player once per server.
void Record(const std::vector<std::string>& names, const std::string& server, const std::string& self,
            stats::GameMode mode);
// Games together before the one on `currentServer`.
int TimesBefore(const std::string& name, const std::string& currentServer);
// Most recent first; names containing `filter` (any case) if it isn't empty.
std::vector<Entry> Recent(const std::string& filter, size_t max);
size_t Count();
void Clear();

}  // namespace goose::encounters
