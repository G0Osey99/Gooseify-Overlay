#pragma once
#include <string>
#include <vector>

// The JNI game layer. Everything here runs on the game thread inside the render hook,
// except the functions marked "any thread", which only queue work for the next frame.
namespace goose::game {

void Tick();      // once per frame, game thread
void Shutdown();  // game thread, before unloading

void PrintChat(const std::string& msg);  // any thread; shows "[Gooseify] msg" in chat
void SetMenuScreen(bool open);           // any thread; opens an empty game screen so the mouse is free

int GameFramebuffer();  // the game's main framebuffer object, or -1 (game thread)

// The player list, read while the tab key is held so Gooseify can draw its own (game thread).
struct TabPlayer {
    std::string name;       // plain
    std::string formatted;  // team prefix + name + suffix, with section-sign colour codes
    int health = -1;        // the tab-list objective (Hypixel puts health there); -1 if none
    int ping = 0;           // ms
    unsigned skin = 0;      // GL texture of the player's skin, 0 until it has loaded
};
struct TabList {
    bool visible = false;  // tab key held, no screen open: draw ours (the game's own is hidden)
    std::string header, footer;
    std::vector<TabPlayer> players;  // in the game's order (team, then name)
    // Where the game's own list is, in window pixels, so ours can cover it on clients where it
    // can't be hidden (Lunar). All 0 when unknown.
    float coverLeft = 0, coverTop = 0, coverRight = 0, coverBottom = 0;
};
const TabList& CurrentTab();

struct MappingStatus {
    const char* label;
    bool ok;
};
std::vector<MappingStatus> Mappings();
bool ChatReadable();

}  // namespace goose::game
