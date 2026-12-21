// Your Bed Wars quests, in lobbies.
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

// Your Bed Wars quests, in lobbies (a game is no time to read a checklist).
void DrawQuests(bool menuOpen) {
    const auto place = chat::CurrentPlace();
    if (place == chat::Place::Game && !menuOpen) return;
    quests::View v = quests::Get();
    if (!hud::Begin(hud::Quests, menuOpen, v.ready)) {
        hud::End();
        return;
    }
    if (hud::Sample()) v = sample::Quests();
    int done = 0;
    for (const auto& q : v.quests) done += q.status == quests::Quest::Status::Done;
    hud::Header(v.ready ? std::to_string(done) + " of " + std::to_string(v.quests.size()) + " done" : std::string());
    if (!v.ready) {
        hud::Empty(v.status.empty() ? "Loads with Session Stats" : v.status.c_str());
        hud::End();
        return;
    }
    if (ImGui::BeginTable("quests", 2, ImGuiTableFlags_SizingFixedFit)) {
        bool weeklyHeader = false;
        for (const auto& q : v.quests) {
            if (q.weekly && !weeklyHeader) {
                weeklyHeader = true;
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::PushFont(Font().hudSmall);
                ImGui::TextColored(T().textDim, "Weekly");
                ImGui::PopFont();
            }
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            using S = quests::Quest::Status;
            const ImVec4 color = q.status == S::Done ? T().good : q.status == S::Active ? T().textBright : T().textDim;
            ImGui::TextColored(color, "%s", q.name.c_str());
            if (ImGui::IsItemHovered() && !q.description.empty()) ImGui::SetTooltip("%s", q.description.c_str());
            ImGui::TableNextColumn();
            if (q.status == S::Done)
                ImGui::TextColored(T().good, "done");
            else if (q.status == S::Active)
                ImGui::Text("%d/%d", q.progress, q.target);
            else
                ImGui::TextColored(T().textDim, "not started");
        }
        ImGui::EndTable();
    }
    hud::End();
}

}  // namespace goose::ui
