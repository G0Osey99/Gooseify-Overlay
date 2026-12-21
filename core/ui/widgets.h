#pragma once
#include <string>
#include <vector>

#include "imgui.h"
#include "stats/hypixel.h"
#include "ui/theme.h"

// Small pieces every screen uses. Colours come from the theme (theme.h).
namespace goose::ui {

ImVec4 Rgb(unsigned rgb, float alpha = 1);  // 0xRRGGBB
ImVec4 FkdrColor(double fkdr);
ImVec4 StarColor(double stars);
ImVec4 PingColor(int ms);
std::string Ago(long long unixSeconds);  // "5m ago"
std::string PingAge(const std::string& day);  // "2026-11-28" -> "23d"; empty if today
const char* Roman(int n);

void DrawTags(const std::vector<stats::Tag>& tags);   // coloured badges, details on hover
void DrawWinstreak(const stats::BedwarsStats& r);

// Text with Minecraft's section-sign colour codes. defaultColor is 0xRRGGBB.
std::string McPlain(const std::string& s);  // codes removed
void McText(const std::string& s, unsigned defaultColor = T().mcPalette[15]);
void McCentered(const std::string& text);   // each line centred in the window

// HUD windows: no title bar, the HUD font and panel, draggable while the menu is open.
// Always call EndHud, whatever BeginHud returned.
bool BeginHud(const char* name, const ImVec2* defaultPos, bool menuOpen, ImGuiWindowFlags extra = 0);
void EndHud();
// The top line of a HUD: an icon (icons.h, or null), the title, and a muted detail.
void HudTitle(const char* icon, const char* title, const std::string& detail = {});
void HeadersRow();  // a table's header row: small and muted
// Fonts: HUD code asks for Font().hud / hudStrong / hudSmall; inside the tab list (UseTabFonts(true))
// FontFor maps them to the tab list's own sizes.
void UseTabFonts(bool on);
ImFont* FontFor(ImFont* hudFont);

}  // namespace goose::ui
