// Session Stats: your numbers since the session started, against your overall.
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

namespace {
double Ratio(int a, int b) { return b ? (double)a / b : a; }

// One "label  session (overall)" row; the session value is green when it beats your overall ratio.
void RatioRow(const char* label, double session, double overall) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(label);
    ImGui::TableNextColumn();
    ImVec4 col = session >= overall ? T().good : T().worse;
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

}  // namespace

void DrawSession(bool menuOpen) {
    session::View v = session::Get();
    if (!hud::Begin(hud::Session, menuOpen, v.ready)) {
        hud::End();
        return;
    }
    if (hud::Sample()) v = sample::Session();
    if (!v.ready) {
        hud::Header();
        hud::Empty(v.status.c_str());
        hud::End();
        return;
    }
    const auto& d = v.delta;
    const auto& o = v.overall;
    char detail[96];
    snprintf(detail, sizeof detail, "%lld:%02lld:%02lld  \xC2\xB7  %d games  \xC2\xB7  WS %s", v.seconds / 3600,
             v.seconds / 60 % 60, v.seconds % 60, d.wins + d.losses,
             o.winstreak < 0 ? "?" : std::to_string(o.winstreak).c_str());
    hud::Header(detail);
    if (ImGui::BeginTable("session", 3, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_RowBg)) {
        ImGui::TableSetupColumn("");
        ImGui::TableSetupColumn("Session");
        ImGui::TableSetupColumn("Overall");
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
    if (menuOpen && !hud::Sample() && !hud::Editing() && ImGui::SmallButton("Reset session")) session::Reset();
    hud::End();
}

}  // namespace goose::ui
