#include "view.h"

#include <algorithm>
#include <cmath>

#include "imgui.h"
#include "ui/controls.h"
#include "ui/icons.h"
#include "ui/theme.h"
#include "ui/ui.h"
#include "version.h"

namespace launcher {

namespace c = goose::ui::controls;
using goose::ui::Font;
using goose::ui::T;

namespace {
float ButtonWidth(const char* label) { return ImGui::CalcTextSize(label).x + ImGui::GetStyle().FramePadding.x * 2; }

bool MainButton(const char* label) {
    ImGui::PushStyleColor(ImGuiCol_Text, T().onAccent);
    ImGui::PushStyleColor(ImGuiCol_Button, T().accent);
    const ImVec4 a = T().accent;
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, {a.x + (1 - a.x) * 0.15f, a.y + (1 - a.y) * 0.15f, a.z + (1 - a.z) * 0.15f, 1});
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, {a.x * 0.85f, a.y * 0.85f, a.z * 0.85f, 1});
    const bool pressed = ImGui::Button(label);
    ImGui::PopStyleColor(4);
    return pressed;
}

void Status(const ImVec4& color, const char* text) {
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(color, "%s", text);
}

void DrawGame(const Game& g, const Settings& s, Clicked& out) {
    std::string about;
    const char* status = nullptr;
    const char* button = nullptr;
    ImVec4 color = T().textDim;
    switch (g.state) {
        case State::Ready:
            about = !s.autoInject || g.knownVersion ? "Ready" : "Its title doesn't say 1.8.9, so it's left for you to start";
            button = "Inject";
            break;
        case State::Injecting:
            about = "This can take a moment while the game starts";
            status = ICON_LOADER "  Injecting";
            break;
        case State::Loaded:
            about = "Press Right Shift in the game, or your own menu key";
            status = ICON_CIRCLE_CHECK "  Loaded";
            color = T().good;
            button = "Unload";
            break;
        case State::Unloading:
            about = g.detail.empty() ? "Gooseify is leaving the game" : g.detail;
            status = ICON_LOADER "  Unloading";
            break;
        case State::WrongVersion:
            about = "This is Minecraft " + g.detail + ". Gooseify only works in 1.8.9";
            status = ICON_CIRCLE_X "  Not supported";
            break;
        case State::Java32:
            about = "It runs on 32-bit Java. Gooseify needs 64-bit Java";
            status = ICON_CIRCLE_X "  Not supported";
            break;
        case State::NeedsAdmin:
            about = "It runs as administrator, so Gooseify has to as well";
            button = "Restart as administrator";
            break;
        case State::Failed:
            about = g.detail;
            button = "Try again";
            break;
    }
    const float gap = c::Px(12);
    const float width = (status ? ImGui::CalcTextSize(status).x : 0) + (button ? ButtonWidth(button) : 0) + (status && button ? gap : 0);
    const std::string label = g.title + "##" + std::to_string(g.pid);
    if (!c::Visible(label.c_str())) return;
    c::RowStart(label.c_str(), about.c_str(), width);
    ImGui::PushID((int)g.pid);
    if (status) Status(color, status);
    if (status && button) ImGui::SameLine(0, gap);
    if (button) {
        const bool main = g.state == State::Ready || g.state == State::Failed;
        if (main ? MainButton(button) : ImGui::Button(button)) {
            if (main) out.inject = g.pid;
            else if (g.state == State::Loaded) out.unload = g.pid;
            else out.restartAsAdmin = true;
        }
    }
    ImGui::PopID();
    c::RowEnd();
}

void Header() {
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x;
    ImGui::PushFont(Font().menuBrand);
    const float h = ImGui::GetFontSize();
    ImGui::TextUnformatted(ICON_BIRD);
    ImGui::SameLine(0, c::Px(10));
    ImGui::TextUnformatted("Gooseify");
    ImGui::PopFont();
    ImGui::PushFont(Font().menuSmall);
    const ImVec2 ts = ImGui::CalcTextSize(GOOSE_VERSION);
    ImGui::GetWindowDrawList()->AddText({std::floor(p.x + w - ts.x), std::floor(p.y + (h - ts.y) * 0.5f)}, ImGui::GetColorU32(T().textDim), GOOSE_VERSION);
    ImGui::PopFont();
    ImGui::Dummy({0, c::Px(8)});
}
}  // namespace

