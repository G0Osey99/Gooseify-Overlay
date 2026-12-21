#include "render/ui.h"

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
std::string Ago(long long unixSeconds) {
    const long long s = (long long)std::time(nullptr) - unixSeconds;
    if (s < 60) return "just now";
    if (s < 3600) return std::to_string(s / 60) + "m ago";
    if (s < 86400) return std::to_string(s / 3600) + "h ago";
    return std::to_string(s / 86400) + "d ago";
}

ImVec4 FkdrColor(double v) {
    if (v < 1) return {0.67f, 0.67f, 0.67f, 1};
    if (v < 3) return {1, 1, 1, 1};
    if (v < 5) return {1, 0.9f, 0.3f, 1};
    if (v < 10) return {1, 0.6f, 0.2f, 1};
    return {1, 0.3f, 0.3f, 1};
}

ImVec4 StarColor(double stars) {
    if (stars < 100) return {0.67f, 0.67f, 0.67f, 1};
    if (stars < 300) return {1, 1, 1, 1};
    if (stars < 500) return {1, 0.85f, 0.2f, 1};
    if (stars < 1000) return {0.3f, 0.9f, 1, 1};
    return {1, 0.4f, 1, 1};
}

ImVec4 Rgb(unsigned c, float alpha = 1) {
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
        ImGui::TextColored({0.75f, 0.75f, 0.9f, 1}, r.winstreakApprox ? "~%d" : "%d", r.winstreak);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip(r.winstreakApprox ? "Hidden on Hypixel; Bordic's estimate" : "Hidden on Hypixel; from Bordic");
    } else {
        ImGui::Text("%d", r.winstreak);
    }
}

// ---- Minecraft-formatted text (section sign + colour code) ----------------------------------
ImFont* g_tabFont = nullptr;
ImFont* g_menuFont = nullptr;  // Segoe UI Semibold at the menu's size (no scaling, so popups match)
float g_tabFontScale = 1.0f;  // the tab font is rasterised larger than needed so scaling stays sharp

constexpr unsigned kMcColors[16] = {0x000000, 0x0000AA, 0x00AA00, 0x00AAAA, 0xAA0000, 0xAA00AA, 0xFFAA00, 0xAAAAAA,
                                    0x555555, 0x5555FF, 0x55FF55, 0x55FFFF, 0xFF5555, 0xFF55FF, 0xFFFF55, 0xFFFFFF};

int McColorIndex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + c - 'a';
    if (c >= 'A' && c <= 'F') return 10 + c - 'A';
    return -1;
}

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
void McText(const std::string& s, unsigned defaultColor = 0xFFFFFF) {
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
            color = idx >= 0 ? kMcColors[idx] : defaultColor;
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
    if (ms <= 0) return {0.5f, 0.5f, 0.5f, 1};
    if (ms < 75) return Rgb(0x55FF55);
    if (ms < 150) return Rgb(0xFFFF55);
    if (ms < 300) return Rgb(0xFFAA00);
    return Rgb(0xFF5555);
}

// ---- HUD windows: the tab list's look (its font, dark panel, dim capital headers) ----------------
// Without a title bar; while the menu is open they take input, so they can be dragged anywhere.
bool BeginHud(const char* name, const ImVec2* defaultPos, bool menuOpen, ImGuiWindowFlags extra = 0) {
    if (defaultPos) ImGui::SetNextWindowPos(*defaultPos, ImGuiCond_FirstUseEver);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, {0.07f, 0.07f, 0.09f, 0.9f});
    ImGui::PushStyleColor(ImGuiCol_Border, {1, 1, 1, 0.12f});
    ImGui::PushStyleColor(ImGuiCol_TableHeaderBg, {0, 0, 0, 0});
    ImGui::PushStyleColor(ImGuiCol_TableRowBgAlt, {1, 1, 1, 0.04f});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 4);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {12, 8});
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, {10, 2});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, menuOpen ? 1.f : 0.f);  // edges show while arranging
    if (g_tabFont) ImGui::PushFont(g_tabFont);
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
                             ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoScrollbar |
                             ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | extra;
    if (!menuOpen) flags |= ImGuiWindowFlags_NoInputs;  // click-through while you play
    const bool open = ImGui::Begin(name, nullptr, flags);
    if (open) ImGui::SetWindowFontScale(g_tabFontScale * Cfg().hudScale);
    return open;
}

void EndHud() {
    ImGui::End();
    if (g_tabFont) ImGui::PopFont();
    ImGui::PopStyleVar(4);
    ImGui::PopStyleColor(4);
}

constexpr ImVec4 kHeaderText{0.6f, 0.6f, 0.65f, 1};

// "BED WARS" in the panel's top line, with an optional dim detail after it.
void HudTitle(const char* title, const std::string& detail = {}) {
    ImGui::TextColored(Rgb(0x55FFFF), "%s", title);
    if (!detail.empty()) {
        ImGui::SameLine(0, 10);
        ImGui::TextColored(kHeaderText, "%s", detail.c_str());
    }
}

void HeadersRow() {
    ImGui::PushStyleColor(ImGuiCol_Text, kHeaderText);
    ImGui::TableHeadersRow();
    ImGui::PopStyleColor();
}

const char* Roman(int n) {
    static const char* const kRoman[] = {"", "I", "II", "III", "IV", "V", "VI", "VII", "VIII", "IX", "X"};
    return n >= 0 && n <= 10 ? kRoman[n] : "?";
}

