#include "ui/theme.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

#include <windows.h>

#include "config.h"
#include "ui/contrast.h"
#include "ui/fonts_data.h"
#include "ui/hud.h"
#include "ui/icons.h"
#include "ui/ui.h"

namespace goose::ui {

namespace {
Theme g_theme;

ImVec4 Hex(unsigned rgb, float a = 1) {
    return {((rgb >> 16) & 0xFF) / 255.f, ((rgb >> 8) & 0xFF) / 255.f, (rgb & 0xFF) / 255.f, a};
}

unsigned ToRgb(const ImVec4& c) {
    auto b = [](float v) { return (unsigned)std::clamp((int)std::lround(v * 255), 0, 255); };
    return b(c.x) << 16 | b(c.y) << 8 | b(c.z);
}

// Every colour token by name, for export and import.
std::vector<std::pair<std::string, ImVec4*>> Tokens(Theme& t) {
    std::vector<std::pair<std::string, ImVec4*>> v = {
        {"sidebar", &t.sidebar}, {"window", &t.window}, {"card", &t.card}, {"raised", &t.raised},
        {"hudPanel", &t.hudPanel}, {"tabPanel", &t.tabPanel}, {"popup", &t.popup}, {"titleBar", &t.titleBar},
        {"hairline", &t.hairline}, {"hudBorder", &t.hudBorder}, {"rowStripe", &t.rowStripe},
        {"text", &t.text}, {"textBright", &t.textBright}, {"textSoft", &t.textSoft}, {"textDim", &t.textDim},
        {"textDisabled", &t.textDisabled}, {"textUnknown", &t.textUnknown}, {"textEstimate", &t.textEstimate},
        {"title", &t.title}, {"accent", &t.accent}, {"onAccent", &t.onAccent}, {"good", &t.good}, {"bad", &t.bad},
        {"worse", &t.worse}, {"caution", &t.caution}, {"mild", &t.mild}, {"party", &t.party},
        {"diamond", &t.diamond}, {"emerald", &t.emerald},
    };
    for (int i = 0; i < 5; ++i) {
        v.push_back({"fkdr" + std::to_string(i), &t.fkdr[i]});
    }
    return v;
}

std::string ToHex(const ImVec4& c) {
    char buf[16];
    snprintf(buf, sizeof buf, "#%06x%02x", ToRgb(c), (unsigned)std::clamp((int)std::lround(c.w * 255), 0, 255));
    return buf;
}

bool FromHex(const std::string& s, ImVec4& out) {
    if ((s.size() != 7 && s.size() != 9) || s[0] != '#') return false;
    unsigned v = 0;
    for (size_t i = 1; i < s.size(); ++i) {
        const char c = s[i];
        const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (d < 0) return false;
        v = v << 4 | (unsigned)d;
    }
    out = s.size() == 7 ? Hex(v) : Hex(v >> 8, (v & 0xFF) / 255.f);
    return true;
}

// Dark text on light accents, light text on dark ones.
ImVec4 OnAccent(const ImVec4& a) {
    const float lum = 0.2126f * a.x + 0.7152f * a.y + 0.0722f * a.z;
    return lum > 0.45f ? ImVec4{0.04f, 0.05f, 0.07f, 1} : ImVec4{1, 1, 1, 1};
}

Theme Build(const std::string& preset) {
    Theme t;
    if (preset == "midnight") {  // OLED black: surfaces drop to true black, hairlines carry the edges
        t.sidebar = Hex(0x000000);
        t.window = Hex(0x000000, 0.98f);
        t.card = Hex(0x0a0a0b);
        t.raised = Hex(0x161618);
        t.hudPanel = Hex(0x000000, 0.95f);
        t.tabPanel = Hex(0x000000);
        t.popup = Hex(0x0a0a0b, 0.99f);
        t.titleBar = Hex(0x000000);
        t.hairline = {0.93f, 0.93f, 0.93f, 0.10f};
    } else if (preset == "hypixel") {  // Hypixel's aqua for what's selected, its gold for titles
        t.accent = Hex(0x55ffff);
        t.title = Hex(0xffaa00);
        t.party = Hex(0xffaa00);
    }
    return t;
}
}  // namespace

const Theme& T() { return g_theme; }

unsigned OnPanel(unsigned rgb) {
    const ImVec4& p = g_theme.hudPanel;
    auto over = [&](float c) { return c * p.w + (1 - p.w); };  // the panel, with snow behind it
    return Legible(rgb, ToRgb({over(p.x), over(p.y), over(p.z), 1}));
}

const std::vector<Preset>& Presets() {
    static const std::vector<Preset> presets = {
        {"dark", "Gooseify Dark", "Graphite panels and a sky-blue accent"},
        {"midnight", "Midnight", "True black, for OLED screens"},
        {"hypixel", "Hypixel", "Aqua accents and gold titles"},
    };
    return presets;
}

unsigned PresetAccent() { return ToRgb(Build(Cfg().theme).accent); }

void ReloadTheme() {
    const Config& c = Cfg();
    Theme t = Build(c.theme);
    for (const auto& [name, hex] : c.themeColors)
        for (auto& [token, color] : Tokens(t))
            if (token == name) FromHex(hex, *color);
    if (c.accent) t.accent = Hex(c.accent);
    if (c.colorblind) {
        // Okabe-Ito colours: good and bad differ in hue and lightness without red against green.
        t.good = Hex(0x56b4e9);
        t.bad = Hex(0xec6f1c);  // Okabe-Ito vermillion, lightened to read on a HUD over snow
        t.worse = Hex(0xe69f00);
        t.caution = Hex(0xe69f00);
        t.mild = Hex(0xf0e442);
        t.fkdr[2] = Hex(0xf0e442);
        t.fkdr[3] = Hex(0xe69f00);
        t.fkdr[4] = Hex(0xec6f1c);
    }
    t.accentRgb = ToRgb(t.accent);
    t.onAccent = OnAccent(t.accent);
    g_theme = t;
    for (unsigned& c : g_theme.mcPalette) c = OnPanel(c);
    ApplyTheme(Font().uiScale);
}

std::string ExportTheme() {
    nlohmann::json colors = nlohmann::json::object();
    for (auto& [token, color] : Tokens(g_theme)) colors[token] = ToHex(*color);
    return nlohmann::json{{"gooseifyTheme", 1}, {"base", Cfg().theme}, {"colors", colors}}.dump(2);
}

bool ImportTheme(const std::string& text, std::string& error) {
    const auto j = nlohmann::json::parse(text, nullptr, false);
    if (!j.is_object() || !j.contains("gooseifyTheme")) {
        error = "That isn't a Gooseify theme";
        return false;
    }
    const auto colors = j.find("colors");
    if (colors == j.end() || !colors->is_object()) {
        error = "The theme has no colours";
        return false;
    }
    std::vector<std::pair<std::string, std::string>> imported;
    Theme probe;
    const auto tokens = Tokens(probe);
    for (auto it = colors->begin(); it != colors->end(); ++it) {
        ImVec4 c;
        const bool known = std::any_of(tokens.begin(), tokens.end(), [&](const auto& t) { return t.first == it.key(); });
        if (known && it.value().is_string() && FromHex(it.value().get<std::string>(), c))
            imported.emplace_back(it.key(), it.value().get<std::string>());
    }
    if (imported.empty()) {
        error = "None of the theme's colours could be read";
        return false;
    }
    const auto named = j.find("base");
    const std::string base = named != j.end() && named->is_string() ? named->get<std::string>() : "dark";
    const bool knownBase = std::any_of(Presets().begin(), Presets().end(), [&](const Preset& p) { return base == p.id; });
    Cfg().theme = knownBase ? base : "dark";
    Cfg().accent = 0;  // the imported colours include its accent
    Cfg().themeColors = std::move(imported);
    ReloadTheme();
    return true;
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

float MenuScale(int screenHeight) {
    // Designed at 1080p, times the user's Menu size; but never bigger than the window can hold
    // (the menu is 880 x 600 at scale 1), so it fits even Minecraft's default 854 x 480 window.
    const float wanted = std::clamp(screenHeight / 1080.f, 0.85f, 2.0f) * Cfg().menuScale;
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    const float w = display.x > 0 ? display.x : screenHeight * 16 / 9.f;
    const float fits = (std::min)(w * 0.96f / 880.f, screenHeight * 0.96f / 600.f);
    return std::round((std::max)(0.5f, (std::min)(wanted, fits)) * 100) / 100;
}

bool FontsNeedRebuild(int screenHeight) {
    const Fonts& f = Font();
    const bool changed = screenHeight > 0 &&
                         (screenHeight != f.height || std::fabs(MenuScale(screenHeight) - f.uiScale) > 0.001f || std::fabs(Cfg().hudScale * hud::MaxScale() - f.hudRaster) > 0.001f ||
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

void InitFonts(int screenHeight, bool menuOnly) {
    ImGuiIO& io = ImGui::GetIO();
    io.Fonts->Clear();
    Fonts& f = Font();
    f.height = screenHeight;
    f.hudRaster = Cfg().hudScale * hud::MaxScale();  // the biggest HUD; smaller ones scale down
    f.tabRaster = Cfg().tabScale;
    // HUD text follows the game's GUI size (the window height / 56); the menu has its own size.
    f.uiScale = MenuScale(screenHeight);
    const float ui = f.uiScale;
    // A floor keeps text readable in small windows.
    auto px = [](float size, float floor) { return (std::max)(floor, std::round(size)); };
    const float hud = px(std::clamp(screenHeight / 56.f, 12.f, 40.f) * f.hudRaster, 12);
    const float tab = px(std::clamp(screenHeight / 56.f, 12.f, 40.f) * Cfg().tabScale, 12);
    f.menu = AddFont(kInterMedium, kInterMediumSize, px(14 * ui, 12));  // first: the default font
    f.menuStrong = AddFont(kInterSemiBold, kInterSemiBoldSize, px(14 * ui, 12));
    f.menuTitle = AddFont(kInterSemiBold, kInterSemiBoldSize, px(20 * ui, 16));
    f.menuBrand = AddFont(kInterSemiBold, kInterSemiBoldSize, px(24 * ui, 18));
    f.menuSmall = AddFont(kInterMedium, kInterMediumSize, px(12 * ui, 12));
    if (menuOnly) {
        f.hud = f.tab = f.menu;
        f.hudStrong = f.tabStrong = f.menuStrong;
        f.hudSmall = f.tabSmall = f.menuSmall;
        io.FontDefault = f.menu;
        ReloadTheme();
        return;
    }
    f.hud = AddFont(kInterMedium, kInterMediumSize, hud);
    f.hudStrong = AddFont(kInterSemiBold, kInterSemiBoldSize, hud);
    f.hudSmall = AddFont(kInterMedium, kInterMediumSize, px(hud * 0.85f, 12));
    f.tab = AddFont(kInterMedium, kInterMediumSize, tab);
    f.tabStrong = AddFont(kInterSemiBold, kInterSemiBoldSize, tab);
    f.tabSmall = AddFont(kInterMedium, kInterMediumSize, px(tab * 0.85f, 12));
    io.FontDefault = f.menu;
    ReloadTheme();
}

}  // namespace goose::ui
