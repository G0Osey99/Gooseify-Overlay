// Session Stats: your numbers since the session started, against your overall.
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

namespace {
// One "label  session (overall)" row; the session value is green when it beats your overall ratio.
// played: something to divide this session; until then there's no ratio, rather than a bad one.
void RatioRow(const char* label, double session, double overall, bool played) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(label);
    ImGui::TableNextColumn();
    ImVec4 col = session >= overall ? T().good : T().worse;
    if (played) ImGui::TextColored(overall < 0 ? T().textBright : col, "%.2f", session);
    else ImGui::TextColored(T().textUnknown, "-");
    ImGui::TableNextColumn();
    if (overall >= 0) ImGui::TextDisabled("%.2f", overall);
    else ImGui::TextColored(T().textUnknown, "-");  // nothing to hold it against
}

void TimeRow(const session::GameTime& t) {
    if (!t.games) return;
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::TextUnformatted("Game time");
    ImGui::TableNextColumn();
    ImGui::Text("%lld:%02lld", t.Average() / 60, t.Average() % 60);
    ImGui::TableNextColumn();
    ImGui::TextDisabled("average");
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
    const stats::Playing now = hud::Sample() ? columns::Shown() : chat::NowPlaying();
    const bool bedwars = now.mode == stats::GameMode::Bedwars, skywars = now.mode == stats::GameMode::SkyWars;
    // SkyWars' and Duels' figures; Bed Wars has its own.
    const stats::Record& session = skywars ? d.sky.all : d.duels.Of(now.duel);
    const stats::Record& overall = skywars ? o.sky.all : o.duels.Of(now.duel);
    const int games = bedwars ? d.wins + d.losses : session.Games(), streak = bedwars ? o.winstreak : overall.winstreak;
    char detail[96];
    snprintf(detail, sizeof detail, "%lld:%02lld:%02lld  \xC2\xB7  %d games", v.seconds / 3600, v.seconds / 60 % 60,
             v.seconds % 60, games);
    std::string line = detail;
    if (!skywars) line += "  \xC2\xB7  WS " + (streak < 0 ? "?" : std::to_string(streak));  // SkyWars has none
    hud::Header(line, bedwars ? nullptr : (stats::Title(now) + " session").c_str());
    if (ImGui::BeginTable("session", 3, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_RowBg)) {
        ImGui::TableSetupColumn("");
        ImGui::TableSetupColumn("Session");
        // Urchin's month only has final kills and deaths, so its other rows have nothing to compare with.
        const bool month = bedwars && Cfg().sessionCompare == 1;
        ImGui::TableSetupColumn(month ? "Month" : "Overall");
        HeadersRow();
        auto shown = [](const char* id) {
            const auto& rows = Cfg().sessionRows;
            return std::find(rows.begin(), rows.end(), id) != rows.end();
        };
        if (bedwars) {
            double fkdr = o.Fkdr();
            if (month) {
                if (hud::Sample()) {
                    fkdr = 3.1;
                } else {
                    const std::string self = session::Self();
                    stats::Request(self);  // a no-op once cached
                    const auto me = stats::Snapshot({self})[0];
                    fkdr = me.HasMonthly() ? me.Mfkdr() : -1;
                }
            }
            if (shown("fkdr")) RatioRow("FKDR", d.Fkdr(), fkdr, d.finals + d.finalDeaths > 0);
            if (shown("wlr")) RatioRow("WLR", d.Wlr(), month ? -1 : o.Wlr(), d.wins + d.losses > 0);
            if (shown("bblr")) RatioRow("BBLR", d.Bblr(), month ? -1 : o.Bblr(), d.beds + d.bedsLost > 0);
            if (shown("finals")) CountRow("Finals", d.finals, d.finalDeaths);
            if (shown("wins")) CountRow("Wins", d.wins, d.losses);
            if (shown("beds")) CountRow("Beds", d.beds, d.bedsLost);
        } else {
            RatioRow("KDR", session.Kdr(), overall.Kdr(), session.kills + session.deaths > 0);
            RatioRow("WLR", session.Wlr(), overall.Wlr(), session.wins + session.losses > 0);
            CountRow("Kills", session.kills, session.deaths);
            CountRow("Wins", session.wins, session.losses);
        }
        if (shown("time")) TimeRow(v.time[(int)now.mode]);
        ImGui::EndTable();
    }
    if (v.uncounted) ImGui::TextColored(T().mild, "This game isn't counted: a Dream or private game");
    if (!v.status.empty()) ImGui::TextDisabled("%s", v.status.c_str());
    else if (v.updatedAgo >= 0) ImGui::TextDisabled("%supdated %llds ago", v.live && bedwars ? "live from chat, API " : "", v.updatedAgo);
    if (menuOpen && !hud::Sample() && !hud::Editing() && ImGui::SmallButton("Reset session")) session::Reset();
    hud::End();
}

}  // namespace goose::ui
