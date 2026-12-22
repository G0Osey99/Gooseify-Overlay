// Small pieces every screen uses: colours for stats, Minecraft-formatted text, HUD windows.
#include "ui/icons.h"
#include "ui/theme.h"
#include "ui/widgets.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <ctime>
#include <string>
#include <unordered_set>
#include <vector>
#include "config.h"
#include "core.h"
#include "game/autoplay.h"
#include "game/chat.h"
#include "game/game.h"
#include "game/jvm.h"
#include "game/log_watcher.h"
#include "imgui.h"
#include "imgui_internal.h"
#include "notify.h"
#include <windows.h>
#include "stats/encounters.h"
#include "stats/hypixel.h"
#include "stats/providers.h"
#include "stats/quests.h"
#include "stats/session.h"

namespace goose::ui {

namespace {
bool g_inTab = false;  // between BeginTabFonts and EndTabFonts: the tab list's sizes apply
}  // namespace

void UseTabFonts(bool on) { g_inTab = on; }

// The tab list's counterpart of a HUD font, while it is being drawn.
ImFont* FontFor(ImFont* hudFont) {
    if (!g_inTab) return hudFont;
    const Fonts& f = Font();
    return hudFont == f.hudStrong ? f.tabStrong : hudFont == f.hudSmall ? f.tabSmall : f.tab;
}

std::string Ago(long long unixSeconds) {
    const long long s = (long long)std::time(nullptr) - unixSeconds;
    if (s < 60) return "just now";
    if (s < 3600) return std::to_string(s / 60) + "m ago";
    if (s < 86400) return std::to_string(s / 3600) + "h ago";
    return std::to_string(s / 86400) + "d ago";
}

namespace {
// The ramp step for v, given the four thresholds where the colour changes.
int Step(double v, const float (&steps)[4]) {
    int i = 0;
    while (i < 4 && v >= steps[i]) ++i;
    return i;
}
}  // namespace

ImVec4 FkdrColor(double v) { return T().fkdr[Step(v, Cfg().fkdrSteps)]; }
ImVec4 RatioColor(stats::GameMode mode, double v) {
    if (mode == stats::GameMode::Bedwars) return FkdrColor(v);
    return T().fkdr[Step(v, mode == stats::GameMode::SkyWars ? Cfg().kdrSteps : Cfg().wlrSteps)];
}
ImVec4 Rgb(unsigned c, float alpha) {
    return {((c >> 16) & 0xFF) / 255.f, ((c >> 8) & 0xFF) / 255.f, (c & 0xFF) / 255.f, alpha};
}

// Coloured badges, e.g. "S BC"; an unverified report has a question mark, "BC?". Hover (with the menu open) for details.
// A service that couldn't be asked shows as "?", one still to answer as "...": neither means clean.
void DrawTags(const stats::PlayerStats& s) {
    bool first = true;
    for (const auto& t : s.tags) {
        if (!first) ImGui::SameLine(0, 4);
        first = false;
        ImGui::TextColored(Rgb(OnPanel(t.color)), "%s%s", t.shortText.c_str(), t.verified ? "" : "?");
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s: %s%s%s%s", t.source.c_str(), t.label.c_str(), t.verified ? "" : " (unverified)",
                              t.reason.empty() ? "" : "\n", t.reason.c_str());
    }
    if (!s.tagsFailed && !s.tagsPending) return;
    if (!first) ImGui::SameLine(0, 4);
    ImGui::TextColored(T().textDim, "%s", s.tagsFailed ? "?" : "...");
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip(s.tagsFailed ? "Couldn't check %s" : "Checking %s",
                          stats::providers::Names(s.tagsFailed ? s.tagsFailed : s.tagsPending).c_str());
}

