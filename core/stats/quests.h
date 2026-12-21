#pragma once
#include <string>
#include <vector>

// Your Bed Wars daily and weekly quests. Hypixel's quest list (names, objectives, targets) comes
// from its public resources endpoint; your progress comes from the same player lookup Session
// Stats already makes, so this adds no Hypixel requests of its own.
namespace goose::quests {

struct Quest {
    std::string name;  // "First Win of the Day"
    std::string description;
    bool weekly = false;
    enum class Status { NotStarted, Active, Done } status = Status::NotStarted;
    int progress = 0, target = 0;  // summed over the quest's objectives
};

struct View {
    bool ready = false;
    std::string status;  // why not ready, or the last error
    std::vector<Quest> quests;  // dailies first, then weeklies, as Hypixel lists them
};

// Session thread: your player's "quests" object as JSON text ("" if you have none). Fetches the
// quest list first if it isn't loaded yet (blocking).
void Update(const std::string& playerQuestsJson);
View Get();

// When the current quest period started, in Unix ms: dailies reset at midnight Eastern time,
// weeklies on Thursday night (the start of Friday). nowMs is the current time in Unix ms.
long long ResetStartMs(bool weekly, long long nowMs);

}  // namespace goose::quests
