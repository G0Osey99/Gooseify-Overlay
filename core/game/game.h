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

struct MappingStatus {
    const char* label;
    bool ok;
};
std::vector<MappingStatus> Mappings();
bool ChatReadable();

}  // namespace goose::game