bool RightText(const ImVec4& color, const std::string& text, const std::string& suffix) {
    const float textW = ImGui::CalcTextSize(text.c_str()).x;
    const float gap = suffix.empty() ? 0.f : 4.f;
    const float w = textW + gap + (suffix.empty() ? 0.f : ImGui::CalcTextSize(suffix.c_str()).x);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float x = p.x + (std::max)(0.f, std::floor(ImGui::GetContentRegionAvail().x - w)), h = ImGui::GetTextLineHeight();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddText({x, p.y}, ImGui::GetColorU32(color), text.c_str());
    if (!suffix.empty()) dl->AddText({x + textW + gap, p.y}, ImGui::GetColorU32(T().textDim), suffix.c_str());
    // Drawn directly, with the item left at the cell's start: a column that was once wide can shrink again.
    ImGui::Dummy({w, h});
    return ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect({x, p.y}, {x + w, p.y + h});
}

void DrawWinstreak(const stats::PlayerStats& r) {
    if (r.winstreak < 0) {
        RightText(ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled), "?");  // hidden in the player's API settings
    } else if (r.winstreakFromBordic) {
        if (RightText(T().textEstimate, (r.winstreakApprox ? "~" : "") + std::to_string(r.winstreak)))
            ImGui::SetTooltip(r.winstreakApprox ? "Hidden on Hypixel; Bordic's estimate" : "Hidden on Hypixel; from Bordic");
    } else {
        RightText(T().text, std::to_string(r.winstreak));
    }
}

namespace {

// ---- Minecraft-formatted text (section sign + colour code) ----------------------------------

int McColorIndex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + c - 'a';
    if (c >= 'A' && c <= 'F') return 10 + c - 'A';
    return -1;
}

}  // namespace

std::string McPlain(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if ((unsigned char)s[i] == 0xC2 && i + 2 < s.size() && (unsigned char)s[i + 1] == 0xA7) {
            i += 2;  // skip the sign and its code
            continue;
        }
        out += s[i];
    }
    return out;
}

namespace {
// Calls draw(text, colour) for each stretch of one colour. Formatting codes (bold etc.) are ignored.
template <typename Draw>
void ColorRuns(const std::string& s, unsigned defaultColor, Draw draw) {
    unsigned color = defaultColor;
    std::string run;
    auto flush = [&] {
        if (!run.empty()) draw(run, color);
        run.clear();
    };
    for (size_t i = 0; i < s.size(); ++i) {
        if ((unsigned char)s[i] == 0xC2 && i + 2 < s.size() && (unsigned char)s[i + 1] == 0xA7) {
            const char code = s[i + 2];
            i += 2;
            const int idx = McColorIndex(code);
            if (idx < 0 && code != 'r' && code != 'R') continue;  // bold, italic, obfuscated...
            flush();
            color = idx >= 0 ? T().mcPalette[idx] : defaultColor;
            continue;
        }
        run += s[i];
    }
    flush();
}

// Hypixel's stars and emblems that this font lacks (Windows' symbol font has most), as our own star icon.
std::string WithStars(const std::string& s) {
    std::string out;
    for (const char *p = s.c_str(), *end = p + s.size(); p < end;) {
        unsigned c = 0;
        const int n = (std::max)(1, ImTextCharFromUtf8(&c, p, end));
        if (c > 0xFF && !ImGui::GetFont()->FindGlyphNoFallback((ImWchar)c)) out += ICON_STAR;
        else out.append(p, n);
        p += n;
    }
    return out;
}

void DrawLevel(const std::string& level, bool right) {
    const std::string text = WithStars(level);
    const float w = ImGui::CalcTextSize(McPlain(text).c_str()).x;
    ImVec2 p = ImGui::GetCursorScreenPos();
    if (right) p.x += (std::max)(0.f, std::floor(ImGui::GetContentRegionAvail().x - w));
    ColorRuns(text, T().mcPalette[7], [&](const std::string& run, unsigned color) {
        ImGui::GetWindowDrawList()->AddText(p, ImGui::GetColorU32(Rgb(color)), run.c_str());
        p.x += ImGui::CalcTextSize(run.c_str()).x;
    });
    ImGui::Dummy({w, ImGui::GetTextLineHeight()});  // at the cell's start, as in RightText
}
}  // namespace

void LevelCell(const std::string& level) { DrawLevel(level, true); }
void LevelInline(const std::string& level) { DrawLevel(level, false); }

