#include "game/generators.h"

#include <cstdlib>

namespace goose::game {

int SpawnInterval(bool diamond, const std::string& tier, bool fourTeams) {
    static const int kDiamond[] = {30, 23, 12}, kEmerald[2][3] = {{65, 50, 35}, {55, 40, 27}};
    const int t = tier == "III" ? 2 : tier == "II" ? 1 : 0;
    return diamond ? kDiamond[t] : kEmerald[fourTeams][t];
}

int GeneratorClock::Left(bool fourTeams, unsigned long long now) const {
    const int interval = interval_ > 0 ? interval_ : SpawnInterval(diamond_, tier_, fourTeams);
    long long left = seconds_ - (long long)((now - at_) / 1000);
    if (left < 0) left = ((left % interval) + interval) % interval;
    return (int)left;
}

void GeneratorClock::Update(Generator& g, int tier, bool fourTeams, unsigned long long now) {
    static const char* const kTiers[] = {"", "I", "II", "III"};
    const std::string known = tier >= 1 && tier <= 3 ? kTiers[tier] : "";
    if (g.count > 0 && g.seconds >= 0) {
        if (seconds_ >= 0 && now - at_ < 5000 && g.seconds > seconds_ + 2) {  // wrapped: a spawn just happened
            // Count the seconds since the last reading too, in case the wrap happened out of range.
            interval_ = g.seconds + (int)((now - at_) / 1000) - seconds_ + 1;
            for (const char* t : {"I", "II", "III"})  // snap to a known interval if it's within a second or two
                if (std::abs(SpawnInterval(diamond_, t, fourTeams) - interval_) <= 2) interval_ = SpawnInterval(diamond_, t, fourTeams);
        }
        if (g.tier.empty()) g.tier = known;
        if (!g.tier.empty() && g.tier != tier_) {
            if (!tier_.empty()) interval_ = 0;  // tier went up: relearn
            tier_ = g.tier;
        }
        seconds_ = g.seconds;
        at_ = now;
        return;
    }
    if (seconds_ < 0) return;  // never seen this game
    if (!known.empty() && known != tier_) {
        // The tier went up while you were away: the spawn on its way still comes, then the shorter wait.
        seconds_ = Left(fourTeams, now);
        at_ = now;
        interval_ = 0;
        tier_ = known;
    }
    g.seconds = Left(fourTeams, now);
    g.tier = tier_;
    g.estimated = true;
}

}  // namespace goose::game
