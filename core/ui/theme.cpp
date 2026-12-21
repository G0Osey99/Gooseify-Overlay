#include "ui/theme.h"

#include <algorithm>
#include <cmath>

#include <windows.h>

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

// The menu's look, matching the HUDs: near-black panels, soft white frames, Hypixel aqua for what's active.
// HUD windows push their own panel colours on top of this.
void ApplyTheme() {
    const Theme& t = T();
    ImGuiStyle& s = ImGui::GetStyle();
    s.WindowRounding = t.windowRounding;
    s.ChildRounding = s.PopupRounding = s.FrameRounding = s.GrabRounding = s.TabRounding = t.rounding;
    s.ScrollbarRounding = t.windowRounding;
    s.WindowPadding = t.windowPadding;
    s.FramePadding = t.framePadding;
    s.ItemSpacing = t.itemSpacing;
    s.WindowBorderSize = 1;
    s.FrameBorderSize = 0;
    s.WindowTitleAlign = {0.5f, 0.5f};
    s.SeparatorTextBorderSize = 1;
    const ImVec4 accent = t.accent;
    auto a = [&](float alpha) { return ImVec4{accent.x, accent.y, accent.z, alpha}; };
    auto w = [](float alpha) { return ImVec4{1, 1, 1, alpha}; };  // white at an alpha
    ImVec4* c = s.Colors;
    c[ImGuiCol_Text] = t.text;
    c[ImGuiCol_TextDisabled] = t.textDisabled;
    c[ImGuiCol_WindowBg] = t.window;
    c[ImGuiCol_ChildBg] = t.none;
    c[ImGuiCol_PopupBg] = t.popup;
    c[ImGuiCol_Border] = w(0.08f);
    c[ImGuiCol_FrameBg] = w(0.06f);
    c[ImGuiCol_FrameBgHovered] = w(0.10f);
    c[ImGuiCol_FrameBgActive] = w(0.14f);
    c[ImGuiCol_TitleBg] = c[ImGuiCol_TitleBgActive] = c[ImGuiCol_TitleBgCollapsed] = t.titleBar;
    c[ImGuiCol_MenuBarBg] = t.titleBar;
    c[ImGuiCol_ScrollbarBg] = t.none;
    c[ImGuiCol_ScrollbarGrab] = w(0.12f);
    c[ImGuiCol_ScrollbarGrabHovered] = w(0.18f);
    c[ImGuiCol_ScrollbarGrabActive] = w(0.24f);
    c[ImGuiCol_CheckMark] = accent;
    c[ImGuiCol_SliderGrab] = a(0.75f);
    c[ImGuiCol_SliderGrabActive] = accent;
    c[ImGuiCol_Button] = w(0.07f);
    c[ImGuiCol_ButtonHovered] = a(0.25f);
    c[ImGuiCol_ButtonActive] = a(0.40f);
    c[ImGuiCol_Header] = w(0.06f);
    c[ImGuiCol_HeaderHovered] = a(0.18f);
    c[ImGuiCol_HeaderActive] = a(0.28f);
    c[ImGuiCol_Separator] = c[ImGuiCol_SeparatorHovered] = c[ImGuiCol_SeparatorActive] = w(0.10f);
    c[ImGuiCol_ResizeGrip] = w(0.05f);
    c[ImGuiCol_ResizeGripHovered] = a(0.30f);
    c[ImGuiCol_ResizeGripActive] = a(0.50f);
    c[ImGuiCol_Tab] = w(0.04f);
    c[ImGuiCol_TabHovered] = a(0.22f);
    c[ImGuiCol_TabSelected] = a(0.14f);
    c[ImGuiCol_TabSelectedOverline] = accent;
    c[ImGuiCol_TabDimmed] = w(0.03f);
    c[ImGuiCol_TabDimmedSelected] = a(0.10f);
    c[ImGuiCol_TableHeaderBg] = t.none;
    c[ImGuiCol_TableBorderStrong] = c[ImGuiCol_TableBorderLight] = w(0.06f);
    c[ImGuiCol_TableRowBgAlt] = t.rowStripe;
    c[ImGuiCol_TextSelectedBg] = a(0.30f);
}

void InitFonts(int screenHeight) {
    ImGuiIO& io = ImGui::GetIO();
    io.Fonts->AddFontDefault();  // stays the default font for the overlay and menu
    // The tab list uses Segoe UI with Segoe UI Symbol merged in for Hypixel's stars and hearts.
    const float base = (std::max)(14.f, (std::min)(36.f, screenHeight / 56.f));
    const float raster = base * 1.5f;
    ApplyTheme();
    const bool symbols = GetFileAttributesW(L"C:\\Windows\\Fonts\\seguisym.ttf") != INVALID_FILE_ATTRIBUTES;
    auto addSymbols = [&](float size) {  // Hypixel's stars and hearts
        if (!symbols) return;
        static const ImWchar range[] = {0x2600, 0x27BF, 0};  // miscellaneous symbols and dingbats
        ImFontConfig merge;
        merge.MergeMode = true;
        io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\seguisym.ttf", size, &merge, range);
    };
    if (GetFileAttributesW(L"C:\\Windows\\Fonts\\segoeuib.ttf") != INVALID_FILE_ATTRIBUTES) {
        Font().hud = io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\segoeuib.ttf", raster);
        if (Font().hud) {
            Font().hudScale = base / raster;
            addSymbols(raster);
        }
    }
    const char* menuFile = GetFileAttributesW(L"C:\\Windows\\Fonts\\seguisb.ttf") != INVALID_FILE_ATTRIBUTES
                               ? "C:\\Windows\\Fonts\\seguisb.ttf"
                               : "C:\\Windows\\Fonts\\segoeuib.ttf";
    if (GetFileAttributesA(menuFile) != INVALID_FILE_ATTRIBUTES) {
        const float menuSize = std::round(base * 0.85f);
        Font().menu = io.Fonts->AddFontFromFileTTF(menuFile, menuSize);
        if (Font().menu) addSymbols(menuSize);
    }
}

}  // namespace goose::ui
