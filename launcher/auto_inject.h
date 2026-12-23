#pragma once
#include <map>
#include <set>
#include <string>
#include <vector>

// What the launcher knows about each running game, and which of them it should load Gooseify into by
// itself. No Windows here, so the unit tests can run it.
namespace launcher {

enum class State {
    Ready,         // can be injected
    Injecting,
    Loaded,        // Gooseify is running in it
    Unloading,     // asked to leave, and still on its way out
    WrongVersion,  // another Minecraft
    Java32,        // 32-bit Java
    NeedsAdmin,    // it runs as administrator and the launcher doesn't
    Failed,        // the last try didn't work
};

struct Game {
    unsigned long pid = 0;
    std::string title;
    State state = State::Ready;
    bool knownVersion = false;  // its title says 1.8.9
    std::string detail;         // why, for the states that need it
};

class AutoInject {
public:
    // The games to inject now: 1.8.9 for certain, open for waitMs, and each one only once, so unloading
    // Gooseify from a game leaves it unloaded. now: milliseconds.
    std::vector<unsigned long> Due(const std::vector<Game>& games, bool on, unsigned long long waitMs, unsigned long long now) {
        std::vector<unsigned long> due;
        for (const Game& g : games) {
            last_[g.pid] = now;
            const auto since = seen_.try_emplace(g.pid, now).first->second;
            if (g.state == State::Loaded || g.state == State::Unloading || g.state == State::Injecting || g.state == State::Failed) done_.insert(g.pid);
            if (!on || g.state != State::Ready || !g.knownVersion || done_.count(g.pid) || now - since < waitMs) continue;
            done_.insert(g.pid);
            due.push_back(g.pid);
        }
        // Windows gives a closed game's number to other programs. But a game switching to or from fullscreen has
        // no window for a moment, and it's still the same game.
        std::erase_if(last_, [&](const auto& l) {
            if (now - l.second < kGoneMs) return false;
            seen_.erase(l.first);
            done_.erase(l.first);
            return true;
        });
        return due;
    }

private:
    static constexpr unsigned long long kGoneMs = 10'000;
    std::map<unsigned long, unsigned long long> seen_;  // when each game's window was first seen
    std::map<unsigned long, unsigned long long> last_;  // and last
    std::set<unsigned long> done_;
};

// The games asked to unload Gooseify. It counts as loaded until the last of it has left, and it leaves on a frame
// of the game's, so a game that's minimised and draws none keeps it until it's opened again.
class Unloads {
public:
    void Asked(unsigned long pid, unsigned long long now) { asked_.try_emplace(pid, Times{now, now}); }

    // Marks the games it's still leaving. Returns those it has left.
    std::vector<unsigned long> Update(std::vector<Game>& games, unsigned long long now) {
        std::vector<unsigned long> left;
        std::erase_if(asked_, [&](auto& a) {
            for (Game& g : games) {
                if (g.pid != a.first) continue;
                if (g.state != State::Loaded) {
                    left.push_back(g.pid);
                    return true;
                }
                a.second.seen = now;
                g.state = State::Unloading;
                if (now - a.second.asked >= kSlowMs) g.detail = "Still waiting for the game. If it's minimised, open it";
                return false;
            }
            return now - a.second.seen >= kGoneMs;  // closed, or between windows
        });
        return left;
    }

private:
    static constexpr unsigned long long kSlowMs = 5'000, kGoneMs = 10'000;
    struct Times {
        unsigned long long asked, seen;  // seen: when its window last was
    };
    std::map<unsigned long, Times> asked_;
};

}  // namespace launcher
