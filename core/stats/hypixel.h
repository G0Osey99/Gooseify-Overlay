#pragma once
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "stats/modes.h"

namespace goose::stats {

enum class State { Pending, Ok, Nicked, NoKey, Error };

// How a service is doing, from its last answer. In order: the later ones need more attention.
struct Health {
    enum Level { Off, Working, Checking, Trouble, Refused } level = Off;  // Checking: nothing back yet with this key
    int answeredAgo = -1;  // seconds since it last worked; -1: it hasn't
    std::string error;     // Trouble and Refused: what it said
};

// A blacklist entry from Urchin, Xadia or Watcher.
struct Tag {
    std::string source;  // "Urchin", "Xadia", "Watcher"
    std::string shortText;  // badge text, e.g. "BC", "S"
    std::string label;      // e.g. "Blatant cheater"
    std::string reason;
    unsigned color = 0xFF5555;  // 0xRRGGBB
    bool verified = true;       // Xadia public reports start unverified
    bool info = false;          // not a warning (a safelist mark, a region): no notification
    // For the tab list's legend, when the badge or label differs per player ("19d", "ended 1mo ago"):
    std::string legendBadge;    // e.g. "d"; empty: the badge itself
    std::string legendText;     // e.g. "Playtime gap: days the account was away"; empty: the label
};

// A player's figures in every mode, all from one Hypixel reply. The Bed Wars ones are the struct's own;
// Urchin's monthly figures and Bordic's winstreak are Bed Wars too. SkyWars and Duels are apart.
struct PlayerStats {
    std::string name;  // as typed in chat
    std::string uuid;  // undashed, once known
    std::string tabUuid;  // the tab list's UUID for them when they were looked up, if it was known. Not saved
    State state = State::Pending;
    std::string error;
    bool serviceDown = false;  // the error is the service's (5xx, no connection), not about this player. Not saved
    bool requested = true;     // false: nobody has asked for them, so nothing is on its way (Snapshot)
    double stars = 0;
    int finals = 0, finalDeaths = 0, wins = 0, losses = 0, beds = 0, bedsLost = 0;
    int winstreak = -1;  // -1: hidden (the player turned off winstreak in their API settings)
    bool winstreakFromBordic = false;  // Hypixel hid it; this is Bordic's figure
    bool winstreakApprox = false;      // Bordic marked its figure as an estimate
    SkyWarsStats sky;
    DuelsStats duels;
    int monthlyFinals = -1, monthlyFinalDeaths = -1;  // from Urchin; -1 unknown
    int pingAvg = -1, pingMin = -1, pingMax = -1;     // Bordic's newest day of ping history; -1 unknown
    std::string pingDay;                              // that day, "YYYY-MM-DD"
    std::vector<Tag> tags;
    // Tag services (a bit each, see providers::Names) still to answer, and ones that couldn't: with
    // either set, "no tags" doesn't mean clean. Not saved to disk.
    unsigned tagsPending = 0, tagsFailed = 0;
    unsigned extrasFailed = 0;  // the same for services that give figures instead; only for asking again
    BedwarsStats modes;       // Bed Wars by size of game
    long long fetchedAt = 0;  // unix seconds of the Hypixel lookup; 0 while pending
    // Bed Wars' figures for the size being played, or the overall ones.
    BedwarsRecord Bed(const Playing& p) const {
        if (p.bedwars > 0 && p.bedwars < kBedwarsModes) return modes[p.bedwars];
        return {finals, finalDeaths, wins, losses, beds, bedsLost, winstreak};
    }
    double Fkdr() const { return finalDeaths ? (double)finals / finalDeaths : finals; }
    bool HasMonthly() const { return monthlyFinals >= 0 && monthlyFinalDeaths >= 0; }
    double Mfkdr() const { return monthlyFinalDeaths ? (double)monthlyFinals / monthlyFinalDeaths : monthlyFinals; }
    double Wlr() const { return losses ? (double)wins / losses : wins; }
    double Bblr() const { return bedsLost ? (double)beds / bedsLost : beds; }
    // The figures that say most in a mode: its ratio (RatioName), and its measure of experience.
    double Ratio(const Playing& p) const {
        return p.mode == GameMode::SkyWars ? sky.all.Kdr() : p.mode == GameMode::Duels ? duels.Of(p.duel).Wlr() : Bed(p).Fkdr();
    }
    double Experience(const Playing& p) const {  // stars, or wins in Duels
        return p.mode == GameMode::SkyWars ? sky.stars : p.mode == GameMode::Duels ? duels.Of(p.duel).wins : stars;
    }
    // The level in Hypixel's own colours. Not for Duels, which has none.
    std::string LevelText(GameMode mode) const { return mode == GameMode::SkyWars ? SkyWarsLevelText(sky) : BedwarsLevelText((int)stars); }
};

void Start();
void Stop();

// What to look up first: the lobby you're in, then people who only spoke in chat. Those never use up the last
// of Hypixel's requests, and are given up on after a while.
enum class Priority { Lobby, Chat };

// Queues a lookup if the name isn't cached yet, its stats are over 2 hours old, or its last lookup
// failed a while ago; also asks tag services that haven't answered for it, or not for 30 minutes. Cheap when there's nothing
// to do, so it can be called again and again. Safe from any thread.
void Request(const std::string& name, Priority priority = Priority::Chat);

// A player in the current game, as the tab list has them. The UUID (undashed, or "") saves asking
// Mojang for it, and shows nicks: a nicked player's isn't that name's account.
struct LobbyPlayer {
    std::string name, uuid;
    bool operator==(const LobbyPlayer&) const = default;
};
void SetLobby(const std::vector<LobbyPlayer>& players);  // remembers the UUIDs and requests everyone
void LeaveLobby();  // drops lookups that were still waiting for that lobby
bool LobbyBusy();   // your lobby is still being looked up
bool Wanted(const std::string& name);  // asked for with Priority::Lobby within the last few seconds
// These tag services (a bit each) haven't been asked about this player after all; "": about anyone.
// They're asked the next time the player is requested.
void NotAsked(const std::string& name, unsigned services);

// Whether lookups can work at all. While they can't, nothing is asked and players' state is NoKey.
enum class KeyState { Ok, Missing, Refused };
KeyState Key();
Health HypixelHealth();
// Copy of the cached stats for these names, in the same order, with your own notes as tags (notes.h).
std::vector<PlayerStats> Snapshot(const std::vector<std::string>& names);
void ClearCache();
// Looks a player up again (after an error), dropping what's cached for them.
void Retry(const std::string& name);
// Call when the key changes. Retries players that failed for lack of a key.
void SetApiKey(const std::string& key);

// Changes a cached player's entry under the cache lock (used by the extra providers).
void Update(const std::string& name, const std::function<void(PlayerStats&)>& change);
// Every cached player Hypixel resolved: (name, uuid). Used to fill in a provider after its key is added.
std::vector<std::pair<std::string, std::string>> Resolved();

// Fetches fresh stats right now, bypassing the cache. Blocking: worker threads only.
// questsJson, if given, receives the player's "quests" object as JSON text ("" if none).
PlayerStats LookupNow(const std::string& name, std::string* questsJson = nullptr);

// Bed Wars level from Hypixel's Experience value.
double BedwarsStar(long long experience);

}  // namespace goose::stats
