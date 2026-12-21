#pragma once

// Each screen Draw() puts together (ui.cpp). One file each, next to this one.
namespace goose::ui {

void DrawTabList();                    // tablist.cpp
void DrawOverlay(bool menuOpen);       // hud_overlay.cpp
void DrawSession(bool menuOpen);       // hud_session.cpp
void DrawGameHud(bool menuOpen);       // hud_game.cpp
void DrawQuests(bool menuOpen);        // hud_quests.cpp
void DrawNotifications(bool menuOpen); // hud_notify.cpp
void CheckTaggedPlayers();             // hud_notify.cpp: tagged-player notifications
void DrawMenu();                       // menu.cpp
bool MenuSearching();   // the settings search has text
void ClearMenuSearch();
void ShowMenuPage(const char* title, const char* search = "");  // by its sidebar title; for the preview

}  // namespace goose::ui
