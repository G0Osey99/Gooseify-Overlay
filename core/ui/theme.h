#pragma once
#include "imgui.h"

// Every colour, size and spacing Gooseify's UI uses. Changing the look means changing values here,
// not at the call sites.
namespace goose::ui {

struct Theme {
    // Surfaces
    ImVec4 window{0.07f, 0.07f, 0.09f, 0.96f};   // the menu
    ImVec4 hudPanel{0.07f, 0.07f, 0.09f, 0.9f};  // HUD windows
    ImVec4 tabPanel{0.07f, 0.07f, 0.09f, 1};     // Gooseify's tab list: opaque, it covers the game's own
    ImVec4 popup{0.09f, 0.09f, 0.11f, 0.98f};
    ImVec4 titleBar{0.05f, 0.05f, 0.07f, 1};
    ImVec4 hudBorder{1, 1, 1, 0.12f};  // HUD edges, shown while the menu is open
    ImVec4 none{0, 0, 0, 0};
    ImVec4 rowStripe{1, 1, 1, 0.04f};  // behind every other table row

    // Text
    ImVec4 text{0.92f, 0.92f, 0.95f, 1};
    ImVec4 textBright{1, 1, 1, 1};            // values that matter
    ImVec4 textSoft{0.8f, 0.8f, 0.85f, 1};    // notification bodies, plain counts
    ImVec4 textDim{0.6f, 0.6f, 0.65f, 1};     // column headers and secondary values
    ImVec4 textDisabled{0.55f, 0.55f, 0.6f, 1};
    ImVec4 textUnknown{0.5f, 0.5f, 0.5f, 1};  // no data
    ImVec4 textEstimate{0.75f, 0.75f, 0.9f, 1};  // a figure from another service, or an estimate

    // Accent and status
    ImVec4 accent{0.33f, 1, 1, 1};   // Hypixel aqua: HUD titles, what's selected
    unsigned accentRgb = 0x55FFFF;   // the same, for notifications
    ImVec4 good{0.33f, 1, 0.33f, 1};
    ImVec4 bad{1, 0.33f, 0.33f, 1};
    ImVec4 worse{1, 0.5f, 0.4f, 1};    // below your usual; a button that deletes
    ImVec4 caution{1, 0.67f, 0, 1};
    ImVec4 mild{1, 1, 0.33f, 1};
    ImVec4 party{1, 0.85f, 0.3f, 1};   // party lines in the overlay
    ImVec4 diamond{0.33f, 1, 1, 1};
    ImVec4 emerald{0.33f, 1, 0.33f, 1};

    // Ramps, lowest first. Thresholds live with the code that picks from them.
    ImVec4 fkdr[5] = {{0.67f, 0.67f, 0.67f, 1}, {1, 1, 1, 1}, {1, 0.9f, 0.3f, 1}, {1, 0.6f, 0.2f, 1}, {1, 0.3f, 0.3f, 1}};
    ImVec4 stars[5] = {{0.67f, 0.67f, 0.67f, 1}, {1, 1, 1, 1}, {1, 0.85f, 0.2f, 1}, {0.3f, 0.9f, 1, 1}, {1, 0.4f, 1, 1}};
    // Minecraft's 16 text colours (section-sign codes 0-f), as the game draws them.
    unsigned mcPalette[16] = {0x000000, 0x0000AA, 0x00AA00, 0x00AAAA, 0xAA0000, 0xAA00AA, 0xFFAA00, 0xAAAAAA,
                              0x555555, 0x5555FF, 0x55FF55, 0x55FFFF, 0xFF5555, 0xFF55FF, 0xFFFF55, 0xFFFFFF};

    // Sizes
    float windowRounding = 6, rounding = 4, hudRounding = 4;
    ImVec2 windowPadding{14, 10}, framePadding{8, 4}, itemSpacing{8, 6};
    ImVec2 hudPadding{12, 8}, hudCellPadding{10, 2}, tabCellPadding{10, 3};
};

const Theme& T();

// Applies the theme to ImGui's style (the menu). HUD windows push their own panel colours on top.
void ApplyTheme();

// Fonts, loaded by InitFonts (ui.h). Null when the font file wasn't found: ImGui's default is used.
struct Fonts {
    ImFont* hud = nullptr;   // Segoe UI Bold, rasterised larger than needed so scaling stays sharp
    float hudScale = 1.0f;   // the scale that brings it back to its intended size
    ImFont* menu = nullptr;  // Segoe UI Semibold at the menu's size (no scaling, so popups match)
};
Fonts& Font();

}  // namespace goose::ui
