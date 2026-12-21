// The Bed Wars overlay: the lobby with stats, encounters and parties.
#include "ui/screens.h"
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

void DrawOverlay(bool menuOpen) {
    std::vector<std::string> players = chat::Players();
    auto parties = chat::Parties();
    const bool live = !players.empty() || !parties.empty();
    if (!live && !menuOpen) return;
    if (!hud::Begin(hud::Overlay, menuOpen, live)) {
        hud::End();
        return;
    }
    if (hud::Sample()) {
        players = sample::LobbyNames();
        parties.clear();
    }
    auto rows = hud::Sample() ? sample::Lobby() : stats::Snapshot(players);
    std::stable_sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) {
        if ((a.state == stats::State::Ok) != (b.state == stats::State::Ok)) return a.state == stats::State::Ok;
        return a.Fkdr() > b.Fkdr();
    });

    hud::Header(players.empty() ? std::string() : std::to_string(players.size()) + " players");
    if (rows.empty())
        hud::Empty(chat::CurrentPlace() == chat::Place::Pregame ? "Players fill in when the game starts, or type /who"
                                                                : "Players fill in when a Bed Wars game starts");

    if (!parties.empty()) {
        std::string line = "Parties:";
        for (const auto& p : parties) line += " " + std::to_string(p.size) + (p.includesYou ? " (you)" : "");
        ImGui::TextColored(T().party, "%s", line.c_str());
    }

    const std::string server = chat::CurrentGameKey();
    const bool showMonthly = !Cfg().urchinKey.empty() && Cfg().urchinMonthly;
    const bool showTags = !Cfg().urchinKey.empty() || !Cfg().xadiaKey.empty() || !Cfg().watcherKey.empty() ||
                          !Cfg().bordicKey.empty();
    std::vector<const char*> headers = {"Player", "Seen", "Stars", "FKDR"};
    if (showMonthly) headers.push_back("MFKDR");
    for (const char* h : {"WLR", "Finals", "Wins", "WS"}) headers.push_back(h);
    if (showTags) headers.push_back("Tags");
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
                ImGui::TextColored(seen >= 3 ? T().caution : T().textSoft, "%dx", seen);
            ImGui::TableNextColumn();
            switch (r.state) {
                case stats::State::Pending: ImGui::TextDisabled("..."); continue;
                case stats::State::Nicked: ImGui::TextColored(T().bad, "Nick"); continue;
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
    hud::End();
}

}  // namespace goose::ui