// Under the tab list: what each tag on screen means, e.g. "BC Watcher: Blatant cheater". One entry
// per kind of tag, wrapped to the table's width, each line centred.
void DrawTagLegend(const std::vector<stats::BedwarsStats>& players, float width) {
    struct Entry {
        std::string badge, text;
        unsigned color;
    };
    std::vector<Entry> entries;
    for (const auto& p : players) {
        for (const auto& t : p.tags) {
            std::string text = t.legendText.empty() ? t.label : t.legendText;
            if (const size_t paren = text.find(" ("); paren != std::string::npos) text.resize(paren);
            text = t.source + ": " + text;
            const std::string badge = t.legendBadge.empty() ? t.shortText : t.legendBadge;
            const bool known = std::any_of(entries.begin(), entries.end(), [&](const Entry& e) {
                return e.badge == badge && e.text == text;
            });
            if (!known) entries.push_back({badge, text, t.color});
        }
    }
    if (entries.empty()) return;
    std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) { return a.text < b.text; });

    const float gap = ImGui::GetStyle().ItemSpacing.x * 3, inner = 5;
    auto entryWidth = [&](const Entry& e) {
        return ImGui::CalcTextSize(e.badge.c_str()).x + inner + ImGui::CalcTextSize(e.text.c_str()).x;
    };
    if (width <= 0) width = ImGui::GetContentRegionAvail().x;
    std::vector<std::vector<const Entry*>> lines(1);
    float used = 0;
    for (const auto& e : entries) {
        const float w = entryWidth(e);
        if (!lines.back().empty() && used + gap + w > width) {
            lines.emplace_back();
            used = 0;
        }
        used += (lines.back().empty() ? 0 : gap) + w;
        lines.back().push_back(&e);
    }
    ImGui::Dummy({0, 2});
    for (const auto& line : lines) {
        float lineW = 0;
        for (const Entry* e : line) lineW += (lineW > 0 ? gap : 0) + entryWidth(*e);
        const float avail = ImGui::GetContentRegionAvail().x;
        if (avail > lineW) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (avail - lineW) * 0.5f);
        bool first = true;
        for (const Entry* e : line) {
            if (!first) ImGui::SameLine(0, gap);
            first = false;
            ImGui::TextColored(Rgb(e->color), "%s", e->badge.c_str());
            ImGui::SameLine(0, inner);
            ImGui::TextColored(kHeaderText, "%s", e->text.c_str());
        }
    }
}

// Gooseify's tab list, drawn while the tab key is held (the game's own is hidden then).
void DrawTabList() {
    const game::TabList& tab = game::CurrentTab();
    if (!tab.visible) return;

    std::vector<std::string> names;
    names.reserve(tab.players.size());
    for (const auto& p : tab.players) names.push_back(p.name);
    const auto stats = stats::Snapshot(names);

    const bool showMonthly = !Cfg().urchinKey.empty() && Cfg().urchinMonthly;
    const bool showTags = !Cfg().urchinKey.empty() || !Cfg().xadiaKey.empty() || !Cfg().watcherKey.empty() ||
                          !Cfg().bordicKey.empty();
    std::vector<const char*> headers = {"", "PLAYER", "HP", "STARS", "FKDR"};
    if (showMonthly) headers.push_back("MFKDR");
    for (const char* h : {"WLR", "WS", "PING"}) headers.push_back(h);
    if (showTags) headers.push_back("TAGS");

    // Some clients (Lunar) keep drawing their own list, so ours is opaque and at least as big as theirs.
    const ImGuiIO& io = ImGui::GetIO();
    const bool cover = tab.coverRight > tab.coverLeft && tab.coverBottom > tab.coverTop;
    const float top = cover ? (std::max)(2.f, tab.coverTop - 6) : 8.f;
    ImGui::SetNextWindowPos({io.DisplaySize.x * 0.5f, top}, ImGuiCond_Always, {0.5f, 0});
    if (cover)
        ImGui::SetNextWindowSizeConstraints({tab.coverRight - tab.coverLeft + 16, tab.coverBottom - top + 6},
                                            {FLT_MAX, FLT_MAX});
    ImGui::SetNextWindowBgAlpha(1.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, {0.07f, 0.07f, 0.09f, 1});
    ImGui::PushStyleColor(ImGuiCol_TableHeaderBg, {0, 0, 0, 0});
    ImGui::PushStyleColor(ImGuiCol_TableRowBgAlt, {1, 1, 1, 0.04f});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 4);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {12, 8});
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, {10, 3});
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
                                   ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                                   ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoMove;
    if (g_tabFont) ImGui::PushFont(g_tabFont);
    if (ImGui::Begin("##gooseify_tab", nullptr, flags)) {
        ImGui::SetWindowFontScale(g_tabFontScale * Cfg().tabScale);
        if (!tab.header.empty()) McCentered(tab.header);

        // Centre the table when the window is wider than it (last frame's width).
        static float tableWidth = 0;
        const float avail = ImGui::GetContentRegionAvail().x;
        if (tableWidth > 0 && avail > tableWidth) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (avail - tableWidth) * 0.5f);
        if (ImGui::BeginTable("tab", (int)headers.size(), ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_RowBg)) {
            for (const char* h : headers) ImGui::TableSetupColumn(h);
            HeadersRow();  // real headers, so their width counts when sizing columns
            const float head = ImGui::GetTextLineHeight();
            for (size_t i = 0; i < tab.players.size(); ++i) {
                const auto& p = tab.players[i];
                const auto& s = stats[i];
                ImGui::TableNextRow();

                ImGui::TableNextColumn();  // face, then the hat layer on top (64x64 skin layout)
                if (p.skin) {
                    const auto tex = (ImTextureID)(uintptr_t)p.skin;
                    ImGui::Image(tex, {head, head}, {8 / 64.f, 8 / 64.f}, {16 / 64.f, 16 / 64.f});
                    ImGui::GetWindowDrawList()->AddImage(tex, ImGui::GetItemRectMin(), ImGui::GetItemRectMax(),
                                                         {40 / 64.f, 8 / 64.f}, {48 / 64.f, 16 / 64.f});
                } else {
                    ImGui::Dummy({head, head});
                }

                ImGui::TableNextColumn();
                McText(p.formatted);

                ImGui::TableNextColumn();
                if (p.health >= 0)
                    ImGui::TextColored(p.health >= 15 ? Rgb(0x55FF55) : p.health >= 8 ? Rgb(0xFFFF55) : Rgb(0xFF5555), "%d",
                                       p.health);

                const bool ok = s.state == stats::State::Ok;
                ImGui::TableNextColumn();
                if (ok)
                    ImGui::TextColored(StarColor(s.stars), "%d", (int)s.stars);
                else if (s.state == stats::State::Nicked)
                    ImGui::TextColored(Rgb(0xFF5555), "NICK");
                ImGui::TableNextColumn();
                if (ok) ImGui::TextColored(FkdrColor(s.Fkdr()), "%.2f", s.Fkdr());
                if (showMonthly) {
                    ImGui::TableNextColumn();
                    if (ok && s.HasMonthly() && (s.monthlyFinals || s.monthlyFinalDeaths))
                        ImGui::TextColored(FkdrColor(s.Mfkdr()), "%.2f", s.Mfkdr());
                }
                ImGui::TableNextColumn();
                if (ok) ImGui::Text("%.2f", s.Wlr());
                ImGui::TableNextColumn();
                if (ok) DrawWinstreak(s);
                // Hypixel sends every player's ping as 1 or 0, so prefer Bordic's recorded average.
                ImGui::TableNextColumn();
                if (s.pingAvg > 0) {
                    ImGui::TextColored(PingColor(s.pingAvg), "%d", s.pingAvg);
                    if (const std::string age = PingAge(s.pingDay); !age.empty()) {  // how old Bordic's figure is
                        ImGui::SameLine(0, 5);
                        ImGui::TextDisabled("%s", age.c_str());
                    }
                } else if (p.ping > 1)
                    ImGui::TextColored(PingColor(p.ping), "%d", p.ping);
                else
                    ImGui::TextDisabled("-");
                if (showTags) {
                    ImGui::TableNextColumn();
                    DrawTags(s.tags);
                }
            }
            ImGui::EndTable();
            tableWidth = ImGui::GetItemRectSize().x;
        }
        if (showTags) DrawTagLegend(stats, tableWidth);
        if (!tab.footer.empty()) McCentered(tab.footer);
    }
    ImGui::End();
    if (g_tabFont) ImGui::PopFont();
    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor(3);
}