void InitFonts(float scale) {
    // The menu's fonts are sized for a window's height. This window is small whatever the screen, so ask for
    // the height that gives this scale.
    ImGui::GetIO().DisplaySize = {1920 * scale, 1080 * scale};
    goose::ui::InitFonts((int)std::lround(1080 * scale), true);
    goose::ui::ApplyTheme(Font().uiScale);
}

Clicked Draw(View& v) {
    Clicked out;
    const ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos({0, 0});
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGui::PushFont(Font().menu);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {c::Px(24), c::Px(20)});
    ImGui::Begin("##launcher", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
    ImGui::PopStyleVar(3);
    Header();

    const float foot = c::Px(20);
    ImGui::BeginChild("page", {0, -foot}, ImGuiChildFlags_NavFlattened);
    c::SetSearch("");
    c::BeginPage(nullptr, "Games", v.settings.autoInject ? "Gooseify loads by itself when Minecraft 1.8.9 opens" : "Open Minecraft 1.8.9, then inject Gooseify into it");

    if (v.dllMissing || !v.update.empty()) {
        c::Section(nullptr);
        if (v.dllMissing && c::Visible("gooseify.dll is missing")) {
            const char* status = ICON_TRIANGLE_ALERT;
            c::RowStart("gooseify.dll is missing", "It belongs next to Gooseify.exe. Unzip everything again; if it goes missing again, your virus scanner is taking it",
                        ImGui::CalcTextSize(status).x);
            Status(T().bad, status);
            c::RowEnd();
        }
        if (!v.update.empty() && c::Button((v.update + " is out").c_str(), "Close the game and quit Gooseify, then unzip it over the old one", ICON_EXTERNAL_LINK "  Get it")) out.openReleases = true;
    }

    c::Section(v.dllMissing || !v.update.empty() ? "Open now" : nullptr);  // titled so it isn't taken for the card above
    if (v.games.empty() && c::Visible("No game open")) {
        c::RowStart("No game open", "Minecraft shows up here once its window is open", 0);
        ImGui::Dummy({0, 0});
        c::RowEnd();
    }
    for (const Game& g : v.games) DrawGame(g, v.settings, out);

    c::Section("Launcher");
    out.settings |= c::Switch("Auto-inject", "Into every Minecraft 1.8.9 that opens while this is running, once per game", &v.settings.autoInject);
    if (v.settings.autoInject) out.settings |= c::Slider("Wait first", "Raise it if the game crashes while it starts", &v.settings.autoDelay, 0, 30, "%.0f s");
    v.settings.autoDelay = std::round(v.settings.autoDelay);
    out.settings |= c::Switch("Keep running when closed", "The icon by the clock opens this window again", &v.settings.keepRunning);
    out.startWithWindows |= c::Switch("Start with Windows", "Opens as the icon by the clock", &v.startWithWindows);
    out.settings |= c::Switch("Check for updates", "Asks GitHub when this opens. Nothing about you is sent", &v.settings.updateCheck);

    c::Section("Something wrong?");
    if (c::Button("Crash report", v.reportCopied ? "Copied. Paste it into an issue on GitHub" : "Your version and the last errors, without your keys, ready to paste. Nothing is uploaded",
                  ICON_COPY "  Copy")) out.copyReport = true;
    if (c::Button("Log", "What Gooseify wrote down while it ran", "Open folder")) out.openLogs = true;

    if (!v.activity.empty()) {
        c::Section("Activity");
        if (c::Block("Since this opened")) {
            for (const auto& line : v.activity) c::Note(line.c_str());
            c::BlockEnd();
        }
    }
    c::EndPage();
    ImGui::EndChild();

    ImGui::SetCursorPosY(ImGui::GetWindowHeight() - c::Px(14) - ImGui::GetFontSize());
    ImGui::PushFont(Font().menuSmall);
    ImGui::TextColored(T().textDim, "Not affiliated with or endorsed by Hypixel or Mojang");
    ImGui::PopFont();
    ImGui::End();
    ImGui::PopFont();
    return out;
}

}  // namespace launcher
