// The Game HUD: generator timers and your potion effects.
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

// Generator timers and your potion effects, in games.
void DrawGameHud(bool menuOpen) {
    auto anyIn = [](const game::GameHud& h) {
        return h.inGame &&
               (h.diamond.count || h.diamond.estimated || h.emerald.count || h.emerald.estimated || !h.effects.empty() ||
                (Cfg().gameEvents && !h.event.empty()) || (Cfg().gameCounts && h.counted));
    };
    const bool live = anyIn(game::CurrentHud());
    if (!live && !menuOpen) return;
    if (!hud::Begin(hud::Game, menuOpen, live)) {
        hud::End();
        return;
    }
    const game::GameHud h = hud::Sample() ? sample::GameHud(GetTickCount64()) : game::CurrentHud();
    const bool any = anyIn(h);
    char clock[16] = "";
    if (Cfg().gameEvents && h.gameTime >= 0) snprintf(clock, sizeof clock, "%d:%02d", h.gameTime / 60, h.gameTime % 60);
    hud::Header(clock);
    if (!any) hud::Empty("Generator timers, the next event and your potions show here in games");
    if (Cfg().gameEvents && !h.event.empty()) {
        ImGui::TextColored(T().textDim, "Next");
        ImGui::SameLine();
        ImGui::TextUnformatted(h.event.c_str());
        if (h.eventIn >= 0) {
            ImGui::SameLine();
            ImGui::TextColored(h.eventIn <= 30 ? T().mild : T().textBright, "%d:%02d", h.eventIn / 60, h.eventIn % 60);
        }
    }
    if (Cfg().gameCounts && h.counted) {
        auto count = [](const char* label, int n) {
            ImGui::TextColored(T().textDim, "%s", label);
            ImGui::SameLine(0, ImGui::GetFontSize() * 0.35f);
            ImGui::Text("%d", n);
        };
        const float gap = ImGui::GetFontSize() * 0.9f;
        count("Kills", h.kills);
        ImGui::SameLine(0, gap);
        count("Finals", h.finals);
        ImGui::SameLine(0, gap);
        count("Beds", h.beds);
    }
    if (any && ImGui::BeginTable("game", 3, ImGuiTableFlags_SizingFixedFit)) {
        auto gen = [](const char* name, const ImVec4& color, const game::Generator& g) {
            if (!g.count && !g.estimated) return;
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextColored(color, "%s", name);
            ImGui::TableNextColumn();
            ImGui::TextColored(T().textDim, "%s", g.tier.c_str());
            ImGui::TableNextColumn();
            if (g.seconds >= 0 && g.estimated)
                ImGui::TextColored(T().textDim, "~%ds", g.seconds);  // out of range: counted on
            else if (g.seconds >= 0)
                ImGui::Text("%ds", g.seconds);
        };
        gen("Diamond", T().diamond, h.diamond);
        gen("Emerald", T().emerald, h.emerald);
        const unsigned long long now = GetTickCount64();
        for (const auto& e : h.effects) {
            const long long left = e.endsAt > now ? (long long)(e.endsAt - now) / 1000 : 0;
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(e.name.c_str());
            ImGui::TableNextColumn();
            if (e.level > 0) ImGui::TextColored(T().textDim, "%s", Roman(e.level));
            ImGui::TableNextColumn();
            ImGui::TextColored(left <= 5 ? T().bad : T().textBright, "%lld:%02lld", left / 60, left % 60);
        }
        ImGui::EndTable();
    }
    hud::End();
}

}  // namespace goose::ui
