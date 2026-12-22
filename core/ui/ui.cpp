#include "ui/ui.h"

#include <windows.h>

#include "config.h"
#include "game/chat.h"
#include "imgui.h"
#include "imgui_internal.h"
#include "stats/session.h"
#include "ui/columns.h"
#include "ui/controls.h"
#include "ui/hud.h"
#include "ui/overlay_gate.h"
#include "ui/screens.h"

namespace goose::ui {

namespace {
bool PopupOpen() { return ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup); }  // a dropdown or the colour picker

bool g_escape = false;  // Esc pressed and claimed by HandleEscape, for the next frame
}

bool HandleEscape() {
    const bool claimed = ImGui::GetIO().WantTextInput || NoteEditorOpen() || PopupOpen() || hud::Editing() || MenuSearching();
    if (claimed) g_escape = true;
    return claimed;
}

void Draw(bool menuOpen, bool overlayKeyDown) {
    if (g_escape) {
        g_escape = false;
        if (NoteEditorOpen())
            CloseNoteEditor();
        else if (ImGui::GetIO().WantTextInput)
            ImGui::ClearActiveID();  // leave the field; what was typed stays (keys still need Save)
        else if (PopupOpen())
            ImGui::ClosePopupToLevel(0, true);
        else if (hud::Editing())
            hud::SetEditing(false);
        else
            ClearMenuSearch();
    }
    if (!menuOpen && hud::Editing()) hud::SetEditing(false);  // closing the menu ends editing
    if (!menuOpen) {
        columns::ShowPlayed();
        CloseNoteEditor();
    }
    const bool editing = hud::Editing();
    if (editing) hud::EditorBackdrop();
    if (Cfg().tabMode == 2 && !editing) DrawTabList();
    static OverlayGate gate;
    const Config& c = Cfg();
    const bool shown = gate.Update({c.overlayKey != 0, c.overlayHold, c.overlayAutoHide, (unsigned long long)(c.overlayHideAfter * 1000)},
                                   overlayKeyDown, chat::CurrentPlace() == chat::Place::Game, GetTickCount64());
    if (c.overlayVisible && (menuOpen || shown)) DrawOverlay(menuOpen);
    session::Enable(Cfg().sessionHud);  // off: your stats aren't asked for either
    if (Cfg().sessionHud) DrawSession(menuOpen);
    if (Cfg().gameHud) DrawGameHud(menuOpen);
    if (Cfg().questsHud && Cfg().sessionHud) DrawQuests(menuOpen);  // your progress comes with Session Stats' requests
    CheckTaggedPlayers();
    DrawNotifications(menuOpen);
    if (editing)
        hud::EditorChrome();
    else if (menuOpen)
        DrawMenu();
    if (menuOpen && !editing) DrawNoteEditor();
    if ((!menuOpen || !ImGui::IsAnyItemActive()) && controls::TakeTouched()) SaveConfig();
}

}  // namespace goose::ui
