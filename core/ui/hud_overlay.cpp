// The overlay: the lobby with stats, encounters and parties.
#include "ui/screens.h"
#include "ui/columns.h"
#include "ui/hud.h"
#include "ui/icons.h"
#include "ui/sample.h"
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

// The overlay: everyone in your lobby with their stats for the mode you're in, grouped by team.
void DrawOverlay(bool menuOpen) {
    std::vector<std::string> players = chat::Players();
    auto parties = chat::Parties();
    const bool live = !players.empty() || !parties.empty();
    if (!live && !menuOpen) return;
    if (!hud::Begin(hud::Overlay, menuOpen, live)) {
        hud::End();
        return;
    }
    const bool sampled = hud::Sample();
    if (sampled) {
        players = sample::LobbyNames();
        parties.clear();
    }
    // Everything known about 16 players is a lot to copy, and it changes a few times a second at most.
    static std::vector<stats::PlayerStats> stats;
    static std::vector<int> seen;  // games with each of them before this one
    static std::vector<std::string> copied;
    static unsigned long long copiedAt = 0;
    static bool wasSampled = false;
    const unsigned long long tick = GetTickCount64();
    const bool fresh = sampled || wasSampled || copied != players || tick - copiedAt >= 100;
    if (fresh) {
        stats = sampled ? sample::Lobby() : stats::Snapshot(players);
        copied = players;
        copiedAt = tick;
        wasSampled = sampled;
        seen.clear();
        for (const auto& s : stats)
            seen.push_back(sampled ? (s.name == "Larkspur_" ? 4 : 0) : s.state == stats::State::Nicked ? 0 : encounters::TimesBefore(s.name, s.uuid, chat::CurrentGameKey()));
    }
    const stats::Playing now = sampled ? columns::Shown() : chat::NowPlaying();
    const std::string self = sampled ? sample::Self() : session::Self();
    std::vector<game::TeamState> teams;
    if (Cfg().teamBeds && now.mode == stats::GameMode::Bedwars) teams = sampled ? sample::GameHud(GetTickCount64()).teams : game::CurrentHud().teams;
    std::vector<columns::Row> rows;
    for (size_t i = 0; i < stats.size(); ++i) {
        const auto& s = stats[i];
        columns::Row r{&s};
        r.team = sampled ? sample::TeamOf(s.name) : game::TeamColor(s.name);
        r.letter = sampled ? sample::TeamLetterOf(s.name) : game::TeamLetter(s.name);
        r.self = !self.empty() && s.name == self;
        r.seen = seen[i];
        const chat::Life life = sampled ? sample::LifeOf(s.name) : chat::LifeOf(s.name);
        r.away = life.away;
        r.out = life.out || std::any_of(teams.begin(), teams.end(), [&](const game::TeamState& t) { return t.letter == r.letter && t.Out(); });
        r.respawn = life.respawnIn;
        r.party = !r.self && (sampled ? s.name == "pondhopper" : chat::InParty(s.name));
        rows.push_back(r);
    }
    static columns::SteadyOrder steady;
    steady.Sort(rows, Cfg().overlaySort, now, GetTickCount64());

    hud::Header(players.empty() ? std::string() : std::to_string(players.size()) + " players", stats::Title(now).c_str());
    columns::DrawKeyProblem();
    if (rows.empty())
        hud::Empty(chat::CurrentPlace() == chat::Place::Pregame ? "Players fill in when the game starts, or type /who"
                                                                : "Players fill in when a game starts");
    if (Cfg().lobbySummary) columns::DrawSummary(columns::Summarize(rows, now), now.mode);
    if (!parties.empty()) {
        std::string line = "Parties:";
        for (const auto& p : parties) line += " " + std::to_string(p.size) + (p.size == 2 ? "?" : "") + (p.includesYou ? " (you)" : "");
        ImGui::TextColored(T().party, "%s", line.c_str());
    }

    columns::DrawTeams(columns::Teams(rows, now, teams), now.mode);

    const bool brief = Cfg().overlayShort;
    const auto cols = brief ? columns::Short(now.mode) : columns::Visible(now.mode, false);
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, {T().hudCellPadding.x, columns::RowPaddingY()});
    if (!rows.empty() && ImGui::BeginTable(stats::Id(now.mode), 1 + (int)cols.size(), ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) {
        ImGui::TableSetupColumn("Player");
        unsigned right = 0;
        for (size_t i = 0; i < cols.size(); ++i) {
            ImGui::TableSetupColumn(cols[i]->header);
            if (columns::RightAligned(*cols[i])) right |= 2u << i;
        }
        HeadersRow(right);
        for (const auto& r : rows) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            // With the menu open, right-clicking a row opens your note on that player.
            const float top = ImGui::GetCursorScreenPos().y - ImGui::GetStyle().CellPadding.y;
            const float bottom = top + ImGui::GetTextLineHeight() + ImGui::GetStyle().CellPadding.y * 2;
            const float mouse = ImGui::GetIO().MousePos.y;
            if (menuOpen && !sampled && !r.self && mouse >= top && mouse < bottom && ImGui::IsWindowHovered()) {
                ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg1, ImGui::GetColorU32(T().rowStripe));
                if (ImGui::IsMouseClicked(1)) 
                    OpenNoteEditor(r.s->name, r.s->state == stats::State::Ok ? r.s->uuid : "", r.s->state == stats::State::Nicked);
            }
            ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * (r.away || r.out ? 0.5f : 1.f));
            columns::TeamStripe(r.team);
            if (r.letter) {  // the team's letter as well as its colour, as in the game's tab list
                ImGui::PushFont(FontFor(Font().hudStrong));
                ImGui::TextColored(columns::TeamColor(r.team), "%c", r.letter);
                ImGui::PopFont();
                ImGui::SameLine(0, ImGui::GetFontSize() * 0.4f);
            }
            const ImVec2 nameAt = ImGui::GetCursorScreenPos();
            if (r.self) ImGui::PushFont(Font().hudStrong);
            ImGui::TextColored(r.self ? T().textBright : T().text, "%s", r.s->name.c_str());
            if (r.self) ImGui::PopFont();
            else if (menuOpen && !sampled && ImGui::IsItemHovered()) ImGui::SetTooltip("Right-click to write a note");
            columns::NameMarks(r, nameAt);
            if (brief && !r.s->tags.empty()) {
                ImGui::SameLine(0, ImGui::GetFontSize() * 0.4f);
                DrawTags(*r.s);
            }
            columns::DrawCells(r, cols, now, menuOpen);
            ImGui::PopStyleVar();
        }
        ImGui::EndTable();
    }
    ImGui::PopStyleVar();
    hud::End();
}

}  // namespace goose::ui
