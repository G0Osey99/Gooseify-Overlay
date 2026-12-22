#pragma once
#include <string>
#include <vector>

// The JNI game layer. Everything here runs on the game thread inside the render hook,
// except the functions marked "any thread", which only queue work for the next frame.
namespace goose::game {

void Tick();      // once per frame, game thread
void Shutdown();  // game thread, before unloading

void PrintChat(const std::string& msg);  // any thread; shows "[Gooseify] msg" in chat
// Any thread: sends msg to the server as if you typed it (a chat line or a /command). Queued and
// sent at most once a second, so Gooseify never trips Hypixel's spam filter.
void SendChat(const std::string& msg);
void SetMenuScreen(bool open);  // any thread; opens an empty game screen so the mouse is free
// Enter was pressed. True if the chat box holds Gooseify's /gs: then the game mustn't see the key.
// Tick closes the chat and answers, and nothing is sent to the server. Any thread.
bool TakeEnter();
bool ChatOpen();                         // game thread; the chat box is open
bool ScreenOpen();                       // game thread; chat, the inventory or any other screen is open
void WindowClosing();                    // any thread; the game window was asked to close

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

// What the Game HUD shows, read twice a second while you're in a game (game thread).
struct Generator {
    int count = 0;     // generators of this kind whose timer is in range (loaded)
    int seconds = -1;  // soonest "Spawns in N seconds" among them
    std::string tier;  // "I", "II", "III"
    bool estimated = false;  // out of range: counted on from when it was last seen
};
struct Effect {
    int id = 0;
    std::string name;
    int level = 1;
    unsigned long long endsAt = 0;  // GetTickCount64 when it runs out
};
struct GameHud {
    bool inGame = false;
    Generator diamond, emerald;
    std::vector<Effect> effects;  // your own active potion effects, soonest to end first
    // What the generator reader saw last time, for the Debug tab.
    int entities = 0, stands = 0, named = 0;
};
const GameHud& CurrentHud();

struct MappingStatus {
    const char* label;
    bool ok;
};
std::vector<MappingStatus> Mappings();

// The section-sign colour code of a player's team in the current game ('c' red, '9' blue...), or 0
// when unknown (not in a game, or no team). Game thread, which is also where the UI draws.
char TeamColor(const std::string& name);
char TeamLetter(const std::string& name);  // the team's letter (R, B, G...), or 0
bool ChatReadable();

}  // namespace goose::game