void DrawOverlay(bool menuOpen) {
    std::vector<std::string> players = chat::Players();
    if (players.empty() && chat::Parties().empty() && !menuOpen) return;

    auto rows = stats::Snapshot(players);
    std::stable_sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) {
        if ((a.state == stats::State::Ok) != (b.state == stats::State::Ok)) return a.state == stats::State::Ok;
        return a.Fkdr() > b.Fkdr();
    });

    const ImVec2 pos{10, 10};
    if (!BeginHud("Bed Wars", &pos, menuOpen)) {
        EndHud();
        return;
    }
    HudTitle("BED WARS", players.empty() ? std::string() : std::to_string(players.size()) + " players");
    if (rows.empty())
        ImGui::TextDisabled(chat::CurrentPlace() == chat::Place::Pregame
                                ? "Players fill in when the game starts (or /who now)."
                                : "No players yet. They fill in when a Bed Wars game starts.");

    const auto parties = chat::Parties();
    if (!parties.empty()) {
        std::string line = "Parties:";
        for (const auto& p : parties) line += " " + std::to_string(p.size) + (p.includesYou ? " (you)" : "");
        ImGui::TextColored({1, 0.85f, 0.3f, 1}, "%s", line.c_str());
    }

    const std::string server = chat::CurrentGameKey();
    const bool showMonthly = !Cfg().urchinKey.empty() && Cfg().urchinMonthly;
    const bool showTags = !Cfg().urchinKey.empty() || !Cfg().xadiaKey.empty() || !Cfg().watcherKey.empty() ||
                          !Cfg().bordicKey.empty();
    std::vector<const char*> headers = {"PLAYER", "SEEN", "STARS", "FKDR"};
    if (showMonthly) headers.push_back("MFKDR");
    for (const char* h : {"WLR", "FINALS", "WINS", "WS"}) headers.push_back(h);
    if (showTags) headers.push_back("TAGS");
    if (!rows.empty() &&
        ImGui::BeginTable("bw", (int)headers.size(), ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) {
        for (const char* h : headers) ImGui::TableSetupColumn(h);
        HeadersRow();
        for (const auto& r : rows) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(r.name.c_str());
            ImGui::TableNextColumn();
            // Earlier games together; blank for someone new.
            if (const int seen = encounters::TimesBefore(r.name, server); seen > 0)
                ImGui::TextColored(seen >= 3 ? ImVec4(1, 0.6f, 0.2f, 1) : ImVec4(0.8f, 0.8f, 0.8f, 1), "%dx", seen);
            ImGui::TableNextColumn();
            switch (r.state) {
                case stats::State::Pending: ImGui::TextDisabled("..."); continue;
                case stats::State::Nicked: ImGui::TextColored({1, 0.3f, 0.3f, 1}, "NICK"); continue;
                case stats::State::NoKey: ImGui::TextDisabled("no API key"); continue;
                case stats::State::Error: ImGui::TextDisabled("%s", r.error.c_str()); continue;
                case stats::State::Ok: break;
            }
            ImGui::TextColored(StarColor(r.stars), "%d", (int)r.stars);
            ImGui::TableNextColumn();
            ImGui::TextColored(FkdrColor(r.Fkdr()), "%.2f", r.Fkdr());
            if (showMonthly) {
                ImGui::TableNextColumn();
                if (!r.HasMonthly() || (r.monthlyFinals == 0 && r.monthlyFinalDeaths == 0))
                    ImGui::TextDisabled("-");
                else
                    ImGui::TextColored(FkdrColor(r.Mfkdr()), "%.2f", r.Mfkdr());
            }
            ImGui::TableNextColumn();
            ImGui::Text("%.2f", r.Wlr());
            ImGui::TableNextColumn();
            ImGui::Text("%d", r.finals);
            ImGui::TableNextColumn();
            ImGui::Text("%d", r.wins);
            ImGui::TableNextColumn();
            DrawWinstreak(r);
            if (showTags) {
                ImGui::TableNextColumn();
                DrawTags(r.tags);
            }
        }
        ImGui::EndTable();
    }
    EndHud();
}

