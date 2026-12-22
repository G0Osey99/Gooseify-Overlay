#pragma once
#include <string>
#include <vector>

#include "game/chat.h"
#include "game/game.h"
#include "notify.h"
#include "stats/hypixel.h"
#include "stats/quests.h"
#include "stats/session.h"

// Plausible made-up data for every HUD: the HUD editor shows it outside games, and the preview
// renderer (tools/preview) draws the screens with it.
namespace goose::ui::sample {

std::vector<std::string> LobbyNames();          // a Bed Wars doubles lobby, you included
std::vector<stats::PlayerStats> Lobby();       // stats for LobbyNames(), in the same order
std::string Self();                             // which of them is you
chat::Life LifeOf(const std::string& name);  // someone out, and someone about to respawn                             // which of them is dead for now
char TeamOf(const std::string& name);           // their team's colour code
char TeamLetterOf(const std::string& name);     // and its letter
session::View Session();
game::GameHud GameHud(unsigned long long now);  // now: GetTickCount64
quests::View Quests();
game::TabList Tab();                            // the same lobby as the tab list shows it
std::vector<notify::Item> Notifications(unsigned long long now);

}  // namespace goose::ui::sample
