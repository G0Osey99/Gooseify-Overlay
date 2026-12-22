// Gooseify's own tab list, with the tag legend under it.
#include "ui/screens.h"
#include "game/parse.h"
#include "ui/columns.h"
#include "ui/theme.h"
#include "ui/widgets.h"

#include <algorithm>
#include <cstdint>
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
#include "stats/notes.h"
#include "stats/providers.h"
#include "stats/quests.h"
#include "stats/session.h"

namespace goose::ui {

namespace {
// Under the tab list: what each tag on screen means, e.g. "BC Watcher: Blatant cheater". One entry
// per kind of tag, wrapped to the table's width, each line centred.
void DrawTagLegend(const std::vector<stats::PlayerStats>& players, float width) {
    struct Entry {
        std::string badge, text;
        unsigned color;
    };
    std::vector<Entry> entries;
    bool unverified = false;
    for (const auto& p : players) {
        for (const auto& t : p.tags) {
            if (t.source == notes::kSource) continue;  // your own say what they mean
            unverified |= !t.verified;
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

    if (unverified) entries.push_back({"BC?", "not verified", 0x909096});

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
            ImGui::TextColored(Rgb(OnPanel(e->color)), "%s", e->badge.c_str());
            ImGui::SameLine(0, inner);
            ImGui::TextColored(T().textDim, "%s", e->text.c_str());
        }
    }
}

// Leaves out columns from the end until a table fits in this width; tags stay to the last. In a hub nobody
// is looked up, so there every column that would only say "-" goes.
void FitColumns(std::vector<const columns::Column*>& cols, const std::vector<stats::PlayerStats>& stats, float width, bool several) {
    auto isTags = [](const columns::Column* c) { return std::string(c->id) == "tags"; };
    if (several && std::none_of(stats.begin(), stats.end(), [](const stats::PlayerStats& s) { return s.requested || s.state != stats::State::Pending; }))
        std::erase_if(cols, [&](const columns::Column* c) { return !isTags(c); });
    const float digit = ImGui::CalcTextSize("0").x, pad = ImGui::GetStyle().CellPadding.x * 2;
    auto small = [](const columns::Column* c) {
        const std::string id = c->id;
        return id == "ping" || id == "ws" || id == "hp" || id == "seen";
    };
    auto wide = [&](const columns::Column* c) {
        return (std::max)(ImGui::CalcTextSize(c->header).x, digit * (!RightAligned(*c) ? 8 : small(c) ? 3 : 5)) + pad;
    };
    float used = ImGui::GetTextLineHeight() + pad + digit * 19 + pad;  // the face, and a team letter and a long name
    for (const auto* c : cols) used += wide(c);
    while (used > width && !cols.empty()) {
        auto it = cols.end() - 1;
        if (isTags(*it) && cols.size() > 1) --it;
        used -= wide(*it);
        cols.erase(it);
    }
}

}  // namespace

// Gooseify's tab list, drawn while the tab key is held (the game's own is hidden then).
void DrawTabList() {
    const game::TabList& tab = game::CurrentTab();
    if (!tab.visible) return;

    // The game takes dead players off its list. Those about to respawn are put back, after their teammates.
    const stats::Playing now = chat::NowPlaying();
    std::vector<game::TabPlayer> listed = tab.players;
    if (chat::CurrentPlace() == chat::Place::Game && now.mode == stats::GameMode::Bedwars)
        for (const auto& name : chat::Players()) {
            const char letter = game::TeamLetter(name), color = game::TeamColor(name);
            if (!letter || !color || !chat::LifeOf(name).respawnIn) continue;
            if (std::any_of(listed.begin(), listed.end(), [&](const game::TabPlayer& p) { return p.name == name; })) continue;
            const std::string code = std::string("\xC2\xA7") + color;
            game::TabPlayer p;
            p.name = name;
            p.formatted = code + "\xC2\xA7l" + letter + " " + code + name;
            const auto mate = std::find_if(listed.rbegin(), listed.rend(), [&](const game::TabPlayer& o) { return chat::TeamLetter(o.formatted) == letter; });
            listed.insert(mate == listed.rend() ? listed.end() : mate.base(), std::move(p));
        }
    std::vector<std::string> names;
    names.reserve(listed.size());
    for (const auto& p : listed) names.push_back(p.name);
    const auto stats = stats::Snapshot(names);
    const std::string self = session::Self();
    auto cols = columns::Visible(now.mode, true);
    const bool showTags = std::any_of(cols.begin(), cols.end(), [](const columns::Column* c) { return std::string(c->id) == "tags"; });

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
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, {t.tabCellPadding.x, columns::RowPaddingY() + 1});
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
                                   ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                                   ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoMove;
    ImGui::PushFont(Font().tab);
    UseTabFonts(true);
    if (ImGui::Begin("##gooseify_tab", nullptr, flags)) {
        ImGui::SetWindowFontScale(Cfg().tabScale / Font().tabRaster);
        if (!tab.header.empty()) McCentered(tab.header);
        columns::DrawKeyProblem();

        // As many tables side by side as it takes for everyone to fit, as the game's own list does.
        const float rowH = ImGui::GetTextLineHeight() + ImGui::GetStyle().CellPadding.y * 2;
        const int footerLines = tab.footer.empty() ? 0 : 1 + (int)std::count(tab.footer.begin(), tab.footer.end(), '\n');
        const float below = (footerLines + (showTags ? 2 : 0)) * ImGui::GetTextLineHeightWithSpacing() + t.hudPadding.y + 8;
        const int players = (int)listed.size();
        const int fit = (std::max)(1, (int)((io.DisplaySize.y - ImGui::GetCursorScreenPos().y - below) / rowH) - 1);  // less the header
        const int tables = std::clamp((players + fit - 1) / fit, 1, 4);
        const int perTable = (std::min)(fit, (players + tables - 1) / tables);
        const float gap = t.tabCellPadding.x * 2;
        FitColumns(cols, stats, (io.DisplaySize.x - t.hudPadding.x * 2 - gap * (tables - 1)) / tables, tables > 1);

        // Centre the tables when the window is wider than them (last frame's width).
        static float tableWidth = 0;
        const float avail = ImGui::GetContentRegionAvail().x;
        if (tableWidth > 0 && avail > tableWidth) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (avail - tableWidth) * 0.5f);
        const float left = ImGui::GetCursorScreenPos().x;
        for (int n = 0; n < tables; ++n) {
            if (n) ImGui::SameLine(0, gap);
            ImGui::PushID(n);
            if (ImGui::BeginTable(stats::Id(now.mode), 2 + (int)cols.size(),
                                  ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_RowBg | (tables > 1 ? ImGuiTableFlags_NoHostExtendX : 0))) {
                ImGui::TableSetupColumn("");
                ImGui::TableSetupColumn("Player");
                unsigned right = 0;
                for (size_t i = 0; i < cols.size(); ++i) {
                    ImGui::TableSetupColumn(cols[i]->header);
                    if (columns::RightAligned(*cols[i])) right |= 4u << i;
                }
                HeadersRow(right);  // real headers, so their width counts when sizing columns
                const float head = ImGui::GetTextLineHeight();
                for (int i = n * perTable; i < (std::min)(players, (n + 1) * perTable); ++i) {
                    const auto& p = listed[i];
                    columns::Row r{&stats[i], &p, chat::TeamColorCode(p.formatted), chat::TeamLetter(p.formatted),
                                   !self.empty() && p.name == self};
                    r.respawn = chat::LifeOf(p.name).respawnIn;
                    r.party = !r.self && chat::InParty(p.name);
                    ImGui::TableNextRow();
                    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * (r.respawn ? 0.5f : 1.f));

                    ImGui::TableNextColumn();  // face, then the hat layer on top (64x64 skin layout)
                    if (n == 0) columns::TeamStripe(r.team);  // it sits in the window's left padding
                    if (p.skin) {
                        const auto tex = (ImTextureID)(uintptr_t)p.skin;
                        ImGui::Image(tex, {head, head}, {8 / 64.f, 8 / 64.f}, {16 / 64.f, 16 / 64.f});
                        ImGui::GetWindowDrawList()->AddImage(tex, ImGui::GetItemRectMin(), ImGui::GetItemRectMax(),
                                                             {40 / 64.f, 8 / 64.f}, {48 / 64.f, 16 / 64.f});
                    } else {
                        ImGui::Dummy({head, head});
                    }

                    ImGui::TableNextColumn();
                    if (r.self) ImGui::PushFont(Font().tabStrong);
                    const ImVec2 nameAt = ImGui::GetCursorScreenPos();
                    McText(p.formatted);
                    if (r.self) ImGui::PopFont();
                    columns::NameMarks(r, nameAt);
                    columns::DrawCells(r, cols, now, false);
                    ImGui::PopStyleVar();
                }
                ImGui::EndTable();
                tableWidth = ImGui::GetItemRectMax().x - left;
            }
            ImGui::PopID();
        }
        if (players > tables * perTable) ImGui::TextColored(T().textDim, "and %d more", players - tables * perTable);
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
