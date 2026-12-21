#pragma once
#include <nlohmann/json.hpp>

#include "stats/hypixel.h"

// What a session started from: saving it, and what has happened since. Pure, so the unit tests can run it.
namespace goose::session {

inline nlohmann::json ToJson(const stats::PlayerStats& s) {
    return {{"finals", s.finals}, {"finalDeaths", s.finalDeaths}, {"wins", s.wins},   {"losses", s.losses},
            {"beds", s.beds},     {"bedsLost", s.bedsLost},       {"stars", s.stars}, {"skywarsStars", s.sky.stars},
            {"skywars", stats::ToJson(s.sky.all)}, {"duels", stats::ToJson(s.duels)}};
}

// `now` fills in modes the file doesn't have (saved before Gooseify read them): they start here.
inline stats::PlayerStats FromJson(const nlohmann::json& j, const stats::PlayerStats& now) {
    stats::PlayerStats s;
    s.state = stats::State::Ok;
    s.finals = j.value("finals", 0);
    s.finalDeaths = j.value("finalDeaths", 0);
    s.wins = j.value("wins", 0);
    s.losses = j.value("losses", 0);
    s.beds = j.value("beds", 0);
    s.bedsLost = j.value("bedsLost", 0);
    s.stars = j.value("stars", 0.0);
    s.sky = now.sky;
    s.duels = now.duels;
    if (j.contains("skywars")) s.sky = {j.value("skywarsStars", 0.0), stats::RecordFromJson(j["skywars"])};
    if (j.contains("duels")) s.duels = stats::DuelsFromJson(j["duels"]);
    return s;
}

// The winstreaks are the current ones: they aren't counted from a start.
inline stats::Record Since(const stats::Record& now, const stats::Record& base) {
    return {now.wins - base.wins, now.losses - base.losses, now.kills - base.kills, now.deaths - base.deaths,
            now.winstreak, now.bestWinstreak};
}

}  // namespace goose::session
