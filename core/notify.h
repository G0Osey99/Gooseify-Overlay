#pragma once
#include <string>
#include <vector>

// Corner notifications. Push from any thread; the UI draws them.
namespace goose::notify {

enum class Kind { Party, Tagged, Bed, Trap, Potion, Invite, OtherBed, Item, Count };
const char* Name(Kind k);  // for the menu

struct Item {
    Kind kind;
    std::string title, body;
    unsigned color;            // 0xRRGGBB accent
    unsigned long long at;     // GetTickCount64 when pushed
    unsigned long long seq;    // unique, in push order
};

// Ignored when notifications or this kind are off, or the same text was shown in the last few seconds.
void Push(Kind kind, const std::string& title, const std::string& body, unsigned color);
void PushAlways(const std::string& title, const std::string& body, unsigned color);  // whichever kinds are switched off

// The ones still on screen (newest last); expired ones are dropped.
std::vector<Item> Active(unsigned long long now, unsigned long long lifeMs);

}  // namespace goose::notify
