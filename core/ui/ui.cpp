#include "ui/ui.h"

#include "config.h"
#include "imgui.h"
#include "imgui_internal.h"
#include "ui/hud.h"
#include "ui/screens.h"

namespace goose::ui {

namespace {
bool g_escape = false;  // Esc pressed and claimed by HandleEscape, for the next frame
}

bool HandleEscape() {
    const bool claimed = ImGui::GetIO().WantTextInput || hud::Editing() || MenuSearching();
    if (claimed) g_escape = true;
    return claimed;
}

void Draw(bool menuOpen) {
    if (g_escape) {
        g_escape = false;
        if (ImGui::GetIO().WantTextInput)
            ImGui::ClearActiveID();  // leave the field; what was typed stays (keys still need Save)
        else if (hud::Editing())
            hud::SetEditing(false);
        else
            ClearMenuSearch();
    }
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
