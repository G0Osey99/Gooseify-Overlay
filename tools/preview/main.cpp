// Draws Gooseify's screens with sample data into PNG files, without the game or a GPU: ImGui's draw
// lists are rasterised in software over a made-up game backdrop. For checking the look on any OS.
//   gooseify_preview <out dir> [width height]
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

#include "config.h"
#include "game/chat.h"
#include "imgui.h"
#include "imgui_internal.h"
#include "stats/hypixel.h"
#include "ui/hud.h"
#include "ui/screens.h"
#include "ui/theme.h"
#include "ui/ui.h"
#include "launcher/view.h"

extern unsigned long long g_previewNow;
extern int g_previewExtra;
extern std::string g_previewUpdate;
namespace goose {
extern bool g_saveFailed;
}
extern goose::chat::Place g_previewPlace;
namespace goose::stats {
extern KeyState g_previewKey;
extern bool g_previewLoaded;
}
namespace goose::chat {
extern stats::GameMode g_mode;
extern int g_duel;
}

namespace {

struct Image {
    int w = 0, h = 0;
    std::vector<float> px;  // RGB, linear 0..1 (blending in sRGB space, as OpenGL2 does)
    float* at(int x, int y) { return &px[(size_t)(y * w + x) * 3]; }
};

// A blocky daylight scene, bright and busy, so legibility over the game can be judged.
void Backdrop(Image& img) {
    img.px.assign((size_t)img.w * img.h * 3, 0);
    const int b = std::max(16, img.h / 34);
    auto hash = [](int x, int y) {
        unsigned h = (unsigned)x * 374761393u + (unsigned)y * 668265263u;
        h = (h ^ (h >> 13)) * 1274126177u;
        return (h ^ (h >> 16)) / 4294967295.f;
    };
    for (int y = 0; y < img.h; ++y)
        for (int x = 0; x < img.w; ++x) {
            const int bx = x / b, by = y / b;
            const float ground = 0.55f + 0.08f * std::sin(bx * 0.35f) + 0.05f * std::sin(bx * 0.11f + 1);
            const float gy = (float)by / (img.h / b);
            float r, g, bl;
            const float n = hash(bx, by) * 0.12f - 0.06f;
            if (gy < ground - 0.02f) {  // sky
                const float t = gy / ground;
                r = 0.47f + 0.2f * t; g = 0.65f + 0.15f * t; bl = 1.0f;
                if (hash(bx / 3, by / 2) > 0.93f && gy < 0.3f) r = g = bl = 0.97f;  // clouds
            } else if (gy < ground + 0.02f) {  // grass
                r = 0.36f + n; g = 0.62f + n; bl = 0.22f + n;
            } else if (gy < ground + 0.12f) {  // dirt
                r = 0.53f + n; g = 0.38f + n; bl = 0.26f + n;
            } else {  // stone, with ore
                const float o = hash(bx * 7, by * 3);
                r = g = bl = 0.5f + n;
                if (o > 0.97f) { r = 0.4f; g = 0.85f; bl = 0.85f; }
            }
            float* p = img.at(x, y);
            p[0] = r; p[1] = g; p[2] = bl;
        }
}

struct Tex {
    int w = 0, h = 0;
    const unsigned char* rgba = nullptr;
};

void Rasterise(Image& img, const ImDrawData* dd, const Tex& font) {
    for (int l = 0; l < dd->CmdListsCount; ++l) {
        const ImDrawList* list = dd->CmdLists[l];
        const ImDrawVert* vtx = list->VtxBuffer.Data;
        const ImDrawIdx* idx = list->IdxBuffer.Data;
        for (const ImDrawCmd& cmd : list->CmdBuffer) {
            if (cmd.UserCallback) continue;
            const int cx0 = std::max(0, (int)cmd.ClipRect.x), cy0 = std::max(0, (int)cmd.ClipRect.y);
            const int cx1 = std::min(img.w, (int)std::ceil(cmd.ClipRect.z)), cy1 = std::min(img.h, (int)std::ceil(cmd.ClipRect.w));
            const bool textured = cmd.GetTexID() == (ImTextureID)1;  // anything else (skins) draws as a grey square
            for (unsigned i = 0; i < cmd.ElemCount; i += 3) {
                const ImDrawVert& a = vtx[cmd.VtxOffset + idx[cmd.IdxOffset + i]];
                const ImDrawVert& b = vtx[cmd.VtxOffset + idx[cmd.IdxOffset + i + 1]];
                const ImDrawVert& c = vtx[cmd.VtxOffset + idx[cmd.IdxOffset + i + 2]];
                const float area = (b.pos.x - a.pos.x) * (c.pos.y - a.pos.y) - (b.pos.y - a.pos.y) * (c.pos.x - a.pos.x);
                if (std::fabs(area) < 1e-6f) continue;
                const int x0 = std::max(cx0, (int)std::floor(std::min({a.pos.x, b.pos.x, c.pos.x})));
                const int x1 = std::min(cx1, (int)std::ceil(std::max({a.pos.x, b.pos.x, c.pos.x})));
                const int y0 = std::max(cy0, (int)std::floor(std::min({a.pos.y, b.pos.y, c.pos.y})));
                const int y1 = std::min(cy1, (int)std::ceil(std::max({a.pos.y, b.pos.y, c.pos.y})));
                for (int y = y0; y < y1; ++y)
                    for (int x = x0; x < x1; ++x) {
                        const float px = x + 0.5f, py = y + 0.5f;
                        float w0 = ((b.pos.x - px) * (c.pos.y - py) - (b.pos.y - py) * (c.pos.x - px)) / area;
                        float w1 = ((c.pos.x - px) * (a.pos.y - py) - (c.pos.y - py) * (a.pos.x - px)) / area;
                        float w2 = 1 - w0 - w1;
                        if (w0 < -1e-5f || w1 < -1e-5f || w2 < -1e-5f) continue;
                        auto ch = [&](ImU32 col, int s) { return ((col >> s) & 0xFF) / 255.f; };
                        float col[4];
                        for (int k = 0; k < 4; ++k)
                            col[k] = w0 * ch(a.col, k * 8) + w1 * ch(b.col, k * 8) + w2 * ch(c.col, k * 8);
                        float t[4] = {1, 1, 1, 1};
                        if (textured) {
                            const float u = w0 * a.uv.x + w1 * b.uv.x + w2 * c.uv.x;
                            const float v = w0 * a.uv.y + w1 * b.uv.y + w2 * c.uv.y;
                            const int tx = std::clamp((int)(u * font.w), 0, font.w - 1);
                            const int ty = std::clamp((int)(v * font.h), 0, font.h - 1);
                            const unsigned char* tp = font.rgba + (ty * font.w + tx) * 4;
                            for (int k = 0; k < 4; ++k) t[k] = tp[k] / 255.f;
                        } else {
                            t[0] = t[1] = t[2] = 0.45f;
                        }
                        const float alpha = col[3] * t[3];
                        float* d = img.at(x, y);
                        for (int k = 0; k < 3; ++k) d[k] = d[k] * (1 - alpha) + col[k] * t[k] * alpha;
                    }
            }
        }
    }
}

// PNG with stored (uncompressed) deflate blocks: large files, no zlib needed.
void WritePng(const std::string& path, Image& img) {
    std::vector<unsigned char> raw;
    raw.reserve((size_t)img.h * (img.w * 3 + 1));
    for (int y = 0; y < img.h; ++y) {
        raw.push_back(0);
        for (int x = 0; x < img.w; ++x)
            for (int k = 0; k < 3; ++k) raw.push_back((unsigned char)std::clamp(img.at(x, y)[k] * 255.f + 0.5f, 0.f, 255.f));
    }
    static unsigned table[256];
    for (unsigned n = 0; n < 256; ++n) {
        unsigned c = n;
        for (int k = 0; k < 8; ++k) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        table[n] = c;
    }
    auto crc = [&](const unsigned char* p, size_t n) {
        unsigned c = 0xFFFFFFFFu;
        for (size_t i = 0; i < n; ++i) c = table[(c ^ p[i]) & 0xFF] ^ (c >> 8);
        return c ^ 0xFFFFFFFFu;
    };
    std::vector<unsigned char> z = {0x78, 0x01};
    unsigned s1 = 1, s2 = 0;
    for (size_t off = 0; off < raw.size(); off += 65535) {
        const size_t n = std::min<size_t>(65535, raw.size() - off);
        z.push_back(off + n >= raw.size() ? 1 : 0);
        z.push_back(n & 0xFF); z.push_back(n >> 8); z.push_back(~n & 0xFF); z.push_back((~n >> 8) & 0xFF);
        z.insert(z.end(), raw.begin() + off, raw.begin() + off + n);
    }
    for (unsigned char c : raw) { s1 = (s1 + c) % 65521; s2 = (s2 + s1) % 65521; }
    const unsigned adler = (s2 << 16) | s1;
    for (int k = 3; k >= 0; --k) z.push_back((adler >> (k * 8)) & 0xFF);
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return;
    auto be = [](std::vector<unsigned char>& v, unsigned x) { for (int k = 3; k >= 0; --k) v.push_back((x >> (k * 8)) & 0xFF); };
    auto chunk = [&](const char* type, const std::vector<unsigned char>& data) {
        std::vector<unsigned char> c;
        be(c, (unsigned)data.size());
        c.insert(c.end(), type, type + 4);
        c.insert(c.end(), data.begin(), data.end());
        be(c, crc(c.data() + 4, c.size() - 4));
        std::fwrite(c.data(), 1, c.size(), f);
    };
    static const unsigned char sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    std::fwrite(sig, 1, 8, f);
    std::vector<unsigned char> ihdr;
    be(ihdr, img.w); be(ihdr, img.h);
    ihdr.insert(ihdr.end(), {8, 2, 0, 0, 0});
    chunk("IHDR", ihdr);
    chunk("IDAT", z);
    chunk("IEND", {});
    std::fclose(f);
}

}  // namespace

