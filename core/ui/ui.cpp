#include "ui/ui.h"

#include "config.h"
#include "ui/hud.h"
#include "ui/screens.h"

namespace goose::ui {

void Draw(bool menuOpen) {
    if (!menuOpen && hud::Editing()) hud::SetEditing(false);  // closing the menu ends editing
    const bool editing = hud::Editing();
    if (editing) hud::EditorBackdrop();
    if (Cfg().tabMode == 2 && !editing) DrawTabList();
    if (Cfg().overlayVisible) DrawOverlay(menuOpen);
    if (Cfg().sessionHud) DrawSession(menuOpen);
    if (Cfg().gameHud) DrawGameHud(menuOpen);
    if (Cfg().questsHud) DrawQuests(menuOpen);
    CheckTaggedPlayers();
    DrawNotifications(menuOpen);
    if (editing)
        hud::EditorChrome();
    else if (menuOpen)
        DrawMenu();
}

}  // namespace goose::ui
