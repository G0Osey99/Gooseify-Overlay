#pragma once
#include <functional>
#include <map>
#include <string>
#include <unordered_set>

// The Bed Wars game you're in, as chat tells it: who is out for good, who is back in a few seconds, and what
// you've done so far. No clock, lock or game of its own, so the unit tests can play games through it.
namespace goose::chat {

// `name` as a whole username in `msg`, not part of a longer one.
bool HasName(const std::string& msg, const std::string& name, size_t from = 0);

class LiveGame {
public:
    static constexpr unsigned long long kRespawnMs = 5000;

    // What you've done in this game. Kills are without the final ones, as Hypixel counts them.
    struct Tally {
        int kills = 0, finals = 0, beds = 0;
        bool operator==(const Tally&) const = default;
    };

    void Clear() { *this = {}; }
    // A line of the server's own, without colour codes. isPlayer: whether someone is in this game. now: milliseconds.
    void OnLine(const std::string& line, const std::function<bool(const std::string&)>& isPlayer, const std::string& self,
                unsigned long long now);
    bool Out(const std::string& name) const { return out_.count(name) > 0; }  // died with their bed gone
    int RespawnIn(const std::string& name, unsigned long long now) const;     // seconds, rounded up; 0: not waiting
    const Tally& Yours() const { return tally_; }

private:
    std::unordered_set<std::string> out_;
    std::map<std::string, unsigned long long> back_;  // name -> when they respawn
    Tally tally_;
};

}  // namespace goose::chat