double Ratio(int a, int b) { return b ? (double)a / b : a; }

// One "label  session (overall)" row; the session value is green when it beats your overall ratio.
void RatioRow(const char* label, double session, double overall) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(label);
    ImGui::TableNextColumn();
    ImVec4 col = session >= overall ? ImVec4(0.4f, 1, 0.4f, 1) : ImVec4(1, 0.5f, 0.4f, 1);
    ImGui::TextColored(col, "%.2f", session);
    ImGui::TableNextColumn();
    ImGui::TextDisabled("%.2f", overall);
}

void CountRow(const char* label, int a, int b) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(label);
    ImGui::TableNextColumn();
    ImGui::Text("%d / %d", a, b);
    ImGui::TableNextColumn();
}

void DrawSession(bool menuOpen) {
    const session::View v = session::Get();
    const ImVec2 pos{10, 260};
    if (!BeginHud("Session Stats", &pos, menuOpen)) {
        EndHud();
        return;
    }
    if (!v.ready) {
        HudTitle("SESSION");
        ImGui::TextDisabled("%s", v.status.c_str());
        EndHud();
        return;
    }
    const auto& d = v.delta;
    const auto& o = v.overall;
    char detail[96];
    snprintf(detail, sizeof detail, "%lld:%02lld:%02lld  \xC2\xB7  %d games  \xC2\xB7  WS %s", v.seconds / 3600,
             v.seconds / 60 % 60, v.seconds % 60, d.wins + d.losses,
             o.winstreak < 0 ? "?" : std::to_string(o.winstreak).c_str());
    HudTitle("SESSION", detail);
    if (ImGui::BeginTable("session", 3, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_RowBg)) {
        ImGui::TableSetupColumn("");
        ImGui::TableSetupColumn("SESSION");
        ImGui::TableSetupColumn("OVERALL");
        HeadersRow();
        RatioRow("FKDR", Ratio(d.finals, d.finalDeaths), o.Fkdr());
        RatioRow("WLR", Ratio(d.wins, d.losses), o.Wlr());
        RatioRow("BBLR", Ratio(d.beds, d.bedsLost), o.Bblr());
        CountRow("Finals", d.finals, d.finalDeaths);
        CountRow("Wins", d.wins, d.losses);
        CountRow("Beds", d.beds, d.bedsLost);
        ImGui::EndTable();
    }
    if (!v.status.empty()) ImGui::TextDisabled("%s", v.status.c_str());
    else if (v.updatedAgo >= 0) ImGui::TextDisabled("%supdated %llds ago", v.live ? "live from chat, API " : "", v.updatedAgo);
    if (menuOpen && ImGui::SmallButton("Reset session")) session::Reset();
    EndHud();
}

// Generator timers and your potion effects, in games.
void DrawGameHud(bool menuOpen) {
    const game::GameHud& h = game::CurrentHud();
    const bool any = h.inGame && (h.diamond.count || h.diamond.estimated || h.emerald.count || h.emerald.estimated ||
                                  !h.effects.empty());
    if (!any && !menuOpen) return;
    const ImVec2 pos{10, 440};
    if (!BeginHud("Game", &pos, menuOpen)) {
        EndHud();
        return;
    }
    HudTitle("GAME");
    if (!any) ImGui::TextDisabled("Generator timers and your potions show here in games.");
    if (any && ImGui::BeginTable("game", 3, ImGuiTableFlags_SizingFixedFit)) {
        auto gen = [](const char* name, unsigned color, const game::Generator& g) {
            if (!g.count && !g.estimated) return;
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextColored(Rgb(color), "%s", name);
            ImGui::TableNextColumn();
            ImGui::TextColored(kHeaderText, "%s", g.tier.c_str());
            ImGui::TableNextColumn();
            if (g.seconds >= 0 && g.estimated)
                ImGui::TextColored(kHeaderText, "~%ds", g.seconds);  // out of range: counted on
            else if (g.seconds >= 0)
                ImGui::Text("%ds", g.seconds);
        };
        gen("Diamond", 0x55FFFF, h.diamond);
        gen("Emerald", 0x55FF55, h.emerald);
        const unsigned long long now = GetTickCount64();
        for (const auto& e : h.effects) {
            const long long left = e.endsAt > now ? (long long)(e.endsAt - now) / 1000 : 0;
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(e.name.c_str());
            ImGui::TableNextColumn();
            ImGui::TextColored(kHeaderText, "%s", Roman(e.level));
            ImGui::TableNextColumn();
            ImGui::TextColored(left <= 5 ? Rgb(0xFF5555) : ImVec4(1, 1, 1, 1), "%lld:%02lld", left / 60, left % 60);
        }
        ImGui::EndTable();
    }
    EndHud();
}

// Your Bed Wars quests, in lobbies (a game is no time to read a checklist).
void DrawQuests(bool menuOpen) {
    const auto place = chat::CurrentPlace();
    if (place == chat::Place::Game && !menuOpen) return;
    const quests::View v = quests::Get();
    const ImVec2 pos{10, 560};
    if (!BeginHud("Quests", &pos, menuOpen)) {
        EndHud();
        return;
    }
    int done = 0;
    for (const auto& q : v.quests) done += q.status == quests::Quest::Status::Done;
    HudTitle("QUESTS", v.ready ? std::to_string(done) + " / " + std::to_string(v.quests.size()) + " done" : std::string());
    if (!v.ready) {
        ImGui::TextDisabled("%s", v.status.empty() ? "Loads with Session Stats." : v.status.c_str());
        EndHud();
        return;
    }
    if (ImGui::BeginTable("quests", 2, ImGuiTableFlags_SizingFixedFit)) {
        bool weeklyHeader = false;
        for (const auto& q : v.quests) {
            if (q.weekly && !weeklyHeader) {
                weeklyHeader = true;
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::TextColored(kHeaderText, "WEEKLY");
            }
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            using S = quests::Quest::Status;
            const ImVec4 color = q.status == S::Done ? Rgb(0x55FF55) : q.status == S::Active ? ImVec4(1, 1, 1, 1) : kHeaderText;
            ImGui::TextColored(color, "%s", q.name.c_str());
            if (ImGui::IsItemHovered() && !q.description.empty()) ImGui::SetTooltip("%s", q.description.c_str());
            ImGui::TableNextColumn();
            if (q.status == S::Done)
                ImGui::TextColored(Rgb(0x55FF55), "done");
            else if (q.status == S::Active)
                ImGui::Text("%d/%d", q.progress, q.target);
            else
                ImGui::TextColored(kHeaderText, "not started");
        }
        ImGui::EndTable();
    }
    EndHud();
}

