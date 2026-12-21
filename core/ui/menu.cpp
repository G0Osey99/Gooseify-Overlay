// The menu (Right Shift): settings, services, automation, encounters and debug.
#include "ui/columns.h"
#include "ui/hud.h"
#include "ui/icons.h"
#include "ui/screens.h"
#include "ui/theme.h"
#include "ui/widgets.h"
#include "version.h"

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
// One key field per service. Keys are only applied on Save, so a half-typed key isn't sent anywhere.
void DrawServices() {
    struct KeyField {
        const char* label;
        std::string* value;
        const char* where;
        char buf[128];
        bool loaded;
    };
    static KeyField fields[] = {
        {"Urchin", &Cfg().urchinKey, "Urchin's Discord bot", {}, false},
        {"Xadia", &Cfg().xadiaKey, "Xadia's Discord bot: /key generate", {}, false},
        {"Watcher", &Cfg().watcherKey, "Watcher's Discord bot: /apikey", {}, false},
        {"Bordic", &Cfg().bordicKey, "Vega's Discord bot (optional)", {}, false},
    };
    const auto statuses = stats::providers::Statuses();
    auto statusLine = [&](const char* name) {
        for (const auto& s : statuses) {
            if (strcmp(s.name, name) != 0) continue;
            if (!s.active && !s.lastError.empty())
                ImGui::TextColored(T().bad, "%s", s.lastError.c_str());
            else if (s.active)
                ImGui::TextDisabled("%d looked up, %d failed%s%s", s.ok, s.failed, s.lastError.empty() ? "" : "; last: ",
                                    s.lastError.c_str());
        }
    };

    bool changed = false;
    for (auto& f : fields) {
        if (!f.loaded) {
            strncpy_s(f.buf, f.value->c_str(), _TRUNCATE);
            f.loaded = true;
        }
        ImGui::PushID(f.label);
        ImGui::SeparatorText(f.label);
        ImGui::SetNextItemWidth(260);
        ImGui::InputTextWithHint("##key", "API key", f.buf, sizeof f.buf, ImGuiInputTextFlags_Password);
        ImGui::SameLine();
        if (ImGui::Button("Save")) {
            *f.value = f.buf;
            changed = true;
        }
        ImGui::SameLine();
        ImGui::TextDisabled("from %s", f.where);
        if (f.value == &Cfg().urchinKey) changed |= ImGui::Checkbox("Monthly FKDR (MFKDR)", &Cfg().urchinMonthly);
        if (f.value == &Cfg().xadiaKey) changed |= ImGui::Checkbox("Verified reports only", &Cfg().xadiaVerifiedOnly);
        if (f.value == &Cfg().bordicKey)
            changed |= ImGui::Checkbox("Ping, and winstreak when a player hides it (no key needed)", &Cfg().bordicWinstreak);
        statusLine(f.label);
        ImGui::PopID();
    }

    if (changed) {
        SaveConfig();
        stats::providers::ApplyConfig();
    }
}

// AutoGG / AutoGL and auto requeue. Every option is off until you turn it on.
void DrawAutomation() {
    static char gg[101] = {}, gl[101] = {};
    static bool loaded = false;
    if (!loaded) {
        strncpy_s(gg, Cfg().ggText.c_str(), _TRUNCATE);
        strncpy_s(gl, Cfg().glText.c_str(), _TRUNCATE);
        loaded = true;
    }
    bool changed = false;
    ImGui::SeparatorText("Chat");
    changed |= ImGui::Checkbox("AutoGG at the end of each game", &Cfg().autoGG);
    ImGui::SetNextItemWidth(220);
    if (ImGui::InputText("##gg", gg, sizeof gg)) {
        Cfg().ggText = gg;
        changed = true;
    }
    changed |= ImGui::Checkbox("AutoGL when a game starts", &Cfg().autoGL);
    ImGui::SetNextItemWidth(220);
    if (ImGui::InputText("##gl", gl, sizeof gl)) {
        Cfg().glText = gl;
        changed = true;
    }
    ImGui::TextDisabled("Sent once per game, to all chat. Start with / to send a command instead.");

    ImGui::SeparatorText("Requeue");
    changed |= ImGui::Checkbox("Requeue into the same mode", &Cfg().autoRequeue);
    ImGui::BeginDisabled(!Cfg().autoRequeue);
    changed |= ImGui::Checkbox("As soon as I'm eliminated (otherwise when the game ends)", &Cfg().requeueOnElimination);
    ImGui::SetNextItemWidth(160);
    changed |= ImGui::SliderFloat("Delay", &Cfg().requeueDelay, 1.f, 15.f, "%.0f s", ImGuiSliderFlags_AlwaysClamp);
    ImGui::EndDisabled();
    ImGui::TextDisabled("Opening this menu cancels a pending requeue.");
    const std::string mode = autoplay::Mode();
    if (!game::ChatReadable())
        ImGui::TextDisabled("Needs game chat (see Debug): the mode comes from a hidden /locraw.");
    else
        ImGui::TextDisabled("Mode: %s", mode.empty() ? "not known yet (read when you join a game)" : autoplay::ModeName(mode).c_str());
    if (changed) SaveConfig();
}

