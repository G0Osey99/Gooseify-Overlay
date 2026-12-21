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
               (h.diamond.count || h.diamond.estimated || h.emerald.count || h.emerald.estimated || !h.effects.empty());
    };
    const bool live = anyIn(game::CurrentHud());
    if (!live && !menuOpen) return;
    if (!hud::Begin(hud::Game, menuOpen, live)) {
        hud::End();
        return;
    }
    const game::GameHud h = hud::Sample() ? sample::GameHud(GetTickCount64()) : game::CurrentHud();
    const bool any = anyIn(h);
    hud::Header();
    if (!any) hud::Empty("Generator timers and your potions show here in games");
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
            ImGui::TextColored(T().textDim, "%s", Roman(e.level));
            ImGui::TableNextColumn();
            ImGui::TextColored(left <= 5 ? T().bad : T().textBright, "%lld:%02lld", left / 60, left % 60);
        }
        ImGui::EndTable();
    }
    hud::End();
}

}  // namespace goose::ui
