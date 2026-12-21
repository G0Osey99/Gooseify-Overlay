#pragma once
#include <string>
#include <vector>

#include "imgui.h"

// Every colour, size and spacing Gooseify's UI uses (docs/DESIGN.md explains the choices). Changing
// the look means changing values here, not at the call sites.
namespace goose::ui {

struct Theme {
    // Surfaces: one graphite ramp, darkest first. HUDs sit over a bright game, so they're the
    // darker steps with a little transparency.
    ImVec4 sidebar{0.059f, 0.059f, 0.063f, 1};   // #0f0f10, the menu's navigation
    ImVec4 window{0.078f, 0.078f, 0.082f, 0.98f};  // #141415, the menu
    ImVec4 card{0.098f, 0.098f, 0.106f, 1};      // #19191b, groups inside the menu
    ImVec4 raised{0.137f, 0.137f, 0.145f, 1};    // #232325, inputs, hovered rows, the selected nav item
    ImVec4 hudPanel{0.078f, 0.078f, 0.082f, 0.94f};  // opaque enough for muted text to hold 4.5:1 over snow
    ImVec4 tabPanel{0.078f, 0.078f, 0.082f, 1};  // Gooseify's tab list: opaque, it covers the game's own
    ImVec4 popup{0.098f, 0.098f, 0.106f, 0.99f};
    ImVec4 titleBar{0.059f, 0.059f, 0.063f, 1};
    ImVec4 hairline{0.93f, 0.93f, 0.93f, 0.08f};  // borders: primary text at 8%
    ImVec4 hudBorder{0.93f, 0.93f, 0.93f, 0.14f};  // HUD edges, shown while the menu is open
    ImVec4 none{0, 0, 0, 0};
    ImVec4 rowStripe{0.93f, 0.93f, 0.93f, 0.035f};  // behind every other table row

    // Text: three roles (primary, secondary, muted) plus a few states.
    ImVec4 text{0.929f, 0.929f, 0.929f, 1};       // #ededed primary
    ImVec4 textBright{1, 1, 1, 1};                // the one value that matters in a row
    ImVec4 textSoft{0.631f, 0.631f, 0.651f, 1};   // #a1a1a6 secondary
    ImVec4 textDim{0.565f, 0.565f, 0.588f, 1};    // #909096 muted: headers, captions, units (4.5:1 on a HUD over white)
    ImVec4 textDisabled{0.467f, 0.467f, 0.486f, 1};
    ImVec4 textUnknown{0.565f, 0.565f, 0.588f, 1};  // no data: as muted as text can be and still be read
    ImVec4 textEstimate{0.66f, 0.72f, 0.84f, 1};  // a figure from another service, or an estimate

    // Accent and status. The accent marks what's selected or on; it's never decoration.
    ImVec4 title{0.929f, 0.929f, 0.929f, 1};  // HUD titles
    ImVec4 accent{0.42f, 0.71f, 1.0f, 1};    // #6cb4ff, a clear sky blue
    unsigned accentRgb = 0x6CB4FF;           // the same, for notifications
    ImVec4 onAccent{0.04f, 0.07f, 0.12f, 1};  // text and knobs on an accent fill
    ImVec4 good{0.298f, 0.765f, 0.541f, 1};  // #4cc38a
    ImVec4 bad{0.941f, 0.384f, 0.373f, 1};   // #f0625f
    ImVec4 worse{0.94f, 0.52f, 0.45f, 1};    // below your usual; a button that deletes
    ImVec4 caution{0.96f, 0.65f, 0.14f, 1};  // #f5a524
    ImVec4 mild{0.91f, 0.83f, 0.30f, 1};
    ImVec4 party{0.96f, 0.80f, 0.36f, 1};    // party lines in the overlay
    ImVec4 diamond{0.33f, 0.87f, 0.92f, 1};
    ImVec4 emerald{0.30f, 0.86f, 0.47f, 1};

