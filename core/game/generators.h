#pragma once
#include <string>

#include "game/game.h"

// The generator timers, counted on while you're away from the generators. No game or Windows
// dependencies, so the unit tests can run it.
namespace goose::game {

// Seconds between spawns. tier: "I", "II" or "III". Emeralds are quicker in modes with four teams or fewer.
int SpawnInterval(bool diamond, const std::string& tier, bool fourTeams);

// The server only sends a generator's floating text while you're near it, so each kind's last reading is
// kept and counted on from when you walk away. All generators of a kind share a timer.
class GeneratorClock {
public:
    explicit GeneratorClock(bool diamond) : diamond_(diamond) {}
    void Reset() { *this = GeneratorClock(diamond_); }
    // g: what was read just now (count 0: none in range), completed here. tier: from the sidebar's next
    // event, which shows it wherever you are; 0 if it doesn't say. now: milliseconds.
    void Update(Generator& g, int tier, bool fourTeams, unsigned long long now);

private:
    int Left(bool fourTeams, unsigned long long now) const;

    bool diamond_;
    int seconds_ = -1;           // last reading
    unsigned long long at_ = 0;  // when
    int interval_ = 0;           // seconds between spawns, learned when the timer wraps; 0 = not seen yet
    std::string tier_;
};

}  // namespace goose::game