// Notifications stack out from a box you can drag while the menu is open: down from it in the top
// half of the screen, up from it in the bottom half, right-aligned on the right half. Each fades
// out over its last 0.4 s.
ImVec2 g_notifyBox{280, 56};  // the drag box's size, which is also where the stack starts

void DrawNotifications(bool menuOpen) {
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    if (!Cfg().notifications) return;
    ImVec2 pos;
    if (Cfg().notifyX >= 0) {
        // Whole pixels: ImGui truncates window positions, and a fraction would read as a drag.
        pos = {std::floor(Cfg().notifyX * display.x + 0.5f), std::floor(Cfg().notifyY * display.y + 0.5f)};
    } else {  // not moved yet: the chosen corner
        const bool r = Cfg().notifyCorner & 1, b = Cfg().notifyCorner >= 2;
        pos = {r ? display.x - 12 - g_notifyBox.x : 12, b ? display.y - 12 - g_notifyBox.y : 12};
    }

    // The box is put where the config says whenever that changes (menu opened, reset, corner moved
    // because the box resized); any other difference from that spot is the user dragging it.
    static bool wasOpen = false, dirty = false;
    static ImVec2 placed{-1e9f, -1e9f};
    if (menuOpen) {
        if (!wasOpen || std::abs(pos.x - placed.x) > 0.5f || std::abs(pos.y - placed.y) > 0.5f)
            ImGui::SetNextWindowPos(pos, ImGuiCond_Always);
        if (BeginHud("Notifications", nullptr, true, ImGuiWindowFlags_NoSavedSettings)) {
            HudTitle("NOTIFICATIONS");
            ImGui::TextDisabled("Drag this box. They pop up here.");
            const ImVec2 p = ImGui::GetWindowPos();
            g_notifyBox = ImGui::GetWindowSize();
            const bool dragged = wasOpen && std::abs(pos.x - placed.x) <= 0.5f && std::abs(pos.y - placed.y) <= 0.5f &&
                                 (std::abs(p.x - pos.x) > 1.f || std::abs(p.y - pos.y) > 1.f);
            if (dragged && display.x > 0 && display.y > 0) {
                Cfg().notifyX = std::clamp(p.x / display.x, 0.f, 1.f);
                Cfg().notifyY = std::clamp(p.y / display.y, 0.f, 1.f);
                // What the config gives back next frame, so a box dragged past an edge isn't snapped back mid-drag.
                pos = {std::floor(Cfg().notifyX * display.x + 0.5f), std::floor(Cfg().notifyY * display.y + 0.5f)};
                dirty = true;
            }
        }
        EndHud();
        placed = pos;
        if (dirty && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {  // drag finished: keep it
            SaveConfig();
            dirty = false;
        }
    } else if (dirty) {
        SaveConfig();
        dirty = false;
    }
    wasOpen = menuOpen;

    // Keep the stack on screen even if the box was dragged mostly past an edge.
    pos.x = std::clamp(pos.x, 0.f, (std::max)(0.f, display.x - g_notifyBox.x));
    pos.y = std::clamp(pos.y, 0.f, (std::max)(0.f, display.y - g_notifyBox.y));

    const unsigned long long now = GetTickCount64();
    const unsigned long long life = (unsigned long long)(Cfg().notifySeconds * 1000);
    const auto items = notify::Active(now, life);
    if (items.empty()) return;
    const bool right = pos.x + g_notifyBox.x * 0.5f > display.x * 0.5f;
    const bool bottom = pos.y + g_notifyBox.y * 0.5f > display.y * 0.5f;
    const float x = right ? pos.x + g_notifyBox.x : pos.x;
    float y = bottom ? pos.y + g_notifyBox.y : pos.y;
    if (menuOpen) y += bottom ? -(g_notifyBox.y + 6) : g_notifyBox.y + 6;  // past the drag box
    for (auto it = items.rbegin(); it != items.rend(); ++it) {
        const unsigned long long age = it->at > now ? 0 : now - it->at;
        const float alpha = (std::min)(1.f, (std::min)(age / 150.f, (life - (std::min)(age, life)) / 400.f));
        ImGui::SetNextWindowPos({x, y}, ImGuiCond_Always, {right ? 1.f : 0.f, bottom ? 1.f : 0.f});
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, (std::max)(0.f, alpha));
        char id[48];
        snprintf(id, sizeof id, "##notify%d", (int)(it->seq % 8));  // at most 6 on screen: slots never clash
        if (BeginHud(id, nullptr, false, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove)) {
            const float wrap = 300 * g_tabFontScale * Cfg().hudScale * 1.5f;
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + wrap);
            ImGui::TextColored(Rgb(it->color), "%s", it->title.c_str());
            if (!it->body.empty()) ImGui::TextColored({0.8f, 0.8f, 0.85f, 1}, "%s", it->body.c_str());
            ImGui::PopTextWrapPos();
            const ImVec2 p = ImGui::GetWindowPos(), s = ImGui::GetWindowSize();
            ImGui::GetWindowDrawList()->AddRectFilled(p, {p.x + 3, p.y + s.y}, ImGui::GetColorU32(Rgb(it->color)), 4,
                                                      ImDrawFlags_RoundCornersLeft);
            y += (bottom ? -1 : 1) * (s.y + 6);
        }
        EndHud();
        ImGui::PopStyleVar();
    }
}

