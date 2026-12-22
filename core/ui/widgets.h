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
// The colour for a mode's own ratio (FKDR, KDR, WLR), each on its own scale.
ImVec4 RatioColor(stats::GameMode mode, double v);
ImVec4 PingColor(int ms);
std::string Ago(long long unixSeconds);  // "5m ago"
std::string PingAge(const std::string& day);  // "2026-11-28" -> "23d"; empty if today
const char* Roman(int n);

void DrawTags(const stats::PlayerStats& s);  // coloured badges, details on hover; "?" if a service couldn't answer
void DrawWinstreak(const stats::PlayerStats& r);  // Bed Wars'

// Text with Minecraft's section-sign colour codes. defaultColor is 0xRRGGBB.
std::string McPlain(const std::string& s);  // codes removed
void McText(const std::string& s, unsigned defaultColor = T().mcPalette[15]);
// A level such as "[1184\u272a]" (PlayerStats::LevelText), against the right edge of a table cell or in line with text.
void LevelCell(const std::string& level);
void LevelInline(const std::string& level);
void McCentered(const std::string& text);   // each line centred in the window

// The top line of a HUD: an icon (icons.h, or null), the title, and a muted detail.
void HudTitle(const char* icon, const char* title, const std::string& detail = {});
// A table's header row: small and muted. right: a bit per column, set for right-aligned ones.
void HeadersRow(unsigned right = 0);
// Text against the right edge of a table cell, with an optional muted suffix. The column is still
// sized by the text alone. True while the mouse is over it.
bool RightText(const ImVec4& color, const std::string& text, const std::string& suffix = {});
// Fonts: HUD code asks for Font().hud / hudStrong / hudSmall; inside the tab list (UseTabFonts(true))
// FontFor maps them to the tab list's own sizes.
void UseTabFonts(bool on);
ImFont* FontFor(ImFont* hudFont);

}  // namespace goose::ui