// One screen: set it up, run a few frames so auto-sized windows settle, draw the last one.
struct Scene {
    const char* name;
    std::function<void()> setup;
    bool menuOpen;
    std::function<void(int frame, ImGuiIO& io)> input = nullptr;  // mouse moves, for the editor
    int frames = 6;
};

// A click this far from the top left, or from the right and bottom edges when negative (1080p pixels).
std::function<void(int, ImGuiIO&)> Click(float x, float y) {
    return [x, y](int frame, ImGuiIO& io) {
        const float k = io.DisplaySize.y / 1080.f;
        io.AddMousePosEvent(x < 0 ? io.DisplaySize.x + x * k : x * k, y < 0 ? io.DisplaySize.y + y * k : y * k);
        if (frame == 2 || frame == 4) io.AddMouseButtonEvent(0, frame == 2);
    };
}

// HUDs drawn over each other this frame, by name; the count.
int Overlaps(const char* scene) {
    std::vector<const ImGuiWindow*> huds;
    for (const ImGuiWindow* w : ImGui::GetCurrentContext()->Windows)
        if (w->Active && !w->Hidden && (std::strncmp(w->Name, "##hud_", 6) == 0 || std::strncmp(w->Name, "##notify", 8) == 0)) huds.push_back(w);
    int found = 0;
    for (size_t i = 0; i < huds.size(); ++i)
        for (size_t j = i + 1; j < huds.size(); ++j)
            if (huds[i]->Rect().Overlaps(huds[j]->Rect())) {
                std::printf("  OVERLAP in %s: %s and %s\n", scene, huds[i]->Name, huds[j]->Name);
                ++found;
            }
    return found;
}

