#pragma once
#include <string>
#include <vector>

namespace goose::stats {

enum class State { Pending, Ok, Nicked, NoKey, Error };

struct BedwarsStats {
    std::string name;  // as typed in chat
    State state = State::Pending;
    std::string error;
    double stars = 0;
    int finals = 0, finalDeaths = 0, wins = 0, losses = 0, beds = 0, bedsLost = 0;
    int winstreak = -1;  // -1: hidden (the player turned off winstreak in their API settings)
    double Fkdr() const { return finalDeaths ? (double)finals / finalDeaths : finals; }
    double Wlr() const { return losses ? (double)wins / losses : wins; }
    double Bblr() const { return bedsLost ? (double)beds / bedsLost : beds; }
};

void Start();
void Stop();

// Queues a lookup if the name isn't cached yet. Safe from any thread.
void Request(const std::string& name);
// Copy of the cached stats for these names, in the same order.
std::vector<BedwarsStats> Snapshot(const std::vector<std::string>& names);
void ClearCache();
// Call when the key changes. Retries players that failed for lack of a key.
void SetApiKey(const std::string& key);

// Fetches fresh stats right now, bypassing the cache. Blocking: worker threads only.
BedwarsStats LookupNow(const std::string& name);

// Bed Wars level from Hypixel's Experience value.
double BedwarsStar(long long experience);

}  // namespace goose::stats
