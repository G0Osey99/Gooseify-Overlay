#pragma once
#include <algorithm>

// The session's live numbers: Hypixel's own, plus what chat has shown since Hypixel last saved a game.
// No clock, lock or network of its own, so the unit tests can play games through it.
namespace goose::session {

struct Counts {
    int finals = 0, finalDeaths = 0, beds = 0, bedsLost = 0;
    static constexpr int Counts::*kAll[] = {&Counts::finals, &Counts::finalDeaths, &Counts::beds, &Counts::bedsLost};
};

// How long games take. One at a time: from its start until it's over for you.
struct GameTime {
    int games = 0;
    long long seconds = 0;
    long long Average() const { return games ? seconds / games : 0; }
};

class LiveCounts {
public:
    // Hypixel saves a game shortly after it ends. This long after, its numbers include it for certain,
    // and anything still ahead of them was miscounted or didn't count (a private game).
    static constexpr long long kSavedAfterSec = 90;

    // What to show: whichever is ahead, so a count moves at once and isn't added twice.
    Counts Now() const {
        Counts c;
        for (auto f : Counts::kAll) c.*f = (std::max)(api_.*f, start_.*f + live_.*f);
        return c;
    }
    bool InGame() const { return inGame_; }

    void GameStarted(long long now) {
        unsavedSince_ = inGame_ ? now : endedAt_;  // the game before this one, if Hypixel may not have it yet
        start_ = Now();
        live_ = {};
        endedAt_ = 0;
        inGame_ = true;
    }
    void LeftServer(long long now) {
        if (inGame_) endedAt_ = now;
        inGame_ = false;
    }
    // The game being played won't be in Hypixel's numbers after all: as if it hadn't started.
    void DoesNotCount() {
        if (!inGame_) return;
        live_ = {};
        inGame_ = false;
        endedAt_ = unsavedSince_;  // the one before still has to be saved
        unsavedSince_ = 0;
    }
    void Count(int Counts::*field) {
        if (inGame_) ++(live_.*field);
    }
    // New numbers from Hypixel, asked for at `askedAt`.
    void Fetched(const Counts& api, long long askedAt) {
        api_ = api;
        if (!inGame_ && endedAt_ && askedAt - endedAt_ >= kSavedAfterSec) {
            start_ = api;
            live_ = {};
            endedAt_ = unsavedSince_ = 0;
        } else if (inGame_ && unsavedSince_ && askedAt - unsavedSince_ >= kSavedAfterSec) {
            // Only this game is still open: take back what earlier ones were over by.
            for (auto f : Counts::kAll) start_.*f = (std::min)(start_.*f, api.*f);
            unsavedSince_ = 0;
        }
    }
    void Reset() { *this = {}; }  // another player

private:
    Counts api_;           // Hypixel's latest
    Counts start_, live_;  // what was shown when this game began, and counted from chat since
    bool inGame_ = false;
    long long endedAt_ = 0;       // when the last game ended, until Hypixel surely has it
    long long unsavedSince_ = 0;  // the same for the game before the one being played
};

}  // namespace goose::session