// Theme preset, accent, colourblind-safe colours, and sharing a theme as JSON.
void DrawAppearance() {
    bool changed = false;
    ImGui::SeparatorText("Theme");
    for (const auto& p : Presets()) {
        if (ImGui::RadioButton(p.name, Cfg().theme == p.id && Cfg().themeColors.empty())) {
            Cfg().theme = p.id;
            Cfg().themeColors.clear();
            changed = true;
        }
        ImGui::SameLine();
        ImGui::TextDisabled("%s", p.about);
    }
    if (!Cfg().themeColors.empty()) ImGui::TextDisabled("Using an imported theme");

    ImGui::SeparatorText("Accent");
    ImVec4 accent = T().accent;
    if (ImGui::ColorEdit3("##accent", &accent.x, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel)) {
        Cfg().accent = (unsigned)std::lround(accent.x * 255) << 16 | (unsigned)std::lround(accent.y * 255) << 8 |
                       (unsigned)std::lround(accent.z * 255);
        changed = true;
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(Cfg().accent == 0);
    if (ImGui::Button("Use the theme's accent")) {
        Cfg().accent = 0;
        changed = true;
    }
    ImGui::EndDisabled();

    ImGui::SeparatorText("Colour vision");
    changed |= ImGui::Checkbox("Colourblind-safe stats colours", &Cfg().colorblind);
    ImGui::TextDisabled("Good and bad, and the FKDR scale, no longer rely on telling red from green");

    ImGui::SeparatorText("Share");
    static std::string message;
    if (ImGui::Button("Copy theme")) {
        ImGui::SetClipboardText(ExportTheme().c_str());
        message = "Copied as JSON";
    }
    ImGui::SameLine();
    if (ImGui::Button("Paste theme")) {
        const char* clip = ImGui::GetClipboardText();
        std::string error;
        message = ImportTheme(clip ? clip : "", error) ? "Theme applied" : error;
        if (message == "Theme applied") SaveConfig();
    }
    if (!message.empty()) {
        ImGui::SameLine();
        ImGui::TextDisabled("%s", message.c_str());
    }
    if (changed) {
        ReloadTheme();
        SaveConfig();
    }
}

// Saved HUD arrangements: built-in ones and your own.
void DrawProfiles() {
    static char name[41] = "";
    ImGui::SetNextItemWidth(180);
    if (ImGui::BeginCombo("##profiles", "Layout profile")) {
        for (const auto& n : hud::ProfileNames()) {
            if (ImGui::Selectable(n.c_str())) hud::ApplyProfile(n);
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(140);
    ImGui::InputTextWithHint("##profilename", "Name", name, sizeof name);
    ImGui::SameLine();
    ImGui::BeginDisabled(!name[0] || hud::IsBuiltInProfile(name));
    if (ImGui::Button("Save current")) hud::SaveProfile(name);
    ImGui::EndDisabled();
    for (const auto& n : hud::ProfileNames()) {
        if (hud::IsBuiltInProfile(n)) continue;
        ImGui::PushID(n.c_str());
        ImGui::TextDisabled("%s", n.c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton("Delete")) hud::DeleteProfile(n);
        ImGui::PopID();
    }
}

}  // namespace

void DrawMenu() {
    static char key[128] = {};
    static char logPath[512] = {};
    static bool loaded = false;
    if (!loaded) {
        strncpy_s(key, Cfg().hypixelApiKey.c_str(), _TRUNCATE);
        strncpy_s(logPath, Cfg().logPathOverride.c_str(), _TRUNCATE);
        loaded = true;
    }

    ImGui::SetNextWindowSize({620, 460}, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSizeConstraints({520, 360}, {FLT_MAX, FLT_MAX});
    ImGui::PushFont(Font().menu);
    struct PopMenuFont {
        ~PopMenuFont() {
            ImGui::PopFont();
        }
    } popFont;  // after End on every return path
    if (!ImGui::Begin("Gooseify")) {
        ImGui::End();
        return;
    }
    if (ImGui::BeginTabBar("tabs")) {
        if (ImGui::BeginTabItem("Overlay")) {
            if (ImGui::Checkbox("Show Bed Wars overlay", &Cfg().overlayVisible)) SaveConfig();
            ImGui::SetNextItemWidth(220);
            if (ImGui::Combo("Tab list", &Cfg().tabMode, "Game's own\0Game's own + stars and FKDR\0Gooseify\0")) SaveConfig();
            if (Cfg().tabMode == 2) {
                ImGui::SetNextItemWidth(220);
                if (ImGui::SliderFloat("Tab list size", &Cfg().tabScale, 0.6f, 2.0f, "%.1fx")) SaveConfig();
            }
            if (ImGui::Checkbox("FKDR tags in chat", &Cfg().chatTags)) SaveConfig();
            ImGui::SeparatorText("Player tables");
            ImGui::TextDisabled("Overlay columns: click to show or hide, drag to reorder");
            if (columns::Chooser("overlay", Cfg().overlayColumns, false)) SaveConfig();
            ImGui::TextDisabled("Tab list columns");
            if (columns::Chooser("tab", Cfg().tabColumns, true)) SaveConfig();
            ImGui::SetNextItemWidth(220);
            if (ImGui::Combo("Order", &Cfg().overlaySort, "By team\0By FKDR\0By stars\0Tagged players first\0")) SaveConfig();
            if (ImGui::Checkbox("Compact rows", &Cfg().compactRows)) SaveConfig();
            ImGui::SetNextItemWidth(300);
            if (ImGui::DragFloat4("FKDR colour steps", Cfg().fkdrSteps, 0.05f, 0, 100, "%.1f")) SaveConfig();
            ImGui::SetNextItemWidth(300);
            if (ImGui::DragFloat4("Star colour steps", Cfg().starSteps, 5, 0, 5000, "%.0f")) SaveConfig();
            if (ImGui::Checkbox("Session Stats", &Cfg().sessionHud)) SaveConfig();
            if (ImGui::Checkbox("Game HUD (generator timers, your potions)", &Cfg().gameHud)) SaveConfig();
            if (ImGui::Checkbox("Quests (in lobbies)", &Cfg().questsHud)) SaveConfig();
            ImGui::SetNextItemWidth(220);
            if (ImGui::SliderFloat("HUD size", &Cfg().hudScale, 0.5f, 1.6f, "%.2fx", ImGuiSliderFlags_AlwaysClamp)) SaveConfig();
            if (ImGui::Button(ICON_LAYOUT_TEMPLATE "  Edit HUD layout")) hud::SetEditing(true);
            ImGui::SameLine();
            ImGui::TextDisabled("Drag, snap, and size each HUD");
            DrawProfiles();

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
        if (ImGui::BeginTabItem("Notifications")) {
            bool changed = ImGui::Checkbox("Show notifications", &Cfg().notifications);
            ImGui::TextDisabled("Move them in the HUD editor (Overlay tab)");
            ImGui::SetNextItemWidth(160);
            changed |= ImGui::SliderFloat("Seconds on screen", &Cfg().notifySeconds, 2.f, 15.f, "%.0f", ImGuiSliderFlags_AlwaysClamp);
            ImGui::SeparatorText("Notify me about");
            for (int i = 0; i < (int)notify::Kind::Count; ++i)
                changed |= ImGui::Checkbox(notify::Name((notify::Kind)i), &Cfg().notifyKinds[i]);
            if (changed) SaveConfig();
            if (ImGui::Button("Show a test notification"))
                notify::Push(notify::Kind::Party, "Test notification", "This is where they show up.", T().accentRgb);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Automation")) {
            DrawAutomation();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Services")) {
            DrawServices();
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
                ImGui::TextColored(T().worse, "Delete all %zu encounters?", encounters::Count());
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
        if (ImGui::BeginTabItem("Appearance")) {
            DrawAppearance();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Debug")) {
            const auto& p = jvm::Probe();
            ImGui::Text("Gooseify:  %s", GOOSE_VERSION);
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
            {
                const auto& h = game::CurrentHud();
                ImGui::Text("Game HUD:  %s, %d entities, %d armor stands (%d named), gens %d diamond / %d emerald",
                            h.inGame ? "in game" : "not in game", h.entities, h.stands, h.named, h.diamond.count,
                            h.emerald.count);
            }
            ImGui::Text("FPS:       %.0f", ImGui::GetIO().Framerate);

            auto maps = game::Mappings();
            int ok = 0;
            for (const auto& m : maps) ok += m.ok;
            if (ImGui::CollapsingHeader(("Mappings " + std::to_string(ok) + "/" + std::to_string(maps.size())).c_str())) {
                for (const auto& m : maps)
                    ImGui::TextColored(m.ok ? T().good : T().bad, "%s %s",
                                       m.ok ? "ok  " : "MISS", m.label);
            }
            if (ImGui::Button("Test chat message")) game::PrintChat("Chat output works.");
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::End();
}

}  // namespace goose::ui
