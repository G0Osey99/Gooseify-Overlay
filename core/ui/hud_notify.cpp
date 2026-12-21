// Corner notifications, and the check that raises one for tagged players.
#include "ui/screens.h"
#include "ui/icons.h"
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
// Notifications stack out from a box you can drag while the menu is open: down from it in the top
// half of the screen, up from it in the bottom half, right-aligned on the right half. Each fades
// out over its last 0.4 s.
ImVec2 g_notifyBox{280, 56};  // the drag box's size, which is also where the stack starts

}  // namespace

void DrawNotifications(bool menuOpen) {
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    if (!Cfg().notifications) return;
    ImVec2 pos;
    if (Cfg().notifyX >= 0) {
        // Whole pixels: ImGui truncates window positions, and a fraction would read as a drag.
        pos = {std::floor(Cfg().notifyX * display.x + 0.5f), std::floor(Cfg().notifyY * display.y + 0.5f)};
    } else {  // not moved yet: the chosen corner
        const bool r = Cfg().notifyCorner & 1, b = Cfg().notifyCorner >= 2;
        pos = {r ? display.x - 12 - g_notifyBox.x : 12, b ? display.y - 12 - g_notifyBox.y : 12};
    }

    // The box is put where the config says whenever that changes (menu opened, reset, corner moved
    // because the box resized); any other difference from that spot is the user dragging it.
    static bool wasOpen = false, dirty = false;
    static ImVec2 placed{-1e9f, -1e9f};
    if (menuOpen) {
        if (!wasOpen || std::abs(pos.x - placed.x) > 0.5f || std::abs(pos.y - placed.y) > 0.5f)
            ImGui::SetNextWindowPos(pos, ImGuiCond_Always);
        if (BeginHud("Notifications", nullptr, true, ImGuiWindowFlags_NoSavedSettings)) {
            HudTitle(ICON_BELL, "Notifications");
            ImGui::TextDisabled("Drag this box to move where they appear");
            const ImVec2 p = ImGui::GetWindowPos();
            g_notifyBox = ImGui::GetWindowSize();
            const bool dragged = wasOpen && std::abs(pos.x - placed.x) <= 0.5f && std::abs(pos.y - placed.y) <= 0.5f &&
                                 (std::abs(p.x - pos.x) > 1.f || std::abs(p.y - pos.y) > 1.f);
            if (dragged && display.x > 0 && display.y > 0) {
                Cfg().notifyX = std::clamp(p.x / display.x, 0.f, 1.f);
                Cfg().notifyY = std::clamp(p.y / display.y, 0.f, 1.f);
                // What the config gives back next frame, so a box dragged past an edge isn't snapped back mid-drag.
                pos = {std::floor(Cfg().notifyX * display.x + 0.5f), std::floor(Cfg().notifyY * display.y + 0.5f)};
                dirty = true;
            }
        }
        EndHud();
        placed = pos;
        if (dirty && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {  // drag finished: keep it
            SaveConfig();
            dirty = false;
        }
    } else if (dirty) {
        SaveConfig();
        dirty = false;
    }
    wasOpen = menuOpen;

    // Keep the stack on screen even if the box was dragged mostly past an edge.
    pos.x = std::clamp(pos.x, 0.f, (std::max)(0.f, display.x - g_notifyBox.x));
    pos.y = std::clamp(pos.y, 0.f, (std::max)(0.f, display.y - g_notifyBox.y));

    const unsigned long long now = GetTickCount64();
    const unsigned long long life = (unsigned long long)(Cfg().notifySeconds * 1000);
    const auto items = notify::Active(now, life);
    if (items.empty()) return;
    const bool right = pos.x + g_notifyBox.x * 0.5f > display.x * 0.5f;
    const bool bottom = pos.y + g_notifyBox.y * 0.5f > display.y * 0.5f;
    const float x = right ? pos.x + g_notifyBox.x : pos.x;
    float y = bottom ? pos.y + g_notifyBox.y : pos.y;
    if (menuOpen) y += bottom ? -(g_notifyBox.y + 6) : g_notifyBox.y + 6;  // past the drag box
    for (auto it = items.rbegin(); it != items.rend(); ++it) {
        const unsigned long long age = it->at > now ? 0 : now - it->at;
        const float alpha = (std::min)(1.f, (std::min)(age / 150.f, (life - (std::min)(age, life)) / 400.f));
        ImGui::SetNextWindowPos({x, y}, ImGuiCond_Always, {right ? 1.f : 0.f, bottom ? 1.f : 0.f});
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, (std::max)(0.f, alpha));
        char id[48];
        snprintf(id, sizeof id, "##notify%d", (int)(it->seq % 8));  // at most 6 on screen: slots never clash
        if (BeginHud(id, nullptr, false, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove)) {
            const float wrap = ImGui::GetFontSize() * 18;
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + wrap);
            ImGui::TextColored(Rgb(it->color), "%s", it->title.c_str());
            if (!it->body.empty()) ImGui::TextColored(T().textSoft, "%s", it->body.c_str());
            ImGui::PopTextWrapPos();
            const ImVec2 p = ImGui::GetWindowPos(), s = ImGui::GetWindowSize();
            ImGui::GetWindowDrawList()->AddRectFilled(p, {p.x + 3, p.y + s.y}, ImGui::GetColorU32(Rgb(it->color)), 4,
                                                      ImDrawFlags_RoundCornersLeft);
            y += (bottom ? -1 : 1) * (s.y + 6);
        }
        EndHud();
        ImGui::PopStyleVar();
    }
}

// A corner notification for each player in your lobby who carries a warning tag (once per server).
void CheckTaggedPlayers() {
    static unsigned long long last = 0;
    static std::string server;
    static std::unordered_set<std::string> told;
    const unsigned long long now = GetTickCount64();
    if (now - last < 1000) return;
    last = now;
    if (const std::string s = chat::Server(); s != server) {
        server = s;
        told.clear();
    }
    const auto players = chat::Players();
    if (players.empty()) return;
    const std::string self = session::Self();
    for (const auto& s : stats::Snapshot(players)) {
        if (s.name == self || told.count(s.name)) continue;
        std::string body;
        unsigned color = 0;
        for (const auto& t : s.tags) {
            if (t.info || !t.verified) continue;
            if (!color) color = t.color;
            body += (body.empty() ? "" : "\n") + t.source + ": " + t.label;
        }
        if (body.empty()) continue;
        told.insert(s.name);
        notify::Push(notify::Kind::Tagged, s.name + " is tagged", body, color);
    }
}

}  // namespace goose::ui
