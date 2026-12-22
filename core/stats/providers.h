#pragma once
#include <string>
#include <vector>

#include "stats/hypixel.h"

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
    Health health;
};

void Start();
void Stop();

// Called after Hypixel resolves a player. services: which to ask, a bit each (see Names).
// lobby: they're in your lobby, so they go first, and aren't asked about any more once you've left it.
void Enqueue(const std::string& name, const std::string& uuid, unsigned services = ~0u, bool lobby = false);
// The services whose bits are set (PlayerStats::tagsPending, tagsFailed), e.g. "Urchin, Xadia".
std::string Names(unsigned services);

// Copies keys and options from the config (render thread). Services whose key or options
// changed, or that refused their key, are asked again.
void ApplyConfig();

std::vector<Status> Statuses();

}  // namespace goose::stats::providers
