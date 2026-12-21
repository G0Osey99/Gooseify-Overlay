// Pure calculations with no Windows or network dependencies, so the unit tests can run them.
#include <chrono>

#include "stats/hypixel.h"
#include "stats/quests.h"

namespace goose::stats {

double BedwarsStar(long long xp) {
    // Each prestige is 100 levels and 487,000 XP. Levels 1-4 of a prestige cost 500/1000/2000/3500, the rest 5000.
    constexpr long long kPerPrestige = 487000;
    constexpr long long kEarly[] = {500, 1000, 2000, 3500};
    double level = 100.0 * (double)(xp / kPerPrestige);
    long long rest = xp % kPerPrestige;
    for (long long cost : kEarly) {
        if (rest < cost) return level + (double)rest / cost;
        rest -= cost;
        level += 1;
    }
    return level + (double)rest / 5000.0;
}

}  // namespace goose::stats

namespace goose::quests {

// Hypixel resets quests at midnight Eastern time: dailies every day, weeklies on Thursday night
// (so at the start of Friday). Returns that moment in Unix milliseconds.
long long ResetStartMs(bool weekly, long long nowMs) {
    using namespace std::chrono;
    const sys_time<milliseconds> now{milliseconds(nowMs)};
    const year y = year_month_day{floor<days>(now)}.year();
    // US daylight saving: second Sunday of March 07:00 UTC to first Sunday of November 06:00 UTC.
    const sys_days dstStart = sys_days{y / March / Sunday[2]};
    const sys_days dstEnd = sys_days{y / November / Sunday[1]};
    const bool dst = now >= dstStart + hours(7) && now < dstEnd + hours(6);
    const auto offset = hours(dst ? -4 : -5);
    const auto local = now + offset;
    sys_days day{floor<days>(local)};
    if (weekly)
        while (weekday{day} != Friday) day -= days(1);
    const auto resetUtc = time_point_cast<milliseconds>(sys_time<milliseconds>(day) - offset);
    return resetUtc.time_since_epoch().count();
}

}  // namespace goose::quests