    // The stats ramps are the one place with rich colour: they are the content. Lowest first;
    // thresholds live with the code that picks from them.
    ImVec4 fkdr[5] = {{0.55f, 0.55f, 0.57f, 1}, {0.93f, 0.93f, 0.93f, 1}, {0.95f, 0.82f, 0.29f, 1},
                      {0.96f, 0.58f, 0.23f, 1}, {0.94f, 0.33f, 0.31f, 1}};
    ImVec4 stars[5] = {{0.63f, 0.63f, 0.65f, 1}, {0.93f, 0.93f, 0.93f, 1}, {0.95f, 0.79f, 0.30f, 1},
                       {0.31f, 0.82f, 0.88f, 1}, {0.91f, 0.47f, 0.98f, 1}};
    // Minecraft's 16 text colours (section-sign codes 0-f); ReloadTheme lightens the dark ones to read on a panel.
    unsigned mcPalette[16] = {0x000000, 0x0000AA, 0x00AA00, 0x00AAAA, 0xAA0000, 0xAA00AA, 0xFFAA00, 0xAAAAAA,
                              0x555555, 0x5555FF, 0x55FF55, 0x55FFFF, 0xFF5555, 0xFF55FF, 0xFFFF55, 0xFFFFFF};

    // Sizes, in pixels at 1080p (the menu scales with the window; HUDs with their own size setting).
    // A 4 px grid; radii nest (inner = outer - padding).
    float windowRounding = 12, rounding = 8, smallRounding = 4, hudRounding = 8;
    ImVec2 windowPadding{16, 16}, framePadding{10, 6}, itemSpacing{8, 8}, itemInnerSpacing{8, 4};
    ImVec2 hudPadding{12, 8}, hudCellPadding{8, 2}, tabCellPadding{10, 3};
    float scrollbarSize = 10;
};

const Theme& T();  // the theme in use
// A Minecraft or service colour (0xRRGGBB), lightened if it has to be to read on a HUD (4.5:1, over snow).
unsigned OnPanel(unsigned rgb);

// Presets, all in the same graphite style. Index 0 is the default.
struct Preset {
    const char* id;    // as stored in config.json
    const char* name;  // as shown in the menu
    const char* about;
};
const std::vector<Preset>& Presets();

// Rebuilds the theme from the config (preset, accent, colourblind option, imported colours) and
// applies it. Call after changing any of those.
void ReloadTheme();
unsigned PresetAccent();  // the current preset's own accent, 0xRRGGBB
// Applies the theme to ImGui's style (the menu), scaled for the window. HUD windows push their own
// panel colours on top.
void ApplyTheme(float scale);

// The current theme as JSON to share, and back. Import keeps the config untouched on failure.
std::string ExportTheme();
bool ImportTheme(const std::string& json, std::string& error);

// Fonts, all Inter (medium for text, semibold for titles and names) with the Lucide icons merged in.
// Each is rasterised at the size it's drawn at, and rebuilt when that changes (see FontsNeedRebuild),
// so text stays sharp at every window and HUD size.
struct Fonts {
    ImFont* menu = nullptr;  // the default font
    ImFont* menuStrong = nullptr;
    ImFont* menuTitle = nullptr;  // page titles
    ImFont* menuBrand = nullptr;  // the mark and wordmark in the menu header
    ImFont* menuSmall = nullptr;  // descriptions under settings
    ImFont* hud = nullptr;
    ImFont* hudStrong = nullptr;  // HUD titles
    ImFont* hudSmall = nullptr;   // column headers, captions
    ImFont* tab = nullptr;        // Gooseify's tab list, which has its own size
    ImFont* tabStrong = nullptr;
    ImFont* tabSmall = nullptr;
    float uiScale = 1;           // the menu's scale: window height / 1080, within limits
    float hudRaster = 1;         // the HUD size the HUD fonts were made for (global size x largest per-HUD size)
    float tabRaster = 1;         // the same for the tab list
    int height = 0;              // the window height they were made for
};
Fonts& Font();

// True when the window or a HUD size changed and has held still for a moment: call InitFonts again
// (between frames) and recreate the font texture.
bool FontsNeedRebuild(int screenHeight);
float MenuScale(int screenHeight);  // the menu's scale: window height, Menu size, and what fits

}  // namespace goose::ui
