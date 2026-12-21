#include "ui/theme.h"

#include <algorithm>
#include <cmath>

#include <windows.h>

#include "config.h"
#include "ui/fonts_data.h"
#include "ui/icons.h"
#include "ui/ui.h"

namespace goose::ui {

const Theme& T() {
    static const Theme theme;
    return theme;
}

Fonts& Font() {
    static Fonts fonts;
    return fonts;
}

// The menu's look: graphite surfaces, hairline borders, the accent only for what's on or selected.
void ApplyTheme(float scale) {
    const Theme& t = T();
    ImGuiStyle& s = ImGui::GetStyle();
    s = ImGuiStyle();
    s.WindowRounding = t.windowRounding;
    s.ChildRounding = s.FrameRounding = s.PopupRounding = s.GrabRounding = s.TabRounding = t.rounding;
    s.ScrollbarRounding = t.rounding;
    s.WindowPadding = t.windowPadding;
    s.FramePadding = t.framePadding;
    s.ItemSpacing = t.itemSpacing;
    s.ItemInnerSpacing = t.itemInnerSpacing;
    s.ScrollbarSize = t.scrollbarSize;
    s.GrabMinSize = 12;
    s.WindowBorderSize = 1;
    s.ChildBorderSize = 1;
    s.PopupBorderSize = 1;
    s.FrameBorderSize = 0;
    s.WindowTitleAlign = {0, 0.5f};
    s.SeparatorTextBorderSize = 1;
    s.SeparatorTextPadding = {0, 4};
    s.CellPadding = {8, 6};
    s.HoverDelayNormal = 0.35f;
    const ImVec4 accent = t.accent;
    auto a = [&](float alpha) { return ImVec4{accent.x, accent.y, accent.z, alpha}; };
    auto w = [&](float alpha) { return ImVec4{t.text.x, t.text.y, t.text.z, alpha}; };  // primary text at an alpha
    ImVec4* c = s.Colors;
    c[ImGuiCol_Text] = t.text;
    c[ImGuiCol_TextDisabled] = t.textDim;
    c[ImGuiCol_WindowBg] = t.window;
    c[ImGuiCol_ChildBg] = t.none;
    c[ImGuiCol_PopupBg] = t.popup;
    c[ImGuiCol_Border] = t.hairline;
    c[ImGuiCol_BorderShadow] = t.none;
    c[ImGuiCol_FrameBg] = t.raised;
    c[ImGuiCol_FrameBgHovered] = w(0.12f);
    c[ImGuiCol_FrameBgActive] = w(0.16f);
    c[ImGuiCol_TitleBg] = c[ImGuiCol_TitleBgActive] = c[ImGuiCol_TitleBgCollapsed] = t.titleBar;
    c[ImGuiCol_MenuBarBg] = t.titleBar;
    c[ImGuiCol_ScrollbarBg] = t.none;
    c[ImGuiCol_ScrollbarGrab] = w(0.10f);
    c[ImGuiCol_ScrollbarGrabHovered] = w(0.16f);
    c[ImGuiCol_ScrollbarGrabActive] = w(0.22f);
    c[ImGuiCol_CheckMark] = accent;
    c[ImGuiCol_SliderGrab] = w(0.85f);
    c[ImGuiCol_SliderGrabActive] = t.textBright;
    c[ImGuiCol_Button] = t.raised;
    c[ImGuiCol_ButtonHovered] = w(0.12f);
    c[ImGuiCol_ButtonActive] = w(0.16f);
    c[ImGuiCol_Header] = t.raised;
    c[ImGuiCol_HeaderHovered] = w(0.08f);
    c[ImGuiCol_HeaderActive] = w(0.12f);
    c[ImGuiCol_Separator] = c[ImGuiCol_SeparatorHovered] = c[ImGuiCol_SeparatorActive] = t.hairline;
    c[ImGuiCol_ResizeGrip] = t.none;
    c[ImGuiCol_ResizeGripHovered] = w(0.16f);
    c[ImGuiCol_ResizeGripActive] = w(0.24f);
    c[ImGuiCol_Tab] = t.none;
    c[ImGuiCol_TabHovered] = t.raised;
    c[ImGuiCol_TabSelected] = t.raised;
    c[ImGuiCol_TabSelectedOverline] = accent;
    c[ImGuiCol_TabDimmed] = t.none;
    c[ImGuiCol_TabDimmedSelected] = t.raised;
    c[ImGuiCol_TableHeaderBg] = t.none;
    c[ImGuiCol_TableBorderStrong] = c[ImGuiCol_TableBorderLight] = t.hairline;
    c[ImGuiCol_TableRowBgAlt] = t.rowStripe;
    c[ImGuiCol_TextSelectedBg] = a(0.30f);
    c[ImGuiCol_NavCursor] = accent;
    c[ImGuiCol_ModalWindowDimBg] = {0, 0, 0, 0.5f};
    s.ScaleAllSizes(scale);
}

namespace {
float g_pendingSince = -1;  // ImGui time a size change was first seen; -1 when nothing changed

ImFont* AddFont(const unsigned char* data, unsigned size, float px) {
    ImGuiIO& io = ImGui::GetIO();
    ImFontConfig cfg;
    cfg.FontDataOwnedByAtlas = false;  // the arrays live in the DLL
    cfg.OversampleH = 2;
    cfg.OversampleV = 1;
    cfg.PixelSnapH = false;
    ImFont* font = io.Fonts->AddFontFromMemoryTTF((void*)data, (int)size, px, &cfg);
    // Lucide icons, square and centred on the text's x-height.
    static const ImWchar icons[] = {ICON_MIN, ICON_MAX, 0};
    ImFontConfig merge;
    merge.FontDataOwnedByAtlas = false;
    merge.MergeMode = true;
    merge.PixelSnapH = true;
    merge.GlyphMinAdvanceX = std::round(px * 1.1f);
    merge.GlyphOffset = {0, std::round(px * 0.14f)};
    io.Fonts->AddFontFromMemoryTTF((void*)kLucide, (int)kLucideSize, std::round(px * 1.05f), &merge, icons);
    // Hypixel's stars and hearts, which Inter lacks: Segoe UI Symbol where Windows has it.
    if (GetFileAttributesW(L"C:\\Windows\\Fonts\\seguisym.ttf") != INVALID_FILE_ATTRIBUTES) {
        static const ImWchar range[] = {0x2600, 0x27BF, 0};
        ImFontConfig sym;
        sym.MergeMode = true;
        io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\seguisym.ttf", px, &sym, range);
    }
    return font;
}
}  // namespace

bool FontsNeedRebuild(int screenHeight) {
    const Fonts& f = Font();
    const bool changed = screenHeight > 0 &&
                         (screenHeight != f.height || std::fabs(Cfg().hudScale - f.hudRaster) > 0.001f ||
                          std::fabs(Cfg().tabScale - f.tabRaster) > 0.001f);
    if (!changed) {
        g_pendingSince = -1;
        return false;
    }
    // Wait until a slider is let go and the size has held for a moment; meanwhile the old fonts are
    // scaled, which is slightly soft but instant.
    const float now = (float)ImGui::GetTime();
    if (g_pendingSince < 0 || ImGui::IsMouseDown(ImGuiMouseButton_Left)) g_pendingSince = now;
    return f.height == 0 || now - g_pendingSince > 0.3f;
}

void InitFonts(int screenHeight) {
    ImGuiIO& io = ImGui::GetIO();
    io.Fonts->Clear();
    Fonts& f = Font();
    f.height = screenHeight;
    f.hudRaster = Cfg().hudScale;
    f.tabRaster = Cfg().tabScale;
    // The menu is designed at 1080p; HUD text follows the game's GUI size (the window height / 56).
    f.uiScale = std::clamp(screenHeight / 1080.f, 0.85f, 2.0f);
    const float ui = f.uiScale;
    const float hud = std::round(std::clamp(screenHeight / 56.f, 12.f, 40.f) * Cfg().hudScale);
    const float tab = std::round(std::clamp(screenHeight / 56.f, 12.f, 40.f) * Cfg().tabScale);
    f.menu = AddFont(kInterMedium, kInterMediumSize, std::round(14 * ui));  // first: the default font
    f.menuStrong = AddFont(kInterSemiBold, kInterSemiBoldSize, std::round(14 * ui));
    f.menuTitle = AddFont(kInterSemiBold, kInterSemiBoldSize, std::round(20 * ui));
    f.menuSmall = AddFont(kInterMedium, kInterMediumSize, std::round(12 * ui));
    f.hud = AddFont(kInterMedium, kInterMediumSize, hud);
    f.hudStrong = AddFont(kInterSemiBold, kInterSemiBoldSize, hud);
    f.hudSmall = AddFont(kInterMedium, kInterMediumSize, std::round(hud * 0.8f));
    f.tab = AddFont(kInterMedium, kInterMediumSize, tab);
    f.tabStrong = AddFont(kInterSemiBold, kInterSemiBoldSize, tab);
    f.tabSmall = AddFont(kInterMedium, kInterMediumSize, std::round(tab * 0.8f));
    io.FontDefault = f.menu;
    ApplyTheme(ui);
}

}  // namespace goose::ui