// A corner notification for each player in your lobby who carries a warning tag (once per server).
void CheckTaggedPlayers() {
    static unsigned long long last = 0;
    static std::string server;
    static std::unordered_set<std::string> told;
    const unsigned long long now = GetTickCount64();
    if (now - last < 1000) return;
    last = now;
    if (const std::string s = chat::Server(); s != server) {
        server = s;
        told.clear();
    }
    const auto players = chat::Players();
    if (players.empty()) return;
    const std::string self = session::Self();
    for (const auto& s : stats::Snapshot(players)) {
        if (s.name == self || told.count(s.name)) continue;
        std::string body;
        unsigned color = 0;
        for (const auto& t : s.tags) {
            if (t.info || !t.verified) continue;
            if (!color) color = t.color;
            body += (body.empty() ? "" : "\n") + t.source + ": " + t.label;
        }
        if (body.empty()) continue;
        told.insert(s.name);
        notify::Push(notify::Kind::Tagged, s.name + " is tagged", body, color);
    }
}

// One key field per service. Keys are only applied on Save, so a half-typed key isn't sent anywhere.
void DrawServices() {
    struct KeyField {
        const char* label;
        std::string* value;
        const char* where;
        char buf[128];
        bool loaded;
    };
    static KeyField fields[] = {
        {"Urchin", &Cfg().urchinKey, "Urchin's Discord bot", {}, false},
        {"Xadia", &Cfg().xadiaKey, "Xadia's Discord bot: /key generate", {}, false},
        {"Watcher", &Cfg().watcherKey, "Watcher's Discord bot: /apikey", {}, false},
        {"Bordic", &Cfg().bordicKey, "Vega's Discord bot (optional)", {}, false},
    };
    const auto statuses = stats::providers::Statuses();
    auto statusLine = [&](const char* name) {
        for (const auto& s : statuses) {
            if (strcmp(s.name, name) != 0) continue;
            if (!s.active && !s.lastError.empty())
                ImGui::TextColored({1, 0.4f, 0.4f, 1}, "%s", s.lastError.c_str());
            else if (s.active)
                ImGui::TextDisabled("%d looked up, %d failed%s%s", s.ok, s.failed, s.lastError.empty() ? "" : "; last: ",
                                    s.lastError.c_str());
        }
    };

    bool changed = false;
    for (auto& f : fields) {
        if (!f.loaded) {
            strncpy_s(f.buf, f.value->c_str(), _TRUNCATE);
            f.loaded = true;
        }
        ImGui::PushID(f.label);
        ImGui::SeparatorText(f.label);
        ImGui::SetNextItemWidth(260);
        ImGui::InputTextWithHint("##key", "API key", f.buf, sizeof f.buf, ImGuiInputTextFlags_Password);
        ImGui::SameLine();
        if (ImGui::Button("Save")) {
            *f.value = f.buf;
            changed = true;
        }
        ImGui::SameLine();
        ImGui::TextDisabled("from %s", f.where);
        if (f.value == &Cfg().urchinKey) changed |= ImGui::Checkbox("Monthly FKDR (MFKDR)", &Cfg().urchinMonthly);
        if (f.value == &Cfg().xadiaKey) changed |= ImGui::Checkbox("Verified reports only", &Cfg().xadiaVerifiedOnly);
        if (f.value == &Cfg().bordicKey)
            changed |= ImGui::Checkbox("Ping, and winstreak when a player hides it (no key needed)", &Cfg().bordicWinstreak);
        statusLine(f.label);
        ImGui::PopID();
    }

    if (changed) {
        SaveConfig();
        stats::providers::ApplyConfig();
    }
}

// AutoGG / AutoGL and auto requeue. Every option is off until you turn it on.
void DrawAutomation() {
    static char gg[101] = {}, gl[101] = {};
    static bool loaded = false;
    if (!loaded) {
        strncpy_s(gg, Cfg().ggText.c_str(), _TRUNCATE);
        strncpy_s(gl, Cfg().glText.c_str(), _TRUNCATE);
        loaded = true;
    }
    bool changed = false;
    ImGui::SeparatorText("Chat");
    changed |= ImGui::Checkbox("AutoGG at the end of each game", &Cfg().autoGG);
    ImGui::SetNextItemWidth(220);
    if (ImGui::InputText("##gg", gg, sizeof gg)) {
        Cfg().ggText = gg;
        changed = true;
    }
    changed |= ImGui::Checkbox("AutoGL when a game starts", &Cfg().autoGL);
    ImGui::SetNextItemWidth(220);
    if (ImGui::InputText("##gl", gl, sizeof gl)) {
        Cfg().glText = gl;
        changed = true;
    }
    ImGui::TextDisabled("Sent once per game, to all chat. Start with / to send a command instead.");

    ImGui::SeparatorText("Requeue");
    changed |= ImGui::Checkbox("Requeue into the same mode", &Cfg().autoRequeue);
    ImGui::BeginDisabled(!Cfg().autoRequeue);
    changed |= ImGui::Checkbox("As soon as I'm eliminated (otherwise when the game ends)", &Cfg().requeueOnElimination);
    ImGui::SetNextItemWidth(160);
    changed |= ImGui::SliderFloat("Delay", &Cfg().requeueDelay, 1.f, 15.f, "%.0f s", ImGuiSliderFlags_AlwaysClamp);
    ImGui::EndDisabled();
    ImGui::TextDisabled("Opening this menu cancels a pending requeue.");
    const std::string mode = autoplay::Mode();
    if (!game::ChatReadable())
        ImGui::TextDisabled("Needs game chat (see Debug): the mode comes from a hidden /locraw.");
    else
        ImGui::TextDisabled("Mode: %s", mode.empty() ? "not known yet (read when you join a game)" : autoplay::ModeName(mode).c_str());
    if (changed) SaveConfig();
}