// One line of text with Minecraft colour codes.
void McText(const std::string& s, unsigned defaultColor) {
    bool first = true;
    ColorRuns(s, defaultColor, [&](const std::string& run, unsigned color) {
        if (!first) ImGui::SameLine(0, 0);
        first = false;
        ImGui::PushStyleColor(ImGuiCol_Text, Rgb(color));
        ImGui::TextUnformatted(run.c_str());
        ImGui::PopStyleColor();
    });
    if (first) ImGui::NewLine();  // keep empty lines as lines
}

// Header or footer: each line centred in the window.
void McCentered(const std::string& text) {
    size_t start = 0;
    while (start <= text.size()) {
        size_t end = text.find('\n', start);
        if (end == std::string::npos) end = text.size();
        const std::string line = text.substr(start, end - start);
        const float w = ImGui::CalcTextSize(McPlain(line).c_str()).x;
        const float avail = ImGui::GetContentRegionAvail().x;
        if (avail > w) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (avail - w) * 0.5f);
        McText(line);
        start = end + 1;
    }
}

// How long ago Bordic last recorded a player's ping: "2026-11-28" -> "23d", "1mo20d", "2y". Empty if today.
std::string PingAge(const std::string& day) {
    int y = 0, m = 0, d = 0;
    if (sscanf_s(day.c_str(), "%d-%d-%d", &y, &m, &d) != 3) return {};
    std::tm tm{};
    tm.tm_year = y - 1900;
    tm.tm_mon = m - 1;
    tm.tm_mday = d;
    const time_t then = _mkgmtime(&tm);
    if (then == -1) return {};
    const long long days = ((long long)std::time(nullptr) - then) / 86400;
    if (days < 1) return {};
    if (days < 30) return std::to_string(days) + "d";
    if (days < 365) return std::to_string(days / 30) + "mo" + (days % 30 ? std::to_string(days % 30) + "d" : "");
    return std::to_string(days / 365) + "y";
}

ImVec4 PingColor(int ms) {
    const Theme& t = T();
    return ms <= 0 ? t.textUnknown : ms < 75 ? t.good : ms < 150 ? t.mild : ms < 300 ? t.caution : t.bad;
}

// The panel's top line: an icon, the title in the strong face, and an optional muted detail.
void HudTitle(const char* icon, const char* title, const std::string& detail) {
    ImGui::PushFont(FontFor(Font().hudStrong));
    if (icon) {
        ImGui::TextColored(T().textDim, "%s", icon);
        ImGui::SameLine(0, ImGui::GetFontSize() * 0.45f);
    }
    ImGui::TextColored(T().title, "%s", title);
    ImGui::PopFont();
    if (!detail.empty()) {
        ImGui::SameLine(0, ImGui::GetFontSize() * 0.6f);
        ImGui::TextColored(T().textDim, "%s", detail.c_str());
    }
}

// A table's header row: small, muted, sentence case.
void HeadersRow(unsigned right) {
    ImGui::PushFont(FontFor(Font().hudSmall));
    ImGui::PushStyleColor(ImGuiCol_Text, T().textDim);
    ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
    ImGuiTable* table = ImGui::GetCurrentTable();
    for (int i = 0; i < ImGui::TableGetColumnCount(); ++i) {
        if (!ImGui::TableSetColumnIndex(i)) continue;
        const char* name = ImGui::TableGetColumnName(i);
        if (!(right >> i & 1)) {
            ImGui::PushID(i);
            ImGui::TableHeader(name);
            ImGui::PopID();
            continue;
        }
        RightText(T().textDim, name);
        // What TableHeader does, so the column is never narrower than its title.
        ImGuiTableColumn& c = table->Columns[i];
        c.ContentMaxXHeadersIdeal = (std::max)(c.ContentMaxXHeadersIdeal, c.WorkMinX + ImGui::CalcTextSize(name).x);
    }
    ImGui::PopStyleColor();
    ImGui::PopFont();
}

const char* Roman(int n) {
    static const char* const kRoman[] = {"", "I", "II", "III", "IV", "V", "VI", "VII", "VIII", "IX", "X"};
    return n >= 0 && n <= 10 ? kRoman[n] : "?";
}

}  // namespace goose::ui
