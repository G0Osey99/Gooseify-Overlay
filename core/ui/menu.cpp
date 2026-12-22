// The menu (Right Shift by default): a sidebar of pages, settings search, and the pages themselves.
#include "ui/columns.h"
#include "ui/controls.h"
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
#include <string_view>
#include <unordered_set>
#include <utility>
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
#include "net/updates.h"
#include "notify.h"
#include <windows.h>
#include "stats/backup.h"
#include "stats/encounters.h"
#include "stats/hypixel.h"
#include "stats/notes.h"
#include "stats/providers.h"
#include "stats/quests.h"
#include "stats/session.h"
#include "util/perf.h"
#include "util/report.h"
#include "util/text.h"

namespace goose::ui {

namespace c = controls;

namespace {

enum class Page { Overlay, Huds, Alerts, Automation, Services, Notes, History, Appearance, About, Debug, Count };

struct PageInfo {
    const char* icon;
    const char* title;
    const char* group;  // where a new group starts in the sidebar, else null
};
const PageInfo kPages[] = {
    {ICON_TABLE_2, "Overlay", "Game"},
    {ICON_LAYOUT_DASHBOARD, "HUDs", nullptr},
    {ICON_BELL, "Alerts", nullptr},
    {ICON_REPEAT, "Automation", nullptr},
    {ICON_PLUG, "Services", "Data"},
    {ICON_USER, "Notes", nullptr},
    {ICON_HISTORY, "History", nullptr},
    {ICON_PALETTE, "Appearance", "Gooseify"},
    {ICON_INFO, "About", nullptr},
    {ICON_BUG, "Debug", nullptr},
};

// Text fields keep their own buffers; they're filled from the config the first time they're drawn.
template <size_t N>
struct Field {
    char buf[N] = {};
    bool loaded = false;
    char* Get(const std::string& from) {
        if (!loaded) {
            strncpy_s(buf, from.c_str(), _TRUNCATE);
            loaded = true;
        }
        return buf;
    }
};

Field<128> g_hypixelKey;
int g_keySavedFrame = -10;  // last frame the Overlay page showed how a key saved there did; -10: none was

// What was typed or pasted, tidied, in the field too.
template <size_t N>
std::string TakeKey(Field<N>& f) {
    const std::string key = text::Trim(f.buf);
    strncpy_s(f.buf, key.c_str(), _TRUNCATE);
    return key;
}

// ---- How the services are doing: an icon and colour for each, from its last answer ----

using stats::Health;

Health HypixelHealth() {
    Health h = stats::HypixelHealth();
    if (h.level == Health::Checking && session::Self().empty()) h.error = "Checked once Gooseify knows your name, in the game";
    return h;
}

// Your own stats are the test lookup, for Hypixel and through it for every other service.
void TestLookup() {
    const std::string self = session::Self();
    if (self.empty()) return;
    stats::Request(self);  // a no-op once cached
    static ULONGLONG retriedAt = 0;
    const ULONGLONG now = GetTickCount64();
    const auto state = stats::Snapshot({self})[0].state;
    if (stats::HypixelHealth().level != Health::Checking || (state != stats::State::Ok && state != stats::State::Nicked)) return;
    if (retriedAt && now - retriedAt < 30'000) return;
    retriedAt = now;
    stats::Retry(self);  // loaded from the disk or with another key: that says nothing about this one
}

const char* HealthIcon(Health::Level l) {
    switch (l) {
        case Health::Working: return ICON_CIRCLE_CHECK;
        case Health::Checking: return ICON_LOADER;
        case Health::Trouble: return ICON_TRIANGLE_ALERT;
        case Health::Refused: return ICON_CIRCLE_X;
        default: return nullptr;  // a ring, drawn
    }
}

ImVec4 HealthColor(Health::Level l) {
    return l == Health::Working ? T().good : l == Health::Trouble ? T().mild : l == Health::Refused ? T().bad : T().textDim;
}

std::string HealthText(const Health& h) {
    auto ago = [&] {
        if (h.answeredAgo < 5) return std::string("just now");
        if (h.answeredAgo < 60) return std::to_string(h.answeredAgo) + " s ago";
        if (h.answeredAgo < 3600) return std::to_string(h.answeredAgo / 60) + " min ago";
        return std::to_string(h.answeredAgo / 3600) + " h ago";
    };
    switch (h.level) {
        case Health::Working: return "Working. Last answer " + ago();
        case Health::Checking: return h.error.empty() ? "Checking" : h.error;
        case Health::Trouble:
            return "Trouble: " + h.error + ". It's tried again by itself" + (h.answeredAgo >= 0 ? ". Last worked " + ago() : "");
        case Health::Refused: return "Refused" + (h.error.empty() ? "" : ": " + h.error) + ". Paused for 10 minutes, or until you save a key here";
        default: return "Not set up";
    }
}

void DrawHealth(const Health& h, const std::string& which, const char* more = nullptr) {
    if (h.level == Health::Off) return;
    ImGui::PushStyleColor(ImGuiCol_Text, HealthColor(h.level));
    c::Note((std::string(HealthIcon(h.level)) + "  " + which + HealthText(h)).c_str());
    ImGui::PopStyleColor();
    if (more && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", more);
}

// Every service in one line, so a glance is enough.
void DrawHealthStrip(const std::vector<std::pair<const char*, Health>>& services) {
    if (!c::Block("Status", nullptr, "working service api")) return;
    const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x, icon = ImGui::GetFontSize();
    bool first = true;
    for (const auto& [name, h] : services) {
        const float width = icon + c::Px(6) + ImGui::CalcTextSize(name).x;
        if (!first) {
            ImGui::SameLine(0, c::Px(20));
            if (ImGui::GetCursorScreenPos().x + width > right) ImGui::NewLine();
        }
        first = false;
        ImGui::BeginGroup();
        if (const char* glyph = HealthIcon(h.level)) {
            ImGui::TextColored(HealthColor(h.level), "%s", glyph);
        } else {
            const ImVec2 p = ImGui::GetCursorScreenPos();
            ImGui::GetWindowDrawList()->AddCircle({p.x + icon * 0.5f, p.y + icon * 0.5f}, icon * 0.4f, ImGui::GetColorU32(T().textDim), 0, c::Px(1.5f));
            ImGui::Dummy({icon, icon});
        }
        ImGui::SameLine(0, c::Px(6));
        ImGui::TextColored(h.level == Health::Off ? T().textDim : T().text, "%s", name);
        ImGui::EndGroup();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s: %s", name, HealthText(h).c_str());
    }
    c::BlockEnd();
}

void DrawHypixelKey() {
    if (c::Input("Hypixel API key",
                 "Stats come from Hypixel's API. Get a key at developer.hypixel.net and paste it here. A development key stops working after a while; a personal one, which you apply for there, doesn't",
                 g_hypixelKey.Get(Cfg().hypixelApiKey), sizeof g_hypixelKey.buf, "Paste your key", true, "Save")) {
        Cfg().hypixelApiKey = TakeKey(g_hypixelKey);
        SaveConfig();
        stats::SetApiKey(Cfg().hypixelApiKey);
        g_keySavedFrame = ImGui::GetFrameCount();
    }
    if (c::Button("Where keys come from", "Sign in there with your Minecraft account", ICON_EXTERNAL_LINK "  Open page")) OpenPage(L"https://developer.hypixel.net/dashboard");
    if (c::Visible("Hypixel advises against giving keys to public mods")) {
        const char* icon = ICON_SHIELD_ALERT;
        c::RowStart("Hypixel advises against giving keys to public mods",
                    "Yours is stored encrypted on this PC and only ever sent to Hypixel. Without one you get no stats or tags; the rest still works",
                    ImGui::CalcTextSize(icon).x);
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(T().caution, "%s", icon);
        c::RowEnd();
    }
    if (Cfg().hypixelApiKey.empty()) return;
    TestLookup();
    DrawHealth(HypixelHealth(), "");
}

// Shown on the Overlay page until there's a working Hypixel key, the one step stats can't work without, and
// after saving one there until the page is left, so the result shows where the key was entered.
void DrawSetup() {
    const bool saved = ImGui::GetFrameCount() - g_keySavedFrame <= 1;
    if (stats::Key() == stats::KeyState::Ok && !saved) return;
    if (c::Searching()) return;
    c::Section("Get started");
    DrawHypixelKey();
    if (saved) g_keySavedFrame = ImGui::GetFrameCount();
}

// Settings or notes that couldn't be written, over whichever page is open.
void DrawSaveProblem() {
    const bool settings = SaveFailed();
    if (!settings && !notes::Unsaved()) return;
    ImGui::PushStyleColor(ImGuiCol_Text, T().bad);
    ImGui::TextWrapped(ICON_CIRCLE_X "  Your %s couldn't be saved. Something else may have the file open, or the disk is full. Nothing is lost while the game runs",
                       settings ? "settings" : "notes");
    ImGui::PopStyleColor();
    if (settings && ImGui::Button("Try again")) SaveConfig();
    ImGui::Dummy({0, c::Px(8)});
}

void DrawOverlayPage() {
    c::BeginPage(ICON_TABLE_2, "Overlay", "Everyone in your lobby with their stats, and the tab list");
    DrawSetup();
    bool changed = false;
    using stats::GameMode;
    c::Section("Player overlay");
    changed |= c::Switch("Show the overlay", "Fills in when a game starts, or when you type /who", &Cfg().overlayVisible);
    changed |= c::KeyBind("Overlay key", "Shows and hides the overlay in game. Backspace for no key", &Cfg().overlayKey, true);
    if (Cfg().overlayKey || c::Searching()) changed |= c::Switch("Only while held", "Otherwise each press shows or hides it", &Cfg().overlayHold);
    changed |= c::Switch("Hide during games", "It shows when the game starts, then gets out of the way", &Cfg().overlayAutoHide);
    if (Cfg().overlayAutoHide || c::Searching())
        changed |= c::Slider("Hide after", "The overlay key brings it back", &Cfg().overlayHideAfter, 5.f, 120.f, "%.0f s");
    const GameMode shown = columns::Shown().mode;
    changed |= c::Segmented("Order", "Teams together with their colour, or the biggest threat first", &Cfg().overlaySort,
                            {"Team", stats::RatioName(shown), shown == GameMode::Duels ? "Wins" : "Stars", "Tagged"});
    changed |= c::Switch("Lobby summary", "The lobby's averages, and how many players are tagged or nicked. You aren't counted", &Cfg().lobbySummary);
    changed |= c::Switch("Teams' beds", "In Bed Wars, whose bed still stands and how many are left without one, on the Teams line", &Cfg().teamBeds);
    changed |= c::Switch("Short overlay", "Only names with their tags, stars and the main ratio", &Cfg().overlayShort);
    changed |= c::Switch("Compact rows", "Tighter rows here and in the tab list", &Cfg().compactRows);
    int figures = Cfg().bedwarsModeStats;
    if (c::Segmented("Bed Wars stats", "Everything, or only the size you're playing: solo, doubles, 3s, 4s. Stars and monthly FKDR are always overall", &figures,
                     {"Overall", "This mode"})) {
        Cfg().bedwarsModeStats = figures == 1;
        changed = true;
    }

    c::Section("Chat");
    changed |= c::Switch("Stats in chat", "A coloured [FKDR] before each player's chat line, and your own note on them. KDR in SkyWars, WLR in Duels", &Cfg().chatTags);
    ImGui::BeginDisabled(!Cfg().chatTags);
    changed |= c::Switch("Hub chat too", "Looks up everyone who talks in a hub. That uses up your Hypixel requests, so your next lobby can load slower. Off: only players already looked up", &Cfg().chatTagsInHubs);
    ImGui::EndDisabled();

    changed |= c::Switch("When someone says your name", "Their stats in chat, at most once per person every 5 minutes. Not in pregame lobbies, where names are scrambled", &Cfg().mentionStats);
    changed |= c::Switch("Duel opponent", "Their stats and tags in chat when a 1v1 starts", &Cfg().duelCard);
    if (c::Visible("Look someone up", "Type /gs and a name in chat. Only you see the answer")) {
        c::RowStart("Look someone up", "Type /gs and a name in chat. Only you see the answer", 0);
        c::RowEnd();
    }

    c::Section("Tab list");
    int mode = 2 - Cfg().tabMode;
    if (c::Segmented("Tab list", "Gooseify's own list, the game's with stats added, or the game's unchanged", &mode,
                     {"Gooseify", "Game's + stats", "Game's own"})) {
        Cfg().tabMode = 2 - mode;
        changed = true;
    }
    if (Cfg().tabMode == 2 || c::Searching()) {
        changed |= c::Slider("Size", nullptr, &Cfg().tabScale, 0.6f, 2.0f, "%.1fx");
    }

    c::Section("Columns and colours");
    int edited = (int)shown;
    if (c::Segmented("Mode", "The overlay and tab list change with the game you're in. Each mode has its own columns", &edited,
                     {stats::Name(GameMode::Bedwars), stats::Name(GameMode::SkyWars), stats::Name(GameMode::Duels)}))
        columns::Show((GameMode)edited);
    if (c::Block("Overlay columns", "Click to show or hide, drag to reorder. Windows under 720p leave some totals out"))
        changed |= columns::Chooser("overlay", shown, false);
    if ((Cfg().tabMode == 2 || c::Searching()) && c::Block("Tab list columns", "The same for Gooseify's tab list"))
        changed |= columns::Chooser("tab", shown, true);
    // Where a figure changes colour. Each mode has its own, since what counts as good differs.
    auto steps = [&](const char* label, const char* desc, float (&v)[4], const ImVec4 (&ramp)[5], float speed, float most, const char* format) {
        if (!c::Block(label, desc)) return;
        ImGui::PushID(label);
        for (int i = 0; i < 4; ++i) {
            // Each in the colour it starts, e.g. "from 5.0" in yellow.
            if (i) ImGui::SameLine(0, c::Px(16));
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(ramp[i + 1], "from");
            ImGui::SameLine(0, c::Px(6));
            ImGui::SetNextItemWidth(c::Px(72));
            ImGui::PushID(i);
            ImGui::PushStyleColor(ImGuiCol_Text, ramp[i + 1]);
            if (ImGui::DragFloat("##step", &v[i], speed, i ? v[i - 1] : 0, i < 3 ? v[i + 1] : most, format, ImGuiSliderFlags_AlwaysClamp)) c::Touched();
            ImGui::PopStyleColor();
            ImGui::SetItemTooltip("Drag, or Ctrl+click to type");
            ImGui::PopID();
        }
        ImGui::PopID();
    };
    const bool all = c::Searching();  // a search finds every mode's
    if (all || shown == GameMode::Bedwars) {
        steps("FKDR steps", "Where FKDR changes colour, from grey to red", Cfg().fkdrSteps, T().fkdr, 0.05f, 100, "%.1f");
    }
    if (all || shown == GameMode::SkyWars) {
        steps("KDR steps", "Where KDR changes colour, from grey to red", Cfg().kdrSteps, T().fkdr, 0.05f, 100, "%.1f");
    }
    if (all || shown == GameMode::Duels) {
        steps("WLR steps", "Where WLR changes colour, from grey to red", Cfg().wlrSteps, T().fkdr, 0.05f, 100, "%.1f");
    }
    if (changed) SaveConfig();
    c::EndPage();
}

// Saved HUD arrangements: built-in ones and your own.
void DrawProfiles() {
    static char name[41] = "";
    static bool taken = false;
    if (c::Visible("Apply a profile", "Built in: Default, Minimal, Streaming")) {
        c::RowStart("Apply a profile", "Built in: Default, Minimal, Streaming", c::Px(200));
        ImGui::SetNextItemWidth(c::Px(200));
        if (ImGui::BeginCombo("##profiles", "Choose")) {
            for (const auto& n : hud::ProfileNames())
                if (ImGui::Selectable(n.c_str())) hud::ApplyProfile(n);
            ImGui::EndCombo();
        }
        c::RowEnd();
    }
    if (const std::string undo = hud::UndoText(); !undo.empty() && c::Button("Undo the last change", undo.c_str(), ICON_ROTATE_CCW "  Undo")) hud::Undo();
    if (c::Input("Save the current layout", "Positions, sizes and which HUDs are shown", name, sizeof name, "Name", false, "Save") && name[0]) {
        taken = hud::IsBuiltInProfile(name);
        if (!taken) {
            hud::SaveProfile(name);
            name[0] = 0;
        }
    }
    taken = taken && hud::IsBuiltInProfile(name);  // until another name is typed
    if (taken && !c::Searching()) c::Note("That's the name of a built-in profile. Pick another one");
    for (const auto& n : hud::ProfileNames()) {
        if (hud::IsBuiltInProfile(n)) continue;
        if (c::Button(n.c_str(), nullptr, ICON_TRASH_2 "  Delete", true)) hud::DeleteProfile(n);
    }
}

void DrawHudsPage() {
    c::BeginPage(ICON_LAYOUT_DASHBOARD, "HUDs", "Session stats, the game HUD and quests. With this menu open, a HUD with nothing to show yet shows sample data");
    bool changed = false;
    c::Section("Layout");
    if (c::Button("Edit HUD layout", "Drag each HUD where you want it, and set its own size and opacity. HUDs you haven't moved make way for each other",
                  ICON_LAYOUT_TEMPLATE "  Edit layout"))
        hud::SetEditing(true);
    changed |= c::Slider("HUD size", "All HUDs; each also has its own size in the editor. Text never goes under 12 pixels", &Cfg().hudScale, 0.5f, 1.6f, "%.2fx");
    changed |= c::Switch("Snap while dragging", "Hold Alt to place freely", &Cfg().snapHuds);

    c::Section("Shown");
    changed |= c::Switch("Session stats", "This session against your overall stats. While it's on, Gooseify asks Hypixel for your stats every 90 seconds", &Cfg().sessionHud);
    changed |= c::Switch("Game HUD", "Generator timers and your potion effects, in games", &Cfg().gameHud);
    if (Cfg().gameHud || c::Searching()) {
        changed |= c::Switch("Next event and game time", "On the Game HUD, in Bed Wars", &Cfg().gameEvents);
        changed |= c::Switch("Your kills, finals and beds", "This game's, from chat. On the Game HUD, in Bed Wars", &Cfg().gameCounts);
    }
    changed |= c::Switch("Quests", Cfg().sessionHud ? "Your Bed Wars quests, in lobbies" : "Your Bed Wars quests, in lobbies. Only works with Session stats on", &Cfg().questsHud);

    if (Cfg().sessionHud || c::Searching()) {
        c::Section("Session stats");
        if (c::Segmented("Compare with", "This month needs an Urchin key, and only has FKDR", &Cfg().sessionCompare, {"Overall", "This month"})) changed = true;
        static constexpr std::pair<const char*, const char*> kRows[] = {{"fkdr", "FKDR"}, {"wlr", "WLR"}, {"bblr", "BBLR"}, {"finals", "Finals"},
                                                                        {"wins", "Wins"}, {"beds", "Beds"}, {"time", "Average game time"}};
        if (c::Block("Figures", "In Bed Wars. Game time is also there for SkyWars and Duels")) {
            float x = 0;
            const float avail = ImGui::GetContentRegionAvail().x;
            for (const auto& [id, name] : kRows) {
                auto& rows = Cfg().sessionRows;
                bool on = std::find(rows.begin(), rows.end(), id) != rows.end();
                const float w = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x + ImGui::CalcTextSize(name).x + c::Px(16);
                if (x > 0 && x + w < avail) ImGui::SameLine(0, c::Px(16));
                else x = 0;
                x += w;
                if (ImGui::Checkbox(name, &on)) {
                    if (on) rows.push_back(id);
                    else std::erase(rows, id);
                    changed = true;
                }
            }
            c::BlockEnd();
        }
    }

    c::Section("Layout profiles");
    DrawProfiles();
    if (changed) SaveConfig();
    c::EndPage();
}

void DrawAlertsPage() {
    c::BeginPage(ICON_BELL, "Alerts", "Notifications in the corner of the screen. Move them in the HUD editor");
    bool changed = false;
    c::Section(nullptr);
    changed |= c::Switch("Show notifications", nullptr, &Cfg().notifications);
    changed |= c::Switch("Sound", "Windows' notification sound with each", &Cfg().notifySound);
    changed |= c::Slider("Seconds on screen", nullptr, &Cfg().notifySeconds, 2.f, 15.f, "%.0f s");
    ImGui::BeginDisabled(!Cfg().notifications);
    if (c::Button("Try it", "Shows a sample notification", "Show a test"))
        notify::PushAlways("Test notification", "This is where they show up", T().accentRgb);
    ImGui::EndDisabled();

    static const char* kAbout[] = {
        "A party joining your lobby",
        "A player with a warning tag from a service, or one you marked Avoid. Once per server",
        "Your bed destroyed, and every bed going at 30 minutes",
        "Your trap set off, or Mining Fatigue or Blindness from an enemy trap",
        "Speed, Strength, Jump Boost or Invisibility 5 seconds from running out",
        "Someone inviting you to their party, with their stats",
        "Another team's bed destroyed, and by whom",
        "5 arrows left or none, while you carry a bow. Magic Milk 5 seconds from wearing off",
    };
    c::Section("Notify me about");
    for (int i = 0; i < (int)notify::Kind::Count; ++i)
        changed |= c::Switch(notify::Name((notify::Kind)i), i < (int)std::size(kAbout) ? kAbout[i] : nullptr, &Cfg().notifyKinds[i]);

    c::Section("Party invites");
    changed |= c::Switch("Look up who invited you", "Their Bed Wars stats, tags and your note, in your chat. You still accept or ignore the invite yourself",
                         &Cfg().inviteStats);
    if (Cfg().inviteStats || c::Searching()) {
        changed |= c::Slider("Minimum FKDR", "No notification for anyone under it. 0 for no minimum", &Cfg().inviteMinFkdr, 0.f, 20.f, "%.1f");
        changed |= c::Slider("Minimum stars", "The same for stars. With both set, both count", &Cfg().inviteMinStars, 0.f, 1000.f, "%.0f");
    }
    if (changed) SaveConfig();
    c::EndPage();
}

// AutoGG / AutoGL and auto requeue. Every option is off until you turn it on.
void DrawAutomationPage() {
    static Field<101> gg, gl;
    c::BeginPage(ICON_REPEAT, "Automation", "Everything here is off until you turn it on");
    bool changed = false;
    c::Section("Chat");
    changed |= c::Switch("AutoGG", "Sent once at the end of each Bed Wars, SkyWars or Duels game", &Cfg().autoGG);
    if ((Cfg().autoGG || c::Searching()) && c::Input("Message##gg", "Start with / to send a command instead", gg.Get(Cfg().ggText), sizeof gg.buf)) {
        Cfg().ggText = gg.buf;
        c::Touched();
    }
    changed |= c::Switch("AutoGL", "Sent once when a Bed Wars, SkyWars or Duels game starts", &Cfg().autoGL);
    if ((Cfg().autoGL || c::Searching()) && c::Input("Message##gl", "Start with / to send a command instead", gl.Get(Cfg().glText), sizeof gl.buf)) {
        Cfg().glText = gl.buf;
        c::Touched();
    }

    c::Section("Requeue");
    const std::string mode = autoplay::Mode();
    const std::string modeText = !game::ChatReadable() ? "Needs game chat: the mode comes from a hidden /locraw"
                                 : mode.empty()        ? "Mode not known yet; it's read when you join a game"
                                                       : "Mode: " + autoplay::ModeName(mode);
    const std::string requeueText = "Bed Wars only. " + modeText;
    changed |= c::Switch("Requeue into the same mode", requeueText.c_str(), &Cfg().autoRequeue);
    if (Cfg().autoRequeue || c::Searching()) {
        changed |= c::Switch("As soon as I'm eliminated", "Otherwise when the game ends. In a party, this can pull the others out of a game they're still playing",
                             &Cfg().requeueOnElimination);
        changed |= c::Slider("Delay", "Opening this menu cancels a pending requeue", &Cfg().requeueDelay, 1.f, 15.f, "%.0f s");
    }
    if (changed) SaveConfig();
    c::EndPage();
}

// One key field per service. Keys are only applied on Save, so a half-typed key isn't sent anywhere.
void DrawServicesPage() {
    struct KeyField {
        const char* name;
        std::string* value;
        const char* where;
        Field<128> field;
    };
    static KeyField fields[] = {
        {"Urchin", &Cfg().urchinKey, "Tags and monthly stats. Key from Urchin's Discord bot"},
        {"Xadia", &Cfg().xadiaKey, "Tags. Key from Xadia's Discord bot: /key generate"},
        {"Watcher", &Cfg().watcherKey, "Tags. Key from Watcher's Discord bot: /apikey"},
        {"Bordic", &Cfg().bordicKey, "Cubelify tags. Key from Vega's Discord bot (optional)"},
    };
    c::BeginPage(ICON_PLUG, "Services", "Where stats and blacklist tags come from. Keys stay on this computer, encrypted");

    // A section's services: its tags, then its figures ("Urchin MFKDR").
    const auto statuses = stats::providers::Statuses();
    const Health hypixel = HypixelHealth();
    auto healthOf = [&](const stats::providers::Status& s) {
        Health h = s.health;
        if (h.level == Health::Checking && hypixel.level != Health::Working) h.error = "Checked once Hypixel works: players are found there first";
        return h;
    };
    auto belongs = [](const stats::providers::Status& s, const char* section) { return std::string_view(s.name).substr(0, strlen(section)) == section; };
    std::vector<std::pair<const char*, Health>> strip = {{"Hypixel", hypixel}};
    for (const auto& f : fields) {
        Health worst;
        for (const auto& s : statuses)
            if (const Health h = healthOf(s); belongs(s, f.name) && h.level > worst.level) worst = h;
        strip.emplace_back(f.name, worst);
    }
    c::Section(nullptr);
    DrawHealthStrip(strip);
    c::Section("Hypixel");
    DrawHypixelKey();

    bool changed = false;
    for (auto& f : fields) {
        c::Section(f.name);
        const std::string keyLabel = std::string("API key##") + f.name;  // unique per service
        if (c::Input(keyLabel.c_str(), f.where, f.field.Get(*f.value), sizeof f.field.buf, "Paste your key", true, "Save")) {
            *f.value = TakeKey(f.field);
            changed = true;
        }
        if (f.value == &Cfg().urchinKey) changed |= c::Switch("Monthly FKDR", "The MFKDR column", &Cfg().urchinMonthly);
        if (f.value == &Cfg().xadiaKey) changed |= c::Switch("Verified reports only", nullptr, &Cfg().xadiaVerifiedOnly);
        if (f.value == &Cfg().bordicKey)
            changed |= c::Switch("Ping and hidden winstreaks", "No key needed. Sends Bordic the UUID of every player Gooseify looks up", &Cfg().bordicWinstreak);
        bool tagsWork = false;
        for (const auto& s : statuses) {
            if (!belongs(s, f.name)) continue;
            // Two lines saying the same is one too many.
            const bool figures = strcmp(s.name, f.name) != 0;
            if (figures && s.health.level == Health::Working && tagsWork) continue;
            tagsWork |= !figures && s.health.level == Health::Working;
            const std::string counts = std::to_string(s.ok) + " looked up, " + std::to_string(s.failed) + " failed since the game started";
            DrawHealth(healthOf(s), figures ? std::string(s.name) + ": " : "", counts.c_str());
        }
    }
    if (changed) {
        SaveConfig();
        stats::providers::ApplyConfig();
    }
    c::EndPage();
}

// Notes and encounters in one file, to keep or take to another PC.
void DrawBackup() {
    static std::string message;
    static std::vector<std::string> files;
    static int lastFrame = -10;
    if (ImGui::GetFrameCount() > lastFrame + 1) {  // the page was opened
        message.clear();
        files = backup::List();
    }
    lastFrame = ImGui::GetFrameCount();
    c::Section("Backup");
    if (c::Button("Save a backup", message.empty() ? "Your notes and encounters in one file, on this computer. No keys or settings" : message.c_str(), ICON_DOWNLOAD "  Save")) {
        const std::string file = backup::Export();
        message = file.empty() ? "Couldn't save it. The disk may be full" : "Saved as " + file;
        files = backup::List();
    }
    if (c::Button("Backups folder", "To copy one to another PC, or put one here", ICON_EXTERNAL_LINK "  Open folder")) backup::OpenFolder();
    for (const auto& f : files)
        if (c::Button(f.c_str(), "Adds what's in it to what you have: the newer note stays, and no game counts twice", ICON_ROTATE_CCW "  Restore")) message = backup::Import(f);
    c::Section("Clear");
}

void DrawHistoryPage() {
    c::BeginPage(ICON_HISTORY, "History", "Players you've been in games with. Kept on this computer only");
    c::Section(nullptr);
    if (c::Block("Encounters", nullptr)) {
        static char filter[32] = "";
        ImGui::SetNextItemWidth(c::Px(220));
        ImGui::InputTextWithHint("##filter", ICON_SEARCH "  Find a player", filter, sizeof filter);
        ImGui::SameLine();
        ImGui::TextColored(T().textDim, "%zu players", encounters::Count());
        // Copying and sorting every encounter is too much for every frame: refresh when the search or
        // the count changes, or every couple of seconds.
        static std::vector<encounters::Entry> list;
        static std::string lastFilter = "\x01";
        static size_t lastCount = 0;
        static double lastTime = -10;
        const size_t count = encounters::Count();
        if (lastFilter != filter || lastCount != count || ImGui::GetTime() - lastTime > 2) {
            list = encounters::Recent(filter, 300);
            lastFilter = filter;
            lastCount = count;
            lastTime = ImGui::GetTime();
        }
        if (list.empty()) ImGui::TextColored(T().textDim, "%s", filter[0] ? "No players match" : "Nobody yet. Players are added when a game starts");
        if (!list.empty() && ImGui::BeginTable("enc", 5,
                                               ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingStretchProp,
                                               {0, c::Px(280)})) {
            ImGui::TableSetupScrollFreeze(0, 1);
            for (const char* h : {"Player", "Games", "Last game", "Last seen", "First seen"}) ImGui::TableSetupColumn(h);
            HeadersRow();
            for (const auto& e : list) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(e.name.c_str());
                ImGui::TableNextColumn();
                ImGui::Text("%d", e.games);
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(stats::Name(e.mode));
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(Ago(e.last).c_str());
                ImGui::TableNextColumn();
                ImGui::TextColored(T().textDim, "%s", Ago(e.first).c_str());
            }
            ImGui::EndTable();
        }
    }
    DrawBackup();
    // Armed for a few seconds, and only while the page stays open.
    static double armed = -10;
    static int lastFrame = -10;
    if (ImGui::GetFrameCount() > lastFrame + 1) armed = -10;
    lastFrame = ImGui::GetFrameCount();
    const bool confirm = ImGui::GetTime() - armed < 5;
    if (c::Button("Clear history", confirm ? "Press again to delete every encounter" : "Deletes every encounter",
                  confirm ? "Delete all" : ICON_TRASH_2 "  Clear", true)) {
        if (confirm) encounters::Clear();
        armed = confirm ? -10 : ImGui::GetTime();
    }
    c::EndPage();
}

// Theme preset, accent, colourblind-safe colours, motion, and sharing a theme as JSON.
void DrawAppearancePage() {
    c::BeginPage(ICON_PALETTE, "Appearance", nullptr);
    bool changed = false;
    c::Section("Theme");
    const auto& presets = Presets();
    int current = 0;
    for (size_t i = 0; i < presets.size(); ++i)
        if (Cfg().theme == presets[i].id) current = (int)i;
    int pick = Cfg().themeColors.empty() ? current : -1;  // none selected while an imported theme is in use
    std::string about = presets[current].about;
    if (!Cfg().themeColors.empty()) about = "Using an imported theme. Pick a preset to go back";
    if (c::Segmented("Preset", about.c_str(), &pick, {presets[0].name, presets[1].name, presets[2].name})) {
        Cfg().theme = presets[pick].id;
        Cfg().themeColors.clear();
        changed = true;
    }
    changed |= c::Swatches("Accent", "Marks what's selected or on", &Cfg().accent,
                           {0x6CB4FF, 0x5EEAD4, 0xA594F9, 0xF472B6, 0xFFAA00, 0xE8E8E8, 0x55FFFF}, PresetAccent());
    changed |= c::Switch("Colourblind-safe colours", "Good and bad, and the FKDR scale, no longer rely on telling red from green",
                         &Cfg().colorblind);

    c::Section("Menu");
    if (c::Slider("Menu size", "Only this menu, not Minecraft's GUI scale. HUDs have their own size", &Cfg().menuScale, 0.75f, 1.5f,
                  "%.2fx"))
        SaveConfig();

    c::Section("Motion");
    if (c::Switch("Reduce motion", "No slides, fades or easing", &Cfg().reduceMotion)) SaveConfig();

    c::Section("Share");
    static std::string message;
    if (c::Button("Copy theme", message.empty() ? "As JSON, to paste into Discord or a file" : message.c_str(), ICON_COPY "  Copy")) {
        ImGui::SetClipboardText(ExportTheme().c_str());
        message = "Copied";
    }
    if (c::Button("Paste theme", "From JSON someone shared", ICON_DOWNLOAD "  Paste")) {
        const char* clip = ImGui::GetClipboardText();
        std::string error;
        message = ImportTheme(clip ? clip : "", error) ? "Theme applied" : error;
        if (message == "Theme applied") SaveConfig();
    }
    if (changed) {
        ReloadTheme();
        SaveConfig();
    }
    c::EndPage();
}

void DrawAboutPage() {
    static Field<512> logPath;
    c::BeginPage(ICON_INFO, "About", nullptr);
    c::Section(nullptr);
    if (c::Visible("Gooseify", nullptr)) {
        const float w = ImGui::CalcTextSize(GOOSE_VERSION).x;
        c::RowStart("Gooseify", "Stats, HUDs and alerts for Hypixel Bed Wars, SkyWars and Duels on 1.8.9. Not affiliated with or endorsed by Hypixel", w);
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(T().textSoft, "%s", GOOSE_VERSION);
        c::RowEnd();
    }
    if (const std::string newer = updates::Found(); Cfg().updateCheck && !newer.empty() &&
        c::Button((newer + " is out").c_str(), "Close the game, then unzip it over the old one", ICON_EXTERNAL_LINK "  Get it")) OpenPage(updates::kReleasesPage);
    if (c::Switch("Check for updates", "Asks GitHub once per game. Nothing about you is sent", &Cfg().updateCheck)) {
        SaveConfig();
        if (Cfg().updateCheck) updates::Start();
    }
    if (c::KeyBind("Menu key", "Opens and closes this menu", &Cfg().menuKey)) SaveConfig();

    c::Section("Something wrong?");
    static int copiedFrame = -10;  // says so until the page is left
    const bool copied = ImGui::GetFrameCount() - copiedFrame <= 1;
    if (c::Button("Crash report", copied ? "Copied. Paste it into an issue on GitHub"
                                         : "Your version and the last errors, without your keys, ready to paste. Nothing is uploaded",
                  ICON_COPY "  Copy")) {
        ImGui::SetClipboardText(report::Collect().c_str());
        copiedFrame = ImGui::GetFrameCount();
    } else if (copied) {
        copiedFrame = ImGui::GetFrameCount();
    }

    c::Section("Game");
    if (c::Input("latest.log", "Where chat is read from when the game's own chat can't be. Leave empty to find it",
                 logPath.Get(Cfg().logPathOverride), sizeof logPath.buf, "Found automatically", false, "Use")) {
        Cfg().logPathOverride = logPath.buf;
        SaveConfig();
        logwatch::SetPathOverride(logPath.buf);
    }
    if (c::Button("Stats cache", "Looks everyone up again", ICON_REFRESH_CW "  Clear")) stats::ClearCache();
    if (c::Switch("Developer tools", "Adds the Debug page", &Cfg().developer)) SaveConfig();
    if (c::Button("Unload Gooseify", "Until you inject it again", ICON_LOG_OUT "  Unload", true)) RequestUnload();

    c::Section("Credits");
    if (c::Block("Fonts and icons", nullptr)) {
        ImGui::PushStyleColor(ImGuiCol_Text, T().textSoft);
        ImGui::TextWrapped("Inter (SIL Open Font License) and Lucide icons (ISC License). Their licences ship with Gooseify");
        ImGui::PopStyleColor();
    }
    c::EndPage();
}

void DrawDebugPage() {
    c::BeginPage(ICON_BUG, "Debug", "What Gooseify sees of the game");
    c::Section(nullptr);
    if (c::Block("State", nullptr)) {
        const auto& p = jvm::Probe();
        auto line = [](const char* k, const std::string& v) {
            ImGui::TextColored(T().textDim, "%s", k);
            ImGui::SameLine(c::Px(110));
            ImGui::TextWrapped("%s", v.c_str());
        };
        line("JavaVM", p.vmFound ? "found" : "not found");
        line("Launcher", jvm::Name(p.launcher));
        line("Naming", jvm::Name(p.naming));
        line("Probe", p.detail);
        const std::string log = logwatch::ActivePath();
        line("Log", log.empty() ? "(none found)" : log);
        const std::string srv = chat::Server();
        line("Server", srv.empty() ? "(unknown)" : srv);
        line("Place", std::string(chat::Name(chat::CurrentPlace())) + " (game key " + chat::CurrentGameKey() + ")");
        line("Lobby", std::to_string(chat::Players().size()) + " players, " + std::to_string(chat::Parties().size()) + " parties");
        line("Chat from", chat::Name(chat::CurrentSource()));
        line("Game FBO", std::to_string(game::GameFramebuffer()));
        const auto& h = game::CurrentHud();
        char hud[200];
        snprintf(hud, sizeof hud, "%s, %d entities, %d armor stands (%d named), gens %d diamond / %d emerald",
                 h.inGame ? "in game" : "not in game", h.entities, h.stands, h.named, h.diamond.count, h.emerald.count);
        line("Game HUD", hud);
        char fps[16];
        snprintf(fps, sizeof fps, "%.0f", ImGui::GetIO().Framerate);
        line("FPS", fps);
        line("Last minute", perf::Summary());
    }
    auto maps = game::Mappings();
    int ok = 0;
    for (const auto& m : maps) ok += m.ok;
    const std::string title = "Mappings " + std::to_string(ok) + "/" + std::to_string(maps.size());
    if (c::Block(title.c_str(), nullptr) && ImGui::TreeNode("##maps", "Show all")) {
        for (const auto& m : maps) ImGui::TextColored(m.ok ? T().good : T().bad, "%s %s", m.ok ? "ok  " : "MISS", m.label);
        ImGui::TreePop();
    }
    if (c::Switch("Frame test", "Next time it loads: times frames before, with and after Gooseify, for the log. Loading and unloading take about 15 s longer", &Cfg().frameTest))
        SaveConfig();
    if (c::Button("Chat output", "Prints a line in game chat", "Test")) game::PrintChat("Chat output works.");
    c::EndPage();
}

void DrawPage(Page p) {
    switch (p) {
        case Page::Overlay: DrawOverlayPage(); break;
        case Page::Huds: DrawHudsPage(); break;
        case Page::Alerts: DrawAlertsPage(); break;
        case Page::Automation: DrawAutomationPage(); break;
        case Page::Services: DrawServicesPage(); break;
        case Page::Notes: DrawNotesPage(); break;
        case Page::History: DrawHistoryPage(); break;
        case Page::Appearance: DrawAppearancePage(); break;
        case Page::About: DrawAboutPage(); break;
        case Page::Debug: DrawDebugPage(); break;
        default: break;
    }
}

ImVec4 Mix(const ImVec4& a, const ImVec4& b, float t) {
    return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t};
}

// A sidebar item: icon and label, a surface step when selected, an eased highlight on hover.
bool NavItem(const char* icon, const char* label, bool active) {
    const float h = c::Px(32);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x;
    const bool clicked = ImGui::InvisibleButton(label, {w, h}, ImGuiButtonFlags_EnableNav);  // invisible buttons skip Tab unless asked
    ImGui::RenderNavCursor({ImGui::GetItemRectMin(), ImGui::GetItemRectMax()}, ImGui::GetItemID());
    const bool hovered = ImGui::IsItemHovered();
    const float t = c::EaseOut(c::Approach(ImGui::GetID("##hover"), hovered || active ? 1.f : 0.f, 0.12f));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float r = T().rounding * Font().uiScale;
    if (active) {
        dl->AddRectFilled(p, {p.x + w, p.y + h}, ImGui::GetColorU32(T().raised), r);
        dl->AddRect(p, {p.x + w, p.y + h}, ImGui::GetColorU32(T().hairline), r);
    } else if (t > 0) {
        ImVec4 bg = T().raised;
        bg.w *= t * 0.6f;
        dl->AddRectFilled(p, {p.x + w, p.y + h}, ImGui::GetColorU32(bg), r);
    }
    const float pad = c::Px(10);
    const float ty = p.y + (h - ImGui::GetFontSize()) * 0.5f;
    dl->AddText({p.x + pad, ty}, ImGui::GetColorU32(active ? T().accent : Mix(T().textDim, T().textSoft, t)), icon);
    dl->AddText({p.x + pad + c::Px(26), ty}, ImGui::GetColorU32(active ? T().text : Mix(T().textSoft, T().text, t)), label);
    return clicked;
}

}  // namespace

namespace {
Page page = Page::Overlay;
char search[64] = "";
}  // namespace

bool MenuSearching() { return search[0] != 0; }
void ClearMenuSearch() { search[0] = 0; }

void ShowMenuPage(const char* title, const char* query) {
    for (int i = 0; i < (int)Page::Count; ++i)
        if (strcmp(kPages[i].title, title) == 0) page = (Page)i;
    strncpy_s(search, query ? query : "", _TRUNCATE);
}

void DrawMenu() {
    static ImVec2 pos{-1, -1};
    static ImVec2 lastSize{0, 0};
    static int lastFrame = -10;
    const int frame = ImGui::GetFrameCount();
    const bool opened = frame > lastFrame + 1;  // not drawn last frame: the menu just opened
    lastFrame = frame;
    if (page == Page::Debug && !Cfg().developer) page = Page::About;

    const ImGuiIO& io = ImGui::GetIO();
    const ImVec2 size{c::Px(880), c::Px(600)};
    if (pos.x < 0) {  // first time: centred
        pos = {std::round((io.DisplaySize.x - size.x) * 0.5f), std::round((io.DisplaySize.y - size.y) * 0.5f)};
    } else if (lastSize.x > 0 && (lastSize.x != size.x || lastSize.y != size.y)) {
        // A new size (Menu size, or the window changed): grow or shrink around the menu's centre.
        pos.x = std::round(pos.x + (lastSize.x - size.x) * 0.5f);
        pos.y = std::round(pos.y + (lastSize.y - size.y) * 0.5f);
    }
    lastSize = size;
    // Always wholly on screen, so it can't be dragged or grown out of reach.
    pos.x = std::clamp(pos.x, 0.f, (std::max)(0.f, io.DisplaySize.x - size.x));
    pos.y = std::clamp(pos.y, 0.f, (std::max)(0.f, io.DisplaySize.y - size.y));
    // Opening: a short fade and rise.
    ImGuiStorage* st = ImGui::GetStateStorage();
    const ImGuiID openId = ImHashStr("gooseify_menu_open");
    if (opened) st->SetFloat(openId, 0);
    const float open = c::EaseOut(c::Approach(openId, 1, 0.18f));
    ImGui::SetNextWindowPos({pos.x, pos.y + (1 - open) * c::Px(8)}, ImGuiCond_Always);
    ImGui::SetNextWindowSize(size, ImGuiCond_Always);
    if (opened) ImGui::SetNextWindowFocus();  // so the keyboard works in it straight away

    ImGui::PushFont(Font().menu);
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 0.0f + open);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1);
    ImGui::PushStyleColor(ImGuiCol_Border, T().hairline);
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                   ImGuiWindowFlags_NoScrollWithMouse;
    const bool visible = ImGui::Begin("##gooseify_menu", nullptr, flags);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
    if (visible) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 wp = ImGui::GetWindowPos();
        const float navW = c::Px(220);
        dl->AddRectFilled(wp, {wp.x + navW, wp.y + size.y}, ImGui::GetColorU32(T().sidebar), T().windowRounding * Font().uiScale,
                          ImDrawFlags_RoundCornersLeft);
        dl->AddLine({wp.x + navW, wp.y}, {wp.x + navW, wp.y + size.y}, ImGui::GetColorU32(T().hairline));

        // Sidebar.
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {c::Px(12), c::Px(16)});
        ImGui::PushStyleColor(ImGuiCol_ChildBg, T().none);
        // NavFlattened: Tab and the arrows move between controls across the sidebar, the page and its cards.
        ImGui::BeginChild("nav", {navW, 0}, ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_NoScrollbar);
        {
            // The mark and wordmark, centred in a header band and lined up with the nav icons below;
            // dragging the band moves the menu.
            const ImVec2 cp = ImGui::GetCursorScreenPos();
            const float bandTop = wp.y, bandH = c::Px(64);
            ImGui::PushFont(Font().menuBrand);
            const float fs = ImGui::GetFontSize();
            const float x = cp.x + c::Px(10);  // the nav items' icon column
            const float y = std::round(bandTop + (bandH - fs) * 0.5f);
            ImDrawList* nav = ImGui::GetWindowDrawList();
            nav->AddText({x, y}, ImGui::GetColorU32(T().text), ICON_BIRD);
            const float markW = ImGui::CalcTextSize(ICON_BIRD).x;
            nav->AddText({x + markW + c::Px(10), y}, ImGui::GetColorU32(T().text), "Gooseify");
            ImGui::PopFont();
            ImGui::SetCursorScreenPos({cp.x, bandTop});
            ImGui::InvisibleButton("##drag", {ImGui::GetContentRegionAvail().x, bandH});
            if (ImGui::IsItemActive() && ImGui::IsMouseDragging(0, 0)) {
                pos.x += io.MouseDelta.x;
                pos.y += io.MouseDelta.y;
            }
            ImGui::SetCursorScreenPos({cp.x, bandTop + bandH});

            ImGui::SetNextItemWidth(-FLT_MIN);
            ImGui::PushStyleColor(ImGuiCol_FrameBg, T().card);
            ImGui::InputTextWithHint("##search", ICON_SEARCH "  Search settings", search, sizeof search);
            ImGui::PopStyleColor();
            const bool searching = search[0] != 0;

            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {c::Px(8), c::Px(2)});
            for (int i = 0; i < (int)Page::Count; ++i) {
                if ((Page)i == Page::Debug && !Cfg().developer) continue;
                const PageInfo& info = kPages[i];
                if (info.group) {
                    ImGui::Dummy({0, c::Px(12)});
                    ImGui::PushFont(Font().menuSmall);
                    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + c::Px(10));
                    ImGui::TextColored(T().textDim, "%s", info.group);
                    ImGui::PopFont();
                    ImGui::Dummy({0, c::Px(2)});
                }
                ImGui::PushID(i);
                if (NavItem(info.icon, info.title, !searching && page == (Page)i)) {
                    page = (Page)i;
                    search[0] = 0;
                }
                ImGui::PopID();
            }
            ImGui::PopStyleVar();

            // Bottom: a newer version, and how to close.
            const float lineH = ImGui::GetFontSize() + c::Px(4);
            bool room = true;
            if (Cfg().updateCheck && !updates::Found().empty()) {
                // Under the pages. When they leave no room for both, it takes the place of the line below.
                const float y = (std::max)(ImGui::GetCursorPosY(), ImGui::GetWindowHeight() - lineH - c::Px(16 + 12 + 32));
                room = y + c::Px(32) <= ImGui::GetWindowHeight() - lineH - c::Px(16);
                ImGui::SetCursorPosY(y);
                if (NavItem(ICON_DOWNLOAD, "Update available", false)) {
                    page = Page::About;
                    search[0] = 0;
                }
            }
            if (room) {
                ImGui::SetCursorPosY(ImGui::GetWindowHeight() - lineH - c::Px(16));
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + c::Px(10));
                const float keyY = ImGui::GetCursorPosY();
                ImGui::SetCursorPosY(keyY + c::Px(2));  // level with the text in the keycap
                ImGui::PushFont(Font().menuSmall);
                ImGui::TextColored(T().textDim, "Close");
                ImGui::PopFont();
                ImGui::SameLine(0, c::Px(8));
                ImGui::SetCursorPosY(keyY);
                c::Keycap(c::KeyName(Cfg().menuKey).c_str());
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();

        // The page, or every page's matches while searching.
        ImGui::SameLine(0, 0);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {c::Px(28), c::Px(24)});
        ImGui::BeginChild("page", {0, 0}, ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_NavFlattened);
        c::SetSearch(search);
        DrawSaveProblem();
        if (c::Searching()) {
            for (int i = 0; i < (int)Page::Count; ++i)
                if ((Page)i != Page::Debug || Cfg().developer) DrawPage((Page)i);
            if (c::Shown() == 0) ImGui::TextColored(T().textDim, "No settings match \"%s\"", search);
        } else {
            DrawPage(page);
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
    }
    ImGui::End();
    ImGui::PopStyleVar();  // alpha
    ImGui::PopFont();
}

}  // namespace goose::ui