void DrawMenu() {
    static char key[128] = {};
    static char logPath[512] = {};
    static bool loaded = false;
    if (!loaded) {
        strncpy_s(key, Cfg().hypixelApiKey.c_str(), _TRUNCATE);
        strncpy_s(logPath, Cfg().logPathOverride.c_str(), _TRUNCATE);
        loaded = true;
    }

    ImGui::SetNextWindowSize({620, 460}, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSizeConstraints({520, 360}, {FLT_MAX, FLT_MAX});
    if (g_menuFont) ImGui::PushFont(g_menuFont);
    struct PopMenuFont {
        ~PopMenuFont() {
            if (g_menuFont) ImGui::PopFont();
        }
    } popFont;  // after End on every return path
    if (!ImGui::Begin("Gooseify")) {
        ImGui::End();
        return;
    }
    if (ImGui::BeginTabBar("tabs")) {
        if (ImGui::BeginTabItem("Overlay")) {
            if (ImGui::Checkbox("Show Bed Wars overlay", &Cfg().overlayVisible)) SaveConfig();
            ImGui::SetNextItemWidth(220);
            if (ImGui::Combo("Tab list", &Cfg().tabMode, "Game's own\0Game's own + stars and FKDR\0Gooseify\0")) SaveConfig();
            if (Cfg().tabMode == 2) {
                ImGui::SetNextItemWidth(220);
                if (ImGui::SliderFloat("Tab list size", &Cfg().tabScale, 0.6f, 2.0f, "%.1fx")) SaveConfig();
            }
            if (ImGui::Checkbox("FKDR tags in chat", &Cfg().chatTags)) SaveConfig();
            if (ImGui::Checkbox("Session Stats", &Cfg().sessionHud)) SaveConfig();
            if (ImGui::Checkbox("Game HUD (generator timers, your potions)", &Cfg().gameHud)) SaveConfig();
            if (ImGui::Checkbox("Quests (in lobbies)", &Cfg().questsHud)) SaveConfig();
            ImGui::SetNextItemWidth(220);
            if (ImGui::SliderFloat("HUD size", &Cfg().hudScale, 0.5f, 1.6f, "%.2fx", ImGuiSliderFlags_AlwaysClamp)) SaveConfig();
            ImGui::TextDisabled("While this menu is open, drag the HUDs to move them.");

            ImGui::SeparatorText("Hypixel API key");
            ImGui::InputText("##key", key, sizeof key, ImGuiInputTextFlags_Password);
            ImGui::SameLine();
            if (ImGui::Button("Save key")) {
                Cfg().hypixelApiKey = key;
                SaveConfig();
                stats::SetApiKey(key);
            }
            ImGui::TextDisabled("Get one at developer.hypixel.net");

            ImGui::SeparatorText("latest.log");
            ImGui::InputText("##log", logPath, sizeof logPath);
            ImGui::SameLine();
            if (ImGui::Button("Use path")) {
                Cfg().logPathOverride = logPath;
                SaveConfig();
                logwatch::SetPathOverride(logPath);
            }
            ImGui::TextDisabled("Leave empty to find it automatically.");

            ImGui::Separator();
            if (ImGui::Button("Clear stats cache")) stats::ClearCache();
            ImGui::SameLine();
            if (ImGui::Button("Unload Gooseify")) RequestUnload();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Notifications")) {
            bool changed = ImGui::Checkbox("Show notifications", &Cfg().notifications);
            ImGui::TextDisabled("While this menu is open, drag the Notifications box to move them.");
            if (ImGui::SmallButton("Back to the top-right corner")) {
                Cfg().notifyX = Cfg().notifyY = -1;
                Cfg().notifyCorner = 1;
                changed = true;
            }
            ImGui::SetNextItemWidth(160);
            changed |= ImGui::SliderFloat("Seconds on screen", &Cfg().notifySeconds, 2.f, 15.f, "%.0f", ImGuiSliderFlags_AlwaysClamp);
            ImGui::SeparatorText("Notify me about");
            for (int i = 0; i < (int)notify::Kind::Count; ++i)
                changed |= ImGui::Checkbox(notify::Name((notify::Kind)i), &Cfg().notifyKinds[i]);
            if (changed) SaveConfig();
            if (ImGui::Button("Show a test notification"))
                notify::Push(notify::Kind::Party, "Test notification", "This is where they show up.", 0x55FFFF);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Automation")) {
            DrawAutomation();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Services")) {
            DrawServices();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Encounters")) {
            static char filter[32] = "";
            ImGui::SetNextItemWidth(180);
            ImGui::InputTextWithHint("##filter", "search names", filter, sizeof filter);
            ImGui::SameLine();
            ImGui::TextDisabled("%zu players", encounters::Count());
            const auto list = encounters::Recent(filter, 300);
            if (list.empty()) ImGui::TextDisabled("Nobody yet. Players are added when you /who in a game.");
            if (!list.empty() && ImGui::BeginTable("enc", 4,
                                                   ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY |
                                                       ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_PadOuterX,
                                                   {0, 220})) {
                ImGui::TableSetupScrollFreeze(0, 1);
                for (const char* h : {"Player", "Games", "Last seen", "First seen"}) ImGui::TableSetupColumn(h);
                ImGui::TableHeadersRow();
                for (const auto& e : list) {
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(e.name.c_str());
                    ImGui::TableNextColumn();
                    ImGui::Text("%d", e.games);
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(Ago(e.last).c_str());
                    ImGui::TableNextColumn();
                    ImGui::TextDisabled("%s", Ago(e.first).c_str());
                }
                ImGui::EndTable();
            }
            static bool confirm = false;
            if (!confirm && ImGui::SmallButton("Clear history")) confirm = true;
            if (confirm) {
                ImGui::TextColored({1, 0.5f, 0.4f, 1}, "Delete all %zu encounters?", encounters::Count());
                ImGui::SameLine();
                if (ImGui::SmallButton("Delete")) {
                    encounters::Clear();
                    confirm = false;
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("Keep")) confirm = false;
            }
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Debug")) {
            const auto& p = jvm::Probe();
            ImGui::Text("JavaVM:    %s", p.vmFound ? "found" : "not found");
            ImGui::Text("Launcher:  %s", jvm::Name(p.launcher));
            ImGui::Text("Naming:    %s", jvm::Name(p.naming));
            ImGui::Text("Probe:     %s", p.detail.c_str());
            std::string log = logwatch::ActivePath();
            ImGui::TextWrapped("Log:       %s", log.empty() ? "(none found)" : log.c_str());
            const std::string srv = chat::Server();
            ImGui::Text("Server:    %s", srv.empty() ? "(unknown)" : srv.c_str());
            ImGui::Text("Place:     %s (game key %s)", chat::Name(chat::CurrentPlace()), chat::CurrentGameKey().c_str());
            ImGui::Text("Lobby:     %d players, %d parties", (int)chat::Players().size(), (int)chat::Parties().size());
            ImGui::Text("Chat from: %s", chat::Name(chat::CurrentSource()));
            ImGui::Text("Game FBO:  %d", game::GameFramebuffer());
            {
                const auto& h = game::CurrentHud();
                ImGui::Text("Game HUD:  %s, %d entities, %d armor stands (%d named), gens %d diamond / %d emerald",
                            h.inGame ? "in game" : "not in game", h.entities, h.stands, h.named, h.diamond.count,
                            h.emerald.count);
            }
            ImGui::Text("FPS:       %.0f", ImGui::GetIO().Framerate);

            auto maps = game::Mappings();
            int ok = 0;
            for (const auto& m : maps) ok += m.ok;
            if (ImGui::CollapsingHeader(("Mappings " + std::to_string(ok) + "/" + std::to_string(maps.size())).c_str())) {
                for (const auto& m : maps)
                    ImGui::TextColored(m.ok ? ImVec4(0.4f, 1, 0.4f, 1) : ImVec4(1, 0.4f, 0.4f, 1), "%s %s",
                                       m.ok ? "ok  " : "MISS", m.label);
            }
            if (ImGui::Button("Test chat message")) game::PrintChat("Chat output works.");
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::End();
}
}  // namespace

// The menu's look, matching the HUDs: near-black panels, soft white frames, Hypixel aqua for what's active.
// HUD windows push their own panel colours on top of this.
void ApplyTheme() {
    ImGuiStyle& s = ImGui::GetStyle();
    s.WindowRounding = 6;
    s.ChildRounding = s.PopupRounding = s.FrameRounding = s.GrabRounding = s.TabRounding = 4;
    s.ScrollbarRounding = 6;
    s.WindowPadding = {14, 10};
    s.FramePadding = {8, 4};
    s.ItemSpacing = {8, 6};
    s.WindowBorderSize = 1;
    s.FrameBorderSize = 0;
    s.WindowTitleAlign = {0.5f, 0.5f};
    s.SeparatorTextBorderSize = 1;
    const ImVec4 accent{0.33f, 1.f, 1.f, 1.f};
    auto a = [&](float alpha) { return ImVec4{accent.x, accent.y, accent.z, alpha}; };
    auto w = [](float alpha) { return ImVec4{1, 1, 1, alpha}; };
    ImVec4* c = s.Colors;
    c[ImGuiCol_Text] = {0.92f, 0.92f, 0.95f, 1};
    c[ImGuiCol_TextDisabled] = {0.55f, 0.55f, 0.6f, 1};
    c[ImGuiCol_WindowBg] = {0.07f, 0.07f, 0.09f, 0.96f};
    c[ImGuiCol_ChildBg] = {0, 0, 0, 0};
    c[ImGuiCol_PopupBg] = {0.09f, 0.09f, 0.11f, 0.98f};
    c[ImGuiCol_Border] = w(0.08f);
    c[ImGuiCol_FrameBg] = w(0.06f);
    c[ImGuiCol_FrameBgHovered] = w(0.10f);
    c[ImGuiCol_FrameBgActive] = w(0.14f);
    c[ImGuiCol_TitleBg] = c[ImGuiCol_TitleBgActive] = c[ImGuiCol_TitleBgCollapsed] = {0.05f, 0.05f, 0.07f, 1};
    c[ImGuiCol_MenuBarBg] = {0.05f, 0.05f, 0.07f, 1};
    c[ImGuiCol_ScrollbarBg] = {0, 0, 0, 0};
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
    c[ImGuiCol_TableHeaderBg] = {0, 0, 0, 0};
    c[ImGuiCol_TableBorderStrong] = c[ImGuiCol_TableBorderLight] = w(0.06f);
    c[ImGuiCol_TableRowBgAlt] = w(0.04f);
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
        g_tabFont = io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\segoeuib.ttf", raster);
        if (g_tabFont) {
            g_tabFontScale = base / raster;
            addSymbols(raster);
        }
    }
    const char* menuFile = GetFileAttributesW(L"C:\\Windows\\Fonts\\seguisb.ttf") != INVALID_FILE_ATTRIBUTES
                               ? "C:\\Windows\\Fonts\\seguisb.ttf"
                               : "C:\\Windows\\Fonts\\segoeuib.ttf";
    if (GetFileAttributesA(menuFile) != INVALID_FILE_ATTRIBUTES) {
        const float menuSize = std::round(base * 0.85f);
        g_menuFont = io.Fonts->AddFontFromFileTTF(menuFile, menuSize);
        if (g_menuFont) addSymbols(menuSize);
    }
}

void Draw(bool menuOpen) {
    if (Cfg().tabMode == 2) DrawTabList();
    if (Cfg().overlayVisible) DrawOverlay(menuOpen);
    if (Cfg().sessionHud) DrawSession(menuOpen);
    if (Cfg().gameHud) DrawGameHud(menuOpen);
    if (Cfg().questsHud) DrawQuests(menuOpen);
    CheckTaggedPlayers();
    DrawNotifications(menuOpen);
    if (menuOpen) DrawMenu();
}

}  // namespace goose::ui
