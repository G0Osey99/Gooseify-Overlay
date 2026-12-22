#pragma once
// Shared by the game layer's source files (game.cpp and the files next to it). Not for use
// outside core/game. Everything here runs on the game thread.
#include <jni.h>

#include <string>

#include "stats/modes.h"
#include "game/game.h"
#include "game/mappings.h"
#include "game/parse.h"

namespace goose::game::detail {

// Resolved handles (game.cpp). Classes are global refs; IDs stay valid while the class is loaded.
extern jclass g_cls[map::ClsCount];
extern jmethodID g_meth[map::MethCount];
extern jfieldID g_fld[map::FldCount];
extern jmethodID g_listSize, g_listGet, g_listRemove;  // java.util.List
extern jmethodID g_collToArray;                         // java.util.Collection.toArray
extern jobject g_mc;                                    // global ref to the Minecraft singleton

// Every JNI call into the game must leave no exception pending, or it would surface in game code.
bool Failed(JNIEnv* env);
inline bool Has(map::Meth m) { return g_meth[m] != nullptr; }
inline bool Has(map::Fld f) { return g_fld[f] != nullptr; }
std::string JavaString(JNIEnv* env, jstring s);
jobject ChatGui(JNIEnv* env);  // the chat HUD, or null
// The tab list, sidebar and Game HUD are each read once or twice a second. At most one of them a frame, so they
// don't add up to one slow frame. True if it's due (last read at least every ms ago) and this frame is free; then
// it has the frame. One that has waited long goes ahead anyway: with very few frames, the first would take them all.
inline bool g_readThisFrame = false;  // Tick clears it
inline bool TakeTurn(unsigned long long now, unsigned long long last, unsigned every) {
    if (now - last < every || (g_readThisFrame && now - last < every + 250)) return false;
    return g_readThisFrame = true;
}
// Hypixel's hub NPCs (version-2 UUIDs). Only trusted in hubs; see game.cpp.
bool IsNpcProfile(JNIEnv* env, jobject profile);

// chat_reader.cpp: new chat lines into chat::OnMessage, and [FKDR] tags on player chat.
void PollChat(JNIEnv* env);
void ApplyTags(JNIEnv* env);
void ShutdownChatReader(JNIEnv* env);

// tab_stats.cpp: stars and FKDR added to the game's own tab list (tab mode 1).
void UpdateTab(JNIEnv* env);
void ClearTab(JNIEnv* env);  // puts everyone's name back

// sidebar.cpp: hub, pregame or game, from the sidebar; the lobby from the tab list in games.
void UpdatePlace(JNIEnv* env);
const chat::Sidebar& LastSidebar();
// False for an NPC in the current game's tab list. formatted: the name with its team's prefix.
bool IsGamePlayer(const std::string& name, const std::string& formatted);

// tablist.cpp: Gooseify's own tab list (tab mode 2) and the player-list key binding.
void UpdateCustomTab(JNIEnv* env);
void ShutdownTabList(JNIEnv* env);  // restores the key binding

// hud.cpp: titles (trap alerts) and the Game HUD (generators, effects).
void WatchTitles(JNIEnv* env);
void UpdateGameHud(JNIEnv* env);

}  // namespace goose::game::detail
