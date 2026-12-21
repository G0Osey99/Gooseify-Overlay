// Small pieces every screen uses: colours for stats, Minecraft-formatted text, HUD windows.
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

ImVec4 FkdrColor(double v) {
    const auto& r = T().fkdr;
    return v < 1 ? r[0] : v < 3 ? r[1] : v < 5 ? r[2] : v < 10 ? r[3] : r[4];
}

ImVec4 StarColor(double stars) {
    const auto& r = T().stars;
    return stars < 100 ? r[0] : stars < 300 ? r[1] : stars < 500 ? r[2] : stars < 1000 ? r[3] : r[4];
}

ImVec4 Rgb(unsigned c, float alpha) {
    return {((c >> 16) & 0xFF) / 255.f, ((c >> 8) & 0xFF) / 255.f, (c & 0xFF) / 255.f, alpha};
}

// Coloured badges, e.g. "S BC"; unverified reports are dimmed. Hover (with the menu open) for details.
void DrawTags(const std::vector<stats::Tag>& tags) {
    bool first = true;
    for (const auto& t : tags) {
        if (!first) ImGui::SameLine(0, 4);
        first = false;
        ImGui::TextColored(Rgb(t.color, t.verified ? 1.f : 0.45f), "%s", t.shortText.c_str());
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s: %s%s%s%s", t.source.c_str(), t.label.c_str(), t.verified ? "" : " (unverified)",
                              t.reason.empty() ? "" : "\n", t.reason.c_str());
    }
}

void DrawWinstreak(const stats::BedwarsStats& r) {
    if (r.winstreak < 0) {
        ImGui::TextDisabled("?");  // hidden in the player's API settings
    } else if (r.winstreakFromBordic) {
        ImGui::TextColored(T().textEstimate, r.winstreakApprox ? "~%d" : "%d", r.winstreak);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip(r.winstreakApprox ? "Hidden on Hypixel; Bordic's estimate" : "Hidden on Hypixel; from Bordic");
    } else {
        ImGui::Text("%d", r.winstreak);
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

// One line of text with Minecraft colour codes. Formatting codes (bold etc.) are ignored.
void McText(const std::string& s, unsigned defaultColor) {
    unsigned color = defaultColor;
    std::string run;
    bool first = true;
    auto flush = [&] {
        if (run.empty()) return;
        if (!first) ImGui::SameLine(0, 0);
        first = false;
        ImGui::PushStyleColor(ImGuiCol_Text, Rgb(color));
        ImGui::TextUnformatted(run.c_str());
        ImGui::PopStyleColor();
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

// ---- HUD windows: the tab list's look (its font, dark panel, dim capital headers) ----------------
// Without a title bar; while the menu is open they take input, so they can be dragged anywhere.
bool BeginHud(const char* name, const ImVec2* defaultPos, bool menuOpen, ImGuiWindowFlags extra) {
    const Theme& t = T();
    if (defaultPos) ImGui::SetNextWindowPos(*defaultPos, ImGuiCond_FirstUseEver);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, t.hudPanel);
    ImGui::PushStyleColor(ImGuiCol_Border, t.hudBorder);
    ImGui::PushStyleColor(ImGuiCol_TableHeaderBg, t.none);
    ImGui::PushStyleColor(ImGuiCol_TableRowBgAlt, t.rowStripe);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, t.hudRounding);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, t.hudPadding);
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, t.hudCellPadding);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, menuOpen ? 1.f : 0.f);  // edges show while arranging
    ImGui::PushFont(Font().hud);
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
                             ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoScrollbar |
                             ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | extra;
    if (!menuOpen) flags |= ImGuiWindowFlags_NoInputs;  // click-through while you play
    const bool open = ImGui::Begin(name, nullptr, flags);
    // Until the fonts are rebuilt for a new HUD size, scale the old ones.
    if (open) ImGui::SetWindowFontScale(Cfg().hudScale / Font().hudRaster);
    return open;
}

void EndHud() {
    ImGui::End();
    ImGui::PopFont();
    ImGui::PopStyleVar(4);
    ImGui::PopStyleColor(4);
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
void HeadersRow() {
    ImGui::PushFont(FontFor(Font().hudSmall));
    ImGui::PushStyleColor(ImGuiCol_Text, T().textDim);
    ImGui::TableHeadersRow();
    ImGui::PopStyleColor();
    ImGui::PopFont();
}

const char* Roman(int n) {
    static const char* const kRoman[] = {"", "I", "II", "III", "IV", "V", "VI", "VII", "VIII", "IX", "X"};
    return n >= 0 && n <= 10 ? kRoman[n] : "?";
}

}  // namespace goose::ui
