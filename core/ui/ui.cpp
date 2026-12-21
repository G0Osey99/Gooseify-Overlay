#include "ui/ui.h"

#include "config.h"
#include "ui/screens.h"

namespace goose::ui {

void Draw(bool menuOpen) {
    if (Cfg().tabMode == 2) DrawTabList();
    if (Cfg().overlayVisible) DrawOverlay(menuOpen);
    if (Cfg().sessionHud) DrawSession(menuOpen);
    if (Cfg().gameHud) DrawGameHud(menuOpen);
    if (Cfg().questsHud) DrawQuests(menuOpen);
    CheckTaggedPlayers();
    DrawNotifications(menuOpen);
    if (menuOpen) DrawMenu();
}

}  // namespace goose::ui
