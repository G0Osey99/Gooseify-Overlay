#include "render/ui.h"

#include <algorithm>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

#include "config.h"
#include "core.h"
#include "game/chat.h"
#include "game/game.h"
#include "game/jvm.h"
#include "game/log_watcher.h"
#include "imgui.h"
#include "stats/encounters.h"
#include "stats/hypixel.h"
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

void DrawOverlay(bool menuOpen) {
    std::vector<std::string> players = chat::Players();
    if (players.empty() && chat::Parties().empty() && !menuOpen) return;

    auto rows = stats::Snapshot(players);
    std::stable_sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) {
        if ((a.state == stats::State::Ok) != (b.state == stats::State::Ok)) return a.state == stats::State::Ok;
        return a.Fkdr() > b.Fkdr();
    });

    ImGuiWindowFlags flags = ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse;
    if (!menuOpen) flags |= ImGuiWindowFlags_NoInputs;  // click-through while you play
    ImGui::SetNextWindowPos({10, 10}, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowBgAlpha(0.6f);
    if (!ImGui::Begin("Bed Wars", nullptr, flags)) {
        ImGui::End();
        return;
    }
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
    if (!rows.empty() &&
        ImGui::BeginTable("bw", 8, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_PadOuterX)) {
        for (const char* h : {"Player", "Seen", "Stars", "FKDR", "WLR", "Finals", "Wins", "WS"}) ImGui::TableSetupColumn(h);
        ImGui::TableHeadersRow();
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
            ImGui::TableNextColumn();
            ImGui::Text("%.2f", r.Wlr());
            ImGui::TableNextColumn();
            ImGui::Text("%d", r.finals);
            ImGui::TableNextColumn();
            ImGui::Text("%d", r.wins);
            ImGui::TableNextColumn();
            if (r.winstreak < 0)
                ImGui::TextDisabled("?");  // hidden in the player's API settings; Coral can fill this in later
            else
                ImGui::Text("%d", r.winstreak);
        }
        ImGui::EndTable();
    }
    ImGui::End();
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
    ImGuiWindowFlags flags = ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse;
    if (!menuOpen) flags |= ImGuiWindowFlags_NoInputs;
    ImGui::SetNextWindowPos({10, 260}, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowBgAlpha(0.6f);
    if (!ImGui::Begin("Session Stats", nullptr, flags)) {
        ImGui::End();
        return;
    }
    if (!v.ready) {
        ImGui::TextDisabled("%s", v.status.c_str());
        ImGui::End();
        return;
    }
    const auto& d = v.delta;
    const auto& o = v.overall;
    ImGui::Text("%lld:%02lld:%02lld   %d games   WS %s", v.seconds / 3600, v.seconds / 60 % 60, v.seconds % 60,
                d.wins + d.losses, o.winstreak < 0 ? "?" : std::to_string(o.winstreak).c_str());
    if (ImGui::BeginTable("session", 3, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_PadOuterX)) {
        ImGui::TableSetupColumn("");
        ImGui::TableSetupColumn("Session");
        ImGui::TableSetupColumn("Overall");
        ImGui::TableHeadersRow();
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
    ImGui::End();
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

    ImGui::SetNextWindowSize({480, 340}, ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Gooseify")) {
        ImGui::End();
        return;
    }
    if (ImGui::BeginTabBar("tabs")) {
        if (ImGui::BeginTabItem("Overlay")) {
            if (ImGui::Checkbox("Show Bed Wars overlay", &Cfg().overlayVisible)) SaveConfig();
            if (ImGui::Checkbox("Stats in the tab list", &Cfg().tabStats)) SaveConfig();
            if (ImGui::Checkbox("FKDR tags in chat", &Cfg().chatTags)) SaveConfig();
            if (ImGui::Checkbox("Session Stats", &Cfg().sessionHud)) SaveConfig();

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

void Draw(bool menuOpen) {
    if (Cfg().overlayVisible) DrawOverlay(menuOpen);
    if (Cfg().sessionHud) DrawSession(menuOpen);
    if (menuOpen) DrawMenu();
}

}  // namespace goose::ui
