#pragma once
#include <string>
#include <vector>

// Extra services on top of Hypixel: Urchin (tags, monthly stats), Xadia and Watcher (tags) and
// Bordic (winstreak when a player hides it). Each runs on its own thread with its own rate limit and
// writes into the Hypixel stats cache. Players are looked up by UUID once Hypixel has resolved them,
// so nicked players are never sent anywhere.
namespace goose::stats::providers {

struct Status {
    const char* name;
    bool active;  // enabled and has a key (where one is needed)
    int ok, failed;
    std::string lastError;
};

void Start();
void Stop();

// Called after Hypixel resolves a player.
void Enqueue(const std::string& name, const std::string& uuid);

// Copies keys and options from the config (render thread). Looks every known player up again.
void ApplyConfig();

std::vector<Status> Statuses();

}  // namespace goose::stats::providers
