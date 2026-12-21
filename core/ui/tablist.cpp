// Gooseify's own tab list, with the tag legend under it.
#include "ui/screens.h"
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
            ImGui::TextColored(T().textDim, "%s", e->text.c_str());
        }
    }
}

}  // namespace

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
    std::vector<const char*> headers = {"", "Player", "HP", "Stars", "FKDR"};
    if (showMonthly) headers.push_back("MFKDR");
    for (const char* h : {"WLR", "WS", "Ping"}) headers.push_back(h);
    if (showTags) headers.push_back("Tags");

    // Some clients (Lunar) keep drawing their own list, so ours is opaque and at least as big as theirs.
    const ImGuiIO& io = ImGui::GetIO();
    const bool cover = tab.coverRight > tab.coverLeft && tab.coverBottom > tab.coverTop;
    const float top = cover ? (std::max)(2.f, tab.coverTop - 6) : 8.f;
    ImGui::SetNextWindowPos({io.DisplaySize.x * 0.5f, top}, ImGuiCond_Always, {0.5f, 0});
    if (cover)
        ImGui::SetNextWindowSizeConstraints({tab.coverRight - tab.coverLeft + 16, tab.coverBottom - top + 6},
                                            {FLT_MAX, FLT_MAX});
    ImGui::SetNextWindowBgAlpha(1.0f);
    const Theme& t = T();
    ImGui::PushStyleColor(ImGuiCol_WindowBg, t.tabPanel);
    ImGui::PushStyleColor(ImGuiCol_TableHeaderBg, t.none);
    ImGui::PushStyleColor(ImGuiCol_TableRowBgAlt, t.rowStripe);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, t.hudRounding);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, t.hudPadding);
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, t.tabCellPadding);
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
                                   ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                                   ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoMove;
    ImGui::PushFont(Font().tab);
    UseTabFonts(true);
    if (ImGui::Begin("##gooseify_tab", nullptr, flags)) {
        ImGui::SetWindowFontScale(Cfg().tabScale / Font().tabRaster);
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
                    ImGui::TextColored(p.health >= 15 ? T().good : p.health >= 8 ? T().mild : T().bad, "%d",
                                       p.health);

                const bool ok = s.state == stats::State::Ok;
                ImGui::TableNextColumn();
                if (ok)
                    ImGui::TextColored(StarColor(s.stars), "%d", (int)s.stars);
                else if (s.state == stats::State::Nicked)
                    ImGui::TextColored(T().bad, "Nick");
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
    UseTabFonts(false);
    ImGui::PopFont();
    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor(3);
}

}  // namespace goose::ui
