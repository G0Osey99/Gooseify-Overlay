// Corner notifications, and the check that raises one for tagged players.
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
#include "imgui_internal.h"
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
// The drag box's size at 1080p before it has been drawn once; the stack starts from it.
constexpr ImVec2 kBoxSize{280, 56};

float EaseOut(float t) {  // cubic-bezier(0.22, 1, 0.36, 1), near enough
    t = std::clamp(t, 0.f, 1.f);
    return 1 - std::pow(1 - t, 4.f);
}
}  // namespace

// Notifications stack out from a box placed like any HUD: down from it in the top half of the
// screen, up from it in the bottom half, right-aligned on the right half. The box shows while the
// menu is open, so it can be moved in the HUD editor. Each slides in and fades out over its last 0.4 s.
void DrawNotifications(bool menuOpen) {
    if (!Cfg().notifications) return;
    const unsigned long long now = GetTickCount64();
    const unsigned long long life = (unsigned long long)(Cfg().notifySeconds * 1000);
    const auto items = hud::Editing() ? sample::Notifications(now) : notify::Active(now, life);
    if (items.empty() && !menuOpen) return;
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    const float k = display.y / 1080.f;
    ImVec2 box = hud::LastSize(hud::Notify);
    if (box.x <= 0) box = {kBoxSize.x * k, kBoxSize.y * k};
    if (menuOpen) {
        if (hud::Begin(hud::Notify, true, true)) {
            hud::Header();
            hud::Empty("They appear here");
        }
        hud::End();
        box = hud::LastSize(hud::Notify);
    }
    const ImVec2 pos = menuOpen ? hud::LastPos(hud::Notify) : hud::PlacedPos(hud::Notify, box);
    if (items.empty()) return;
    const int anchor = hud::Layout(hud::Notify).anchor;
    const bool right = anchor & 1, bottom = anchor & 2;
    const float gap = 8 * k;
    const float x = right ? pos.x + box.x : pos.x;
    float y = bottom ? pos.y + box.y : pos.y;
    if (menuOpen) y += bottom ? -(box.y + gap) : box.y + gap;  // past the drag box
    const bool still = Cfg().reduceMotion || hud::Editing();
    for (auto it = items.rbegin(); it != items.rend(); ++it) {
        const unsigned long long age = it->at > now ? 0 : now - it->at;
        const float in = still ? 1 : EaseOut(age / 180.f);
        const float out = still ? 1 : (std::min)(1.f, (life - (std::min)(age, life)) / 400.f);
        const float slide = (1 - in) * 24 * k * (right ? 1 : -1);  // in from the nearer screen edge
        char id[48];
        snprintf(id, sizeof id, "##notify%d", (int)(it->seq % 8));  // at most 6 on screen: slots never clash
        // Past any HUD in its way, and not at all when there's no room left for it.
        const ImGuiWindow* before = ImGui::FindWindowByName(id);
        const ImVec2 size = before && before->Size.x > 32 ? before->Size : box;
        y = hud::PastOthers(hud::Notify, right ? x - size.x : x, y, size, bottom);
        if (bottom ? y - size.y < 0 : y + size.y > display.y) break;
        if (hud::BeginExtra(hud::Notify, id, {x + slide, y}, {right ? 1.f : 0.f, bottom ? 1.f : 0.f}, (std::max)(0.f, in * out))) {
            const ImVec2 p = ImGui::GetWindowPos(), s = ImGui::GetWindowSize();
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ImGui::GetFontSize() * 18);
            ImGui::PushFont(Font().hudStrong);
            ImGui::TextColored(Rgb(OnPanel(it->color)), "%s", it->title.c_str());
            ImGui::PopFont();
            if (!it->body.empty()) ImGui::TextColored(T().textSoft, "%s", it->body.c_str());
            ImGui::PopTextWrapPos();
            // The kind's colour as a stripe on the leading edge, inside the rounded corner.
            const float r = T().hudRounding;
            ImGui::GetWindowDrawList()->AddRectFilled({p.x, p.y + r}, {p.x + 3 * k, p.y + s.y - r}, ImGui::GetColorU32(Rgb(it->color)));
            y += (bottom ? -1 : 1) * (s.y + gap);
        }
        hud::EndExtra();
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
    if (const std::string s = chat::CurrentGameKey(); s != server) {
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
            if (t.source == notes::kSource && !t.reason.empty()) body += " (" + t.reason + ")";
        }
        if (body.empty()) continue;
        told.insert(s.name);
        notify::Push(notify::Kind::Tagged, s.name + " is tagged", body, color);
    }
}

}  // namespace goose::ui