int main(int argc, char** argv) {
    const std::string out = argc > 1 ? argv[1] : ".";
    const int w = argc > 3 ? std::atoi(argv[2]) : 1920, h = argc > 3 ? std::atoi(argv[3]) : 1080;
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = {(float)w, (float)h};
    goose::ui::InitFonts(h);
    Tex font;
    unsigned char* pixels = nullptr;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &font.w, &font.h);
    font.rgba = pixels;
    io.Fonts->SetTexID((ImTextureID)1);

    using goose::Cfg;
    auto full = [](const char* profile, goose::chat::Place place) {  // 16 players
        g_previewExtra = 8;
        g_previewPlace = place;
        Cfg().tabMode = 0;
        goose::ui::hud::ApplyProfile(profile);
    };
    using goose::chat::Place;
    const Scene scenes[] = {
        {"full-game", [=] { full("Default", Place::Game); }, false, nullptr, 12},
        {"full-lobby", [=] { full("Default", Place::Pregame); }, false, nullptr, 12},
        {"full-streaming", [=] { full("Streaming", Place::Game); }, false, nullptr, 12},
        {"full-streaming-lobby", [=] { full("Streaming", Place::Pregame); }, false, nullptr, 12},
        {"full-minimal", [=] { full("Minimal", Place::Game); }, false, nullptr, 12},
        {"tab-full", [] { Cfg().tabMode = 2; Cfg().overlayVisible = Cfg().sessionHud = Cfg().gameHud = Cfg().questsHud = false; }, false},
        {"tab-hub", [] { g_previewExtra = 72; g_previewPlace = Place::Hub; }, false, nullptr, 12},
        {"reset", [=] { full("Default", Place::Game); g_previewExtra = 0; }, false, nullptr, 12},
        {"hud", [] { Cfg().tabMode = 0; }, false},
        // Everyone loaded: the strongest team has its trophy.
        {"hud-loaded", [] { goose::stats::g_previewLoaded = true; }, false},
        // M9.7's other views: the short overlay, and Session Stats against this month with the game time.
        {"hud-short", [] { goose::stats::g_previewLoaded = false; Cfg().overlayShort = true; Cfg().sessionCompare = 1; Cfg().sessionRows = {"fkdr", "finals", "time"}; }, false},
        {"tab", [] { Cfg().overlayShort = false; Cfg().sessionCompare = 0; Cfg().sessionRows = goose::Config{}.sessionRows; Cfg().tabMode = 2;
                     Cfg().overlayVisible = Cfg().sessionHud = Cfg().gameHud = Cfg().questsHud = false; }, false},
        {"menu", [] { Cfg().tabMode = 0; Cfg().overlayVisible = Cfg().sessionHud = Cfg().gameHud = Cfg().questsHud = true; }, true},
        {"menu-huds", [] { goose::ui::ShowMenuPage("HUDs"); }, true},
        {"menu-session", [] { goose::ui::ShowMenuPage("HUDs", "session"); }, true},
        {"menu-chat", [] { goose::ui::ShowMenuPage("Overlay", "chat"); }, true},
        {"menu-backup", [] { goose::ui::ShowMenuPage("History", "backup"); }, true},
        {"menu-appearance", [] { goose::ui::ShowMenuPage("Appearance"); }, true},
        {"menu-services", [] { goose::ui::ShowMenuPage("Services"); }, true},
        {"menu-about", [] { goose::ui::ShowMenuPage("About"); g_previewUpdate = "v0.9.0-beta.2"; }, true},
        {"menu-search", [] { goose::ui::ShowMenuPage("Overlay", "key"); }, true},
        {"menu-columns", [] { Cfg().urchinKey.clear(); goose::ui::ShowMenuPage("Overlay", "colour"); }, true},
        {"menu-large", [] { Cfg().urchinKey = "sample"; goose::ui::ShowMenuPage("Appearance"); Cfg().menuScale = 1.3f; }, true},
        {"menu-larger", [] { Cfg().menuScale = 1.5f; }, true},
        {"menu-small", [] { Cfg().menuScale = 0.8f; }, true},
        // Keyboard: Tab moves focus through the page; the focused switch shows the focus ring.
        {"menu-keyboard", [] { Cfg().menuScale = 1.0f; goose::ui::ShowMenuPage("Overlay");
                               ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard; }, true,
         [](int frame, ImGuiIO& io) {
             if (frame >= 2 && frame <= 9) io.AddKeyEvent(ImGuiKey_Tab, frame % 2 == 0);  // four presses
         },
         14},
        {"editor", [] { Cfg().theme = "dark"; Cfg().colorblind = false; goose::ui::ReloadTheme(); goose::ui::hud::SetEditing(true); }, true},
        // Drags the Game HUD from the bottom-right corner to just off the screen's centre: it should snap
        // to the centre line (with a guide) and be selected; its settings stay away until it's let go.
        {"editor-drag", [] { goose::ui::hud::SetEditing(true); }, true,
         [](int frame, ImGuiIO& io) {
             const ImVec2 start = io.DisplaySize.x > 0 ? ImVec2{io.DisplaySize.x - 80, io.DisplaySize.y - 60} : ImVec2{};
             const ImVec2 end{io.DisplaySize.x * 0.5f + 26, io.DisplaySize.y * 0.62f};  // within snapping reach of centred
             const float t = std::clamp((frame - 3) / 6.f, 0.f, 1.f);
             io.AddMousePosEvent(start.x + (end.x - start.x) * t, start.y + (end.y - start.y) * t);
             io.AddMouseButtonEvent(0, frame >= 2);  // still held on the last frame, so the guide shows
         },
         13},
        // Clicks a HUD: its settings go beside it, wholly on screen and clear of it (and of the notifications).
        {"editor-notify", [] { goose::ui::hud::SetEditing(true); goose::ui::hud::ApplyProfile("Default"); }, true, Click(-60, 40), 10},
        {"editor-quests", [] { goose::ui::hud::SetEditing(true); }, true, Click(-60, 220), 10},
        {"editor-game", [] { goose::ui::hud::SetEditing(true); }, true, Click(-60, -60), 10},
        {"editor-session", [] { goose::ui::hud::SetEditing(true); }, true, Click(60, -320), 10},
        // Notifications at the bottom right, and a HUD where the toolbar goes.
        {"editor-moved", [] {
             goose::ui::hud::SetEditing(true);
             Cfg().hudLayouts["notify"] = {3, 12, 12};
             Cfg().hudLayouts["game"] = {0, 880, 12};
         }, true, Click(-60, -40), 10},
        {"menu-alerts", [] { goose::ui::hud::SetEditing(false); goose::ui::hud::ApplyProfile("Default"); goose::ui::ShowMenuPage("Alerts"); }, true},
        {"menu-invites", [] { goose::ui::ShowMenuPage("Alerts", "invite"); }, true},
        {"menu-automation", [] { Cfg().autoGG = Cfg().autoGL = Cfg().autoRequeue = true; goose::ui::ShowMenuPage("Automation"); }, true},
        {"menu-notes", [] { goose::ui::ShowMenuPage("Notes"); }, true},
        // A right-click on an overlay row (the preview's lobby is live, as in game).
        {"note-editor", [] { goose::ui::ShowMenuPage("Overlay"); }, true,
         [](int frame, ImGuiIO& io) {
             const float k = io.DisplaySize.y / 1080.f;
             io.AddMousePosEvent(60 * k, 150 * k);
             if (frame == 2 || frame == 4) io.AddMouseButtonEvent(1, frame == 2);
         }, 10},
        {"menu-history", [] { goose::ui::ShowMenuPage("History"); }, true},
        {"menu-debug", [] { Cfg().developer = true; goose::ui::ShowMenuPage("Debug"); }, true},
        // SkyWars and Duels, on the HUDs, the tab list and the Overlay page.
        {"skywars", [] { Cfg().developer = false; goose::ui::hud::SetEditing(false); goose::chat::g_mode = goose::stats::GameMode::SkyWars; }, false},
        {"skywars-tab", [] { Cfg().tabMode = 2; Cfg().overlayVisible = Cfg().sessionHud = Cfg().gameHud = Cfg().questsHud = false; }, false},
        {"skywars-menu", [] { Cfg().tabMode = 0; Cfg().overlayVisible = Cfg().sessionHud = Cfg().gameHud = Cfg().questsHud = true; goose::ui::ShowMenuPage("Overlay"); }, true},
        {"duels", [] { goose::chat::g_mode = goose::stats::GameMode::Duels; goose::chat::g_duel = goose::stats::DuelTypeFrom("bridge"); }, false},
        {"duels-tab", [] { Cfg().tabMode = 2; Cfg().overlayVisible = Cfg().sessionHud = Cfg().gameHud = Cfg().questsHud = false; }, false},
        {"duels-menu", [] { Cfg().tabMode = 0; Cfg().overlayVisible = Cfg().sessionHud = Cfg().gameHud = Cfg().questsHud = true; goose::ui::ShowMenuPage("Overlay", "columns"); }, true},
        {"setup", [] { goose::stats::g_previewKey = goose::stats::KeyState::Refused; goose::g_saveFailed = true; goose::ui::ShowMenuPage("Overlay"); }, true},
        {"key-refused", [] { goose::chat::g_mode = goose::stats::GameMode::Bedwars; goose::chat::g_duel = 0; goose::stats::g_previewKey = goose::stats::KeyState::Refused; }, false},
        // Themes, on the HUDs.
        {"theme-midnight", [] { goose::stats::g_previewKey = goose::stats::KeyState::Ok; Cfg().theme = "midnight"; goose::ui::ReloadTheme(); }, false},
        {"theme-hypixel", [] { Cfg().theme = "hypixel"; goose::ui::ReloadTheme(); }, false},
        {"theme-colorblind", [] { Cfg().theme = "dark"; Cfg().colorblind = true; goose::ui::ReloadTheme(); }, false},
    };
    int overlaps = 0;
    for (const Scene& s : scenes) {
        s.setup();
        // A setting that changes a font size (Menu size, HUD size): new fonts, as the game does between frames.
        if (std::fabs(goose::ui::MenuScale(h) - goose::ui::Font().uiScale) > 0.001f) {
            goose::ui::InitFonts(h);
            io.Fonts->GetTexDataAsRGBA32(&pixels, &font.w, &font.h);
            font.rgba = pixels;
            io.Fonts->SetTexID((ImTextureID)1);
        }
        io.AddMouseButtonEvent(0, false);  // the scene before may have ended mid-drag
        io.AddMousePosEvent(-1, -1);
        for (int frame = 0; frame < s.frames; ++frame) {
            io.DeltaTime = 1 / 60.f;
            if (s.input) s.input(frame, io);
            g_previewNow += 16;
            ImGui::NewFrame();
            goose::ui::Draw(s.menuOpen);
            ImGui::Render();
        }
        if (!s.menuOpen) overlaps += Overlaps(s.name);
        Image img;
        img.w = w;
        img.h = h;
        Backdrop(img);
        Rasterise(img, ImGui::GetDrawData(), font);
        WritePng(out + "/" + s.name + ".png", img);
        std::printf("%s/%s.png\n", out.c_str(), s.name);
        if (s.input) {
            const auto& l = Cfg().hudLayouts["game"];
            std::printf("  game HUD now: anchor %d, x %.1f, y %.1f\n", l.anchor, l.x, l.y);
        }
    }
    // The launcher's window, at 100% and 150% Windows scaling.
    using launcher::State;
    auto game = [](unsigned long pid, const char* title, State s, const char* detail = "") {
        launcher::Game g;
        g.pid = pid;
        g.title = title;
        g.state = s;
        g.knownVersion = true;
        g.detail = detail;
        return g;
    };
    launcher::View empty, busy, trouble;
    busy.settings.autoInject = busy.settings.keepRunning = busy.startWithWindows = true;
    busy.games = {game(1, "Lunar Client 1.8.9 (v2.16.1-2446/master)", State::Loaded), game(2, "Minecraft 1.8.9", State::Injecting),
                  game(3, "Badlion Client 1.8.9", State::Unloading)};
    busy.update = "v0.9.0-beta.2";
    busy.activity = {"12:05  Lunar Client 1.8.9: Loaded. Press Right Shift in the game, or your own menu key"};
    trouble.dllMissing = trouble.reportCopied = true;
    trouble.games = {game(1, "Minecraft 1.8.9", State::Ready), game(2, "Minecraft* 1.21.4 - Multiplayer", State::WrongVersion, "1.21.4"),
                     game(3, "Minecraft 1.8.9", State::NeedsAdmin), game(4, "Minecraft 1.8.9", State::Java32),
                     game(5, "Minecraft 1.8.9", State::Failed, "The game refused gooseify.dll. Check whether your virus scanner blocked it")};
    Cfg() = {};
    const std::pair<const char*, launcher::View*> windows[] = {{"launcher-empty", &empty}, {"launcher-busy", &busy}, {"launcher-trouble", &trouble}};
    for (const float scale : {1.f, 1.5f}) {
        launcher::InitFonts(scale);
        io.Fonts->GetTexDataAsRGBA32(&pixels, &font.w, &font.h);
        font.rgba = pixels;
        io.Fonts->SetTexID((ImTextureID)1);
        for (const auto& [name, view] : windows) {
            io.DisplaySize = {launcher::kWidth * scale, launcher::kHeight * scale};
            io.AddMousePosEvent(-1, -1);
            for (int frame = 0; frame < 6; ++frame) {
                io.DeltaTime = 1 / 60.f;
                ImGui::NewFrame();
                launcher::Draw(*view);
                ImGui::Render();
            }
            Image img;
            img.w = (int)io.DisplaySize.x;
            img.h = (int)io.DisplaySize.y;
            img.px.assign((size_t)img.w * img.h * 3, 0);
            Rasterise(img, ImGui::GetDrawData(), font);
            const std::string file = out + "/" + name + (scale > 1 ? "-150" : "") + ".png";
            WritePng(file, img);
            std::printf("%s (fonts %d x %d)\n", file.c_str(), font.w, font.h);
        }
    }
    ImGui::DestroyContext();
    return overlaps ? 1 : 0;
}
