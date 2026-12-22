#include "render/hook.h"

#include <windows.h>
#include <commctrl.h>
#pragma comment(lib, "comctl32.lib")

#include <GL/gl.h>

#include <MinHook.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <iterator>
#include <string>

#include "config.h"
#include "util/crash.h"
#include "core.h"
#include "game/autoplay.h"
#include "game/chat.h"
#include "game/game.h"
#include "game/jvm.h"
#include "imgui.h"
#include "imgui_impl_opengl2.h"
#include "imgui_impl_win32.h"
#include "render/draw.h"
#include "render/menu_key.h"
#include "ui/controls.h"
#include "ui/ui.h"
#include "util/log.h"
#include "util/paths.h"
#include "util/perf.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace goose::render {

namespace {
using SwapBuffersFn = BOOL(WINAPI*)(HDC);
SwapBuffersFn g_origSwap = nullptr;
bool g_subclassed = false;
constexpr UINT_PTR kSubclassId = 0x600CE;  // ours among the window's subclasses
HWND g_wnd = nullptr;
std::atomic<bool> g_windowGone{false};  // the game destroyed g_wnd: LWJGL 2 makes a new window for F11
bool g_imgui = false;
unsigned char g_hooked[5] = {};  // the start of wglSwapBuffers once it's hooked
bool g_keepHook = false;         // another tool hooked it after us
std::atomic<bool> g_menuOpen{false};
std::atomic<bool> g_begun{false};
std::atomic<bool> g_shutdownDone{false};
std::string g_iniPath;
MenuKey g_menuKey;
bool g_heldInGame[256] = {};  // keys and mouse buttons the game saw go down and not come up yet
std::atomic<int> g_inHook{0};  // threads inside HookedSwapBuffers

struct InHook {
    InHook() { ++g_inHook; }
    ~InHook() { --g_inHook; }
};

// glBindFramebuffer isn't in opengl32's 1.1 exports; fetched once a context is current.
using BindFramebufferFn = void(APIENTRY*)(GLenum target, GLuint framebuffer);
BindFramebufferFn g_bindFramebuffer = nullptr;
constexpr GLenum kGlFramebuffer = 0x8D40;         // GL_FRAMEBUFFER (same value as the EXT enum)
constexpr GLenum kGlFramebufferBinding = 0x8CA6;  // GL_FRAMEBUFFER_BINDING

BindFramebufferFn LoadBindFramebuffer() {
    for (const char* name : {"glBindFramebuffer", "glBindFramebufferEXT"}) {
        auto p = reinterpret_cast<intptr_t>(wglGetProcAddress(name));
        if (p > 3 && p != -1) return reinterpret_cast<BindFramebufferFn>(p);  // 1, 2, 3, -1 mean "not found" on some drivers
    }
    return nullptr;
}

// While the menu is open the mouse pointer must always be visible and free to move. Windows' own
// cursor is used (ImGui picks its shape: arrow, text, move); if the game has hidden it with
// ShowCursor, ImGui draws one itself instead, so there is always exactly one. A cursor the game
// confined to the window is let go.
void KeepCursorUsable() {
    ImGuiIO& io = ImGui::GetIO();
    // Another window is in front: the pointer is its business.
    if (g_menuOpen && GetForegroundWindow() != g_wnd) return;
    if (!g_menuOpen) {
        io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;  // the game's cursor is the game's business
        io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableKeyboard;
        io.MouseDrawCursor = false;
        return;
    }
    io.ConfigFlags &= ~ImGuiConfigFlags_NoMouseCursorChange;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;  // Tab, arrows, Space and Enter work in the menu
    CURSORINFO info{sizeof info};
    const bool osShowing = GetCursorInfo(&info) && (info.flags & CURSOR_SHOWING);
    if (io.MouseDrawCursor != !osShowing) {
        io.MouseDrawCursor = !osShowing;
        GLOG("menu cursor: %s", osShowing ? "Windows' own" : "drawn by Gooseify (the game hid the system cursor)");
    }
    RECT clip{}, screen{GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN), 0, 0};
    screen.right = screen.left + GetSystemMetrics(SM_CXVIRTUALSCREEN);
    screen.bottom = screen.top + GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if (GetClipCursor(&clip) && (clip.left > screen.left || clip.top > screen.top || clip.right < screen.right || clip.bottom < screen.bottom))
        ClipCursor(nullptr);
}

void SetMenu(bool open) {
    g_menuOpen = open;
    g_menuKey.Cancel();
    if (g_imgui && !open) {  // releases go to the game from here on
        ImGui::GetIO().ClearInputKeys();
        ImGui::GetIO().ClearInputMouse();
    }
    game::SetMenuScreen(open);      // an empty game screen, where the game allows one
    if (open) ClipCursor(nullptr);  // KeepCursorUsable does so every frame from here on
    autoplay::SetMenuOpen(open);    // opening the menu is how you cancel a pending requeue
}

// Tells left and right Shift / Ctrl / Alt apart so they can be bound separately.
UINT ResolveVk(WPARAM w, LPARAM l) {
    UINT scan = (l >> 16) & 0xFF;
    bool extended = (l >> 24) & 1;
    switch (w) {
        case VK_SHIFT: return MapVirtualKeyW(scan, MAPVK_VSC_TO_VK_EX);
        case VK_CONTROL: return extended ? VK_RCONTROL : VK_LCONTROL;
        case VK_MENU: return extended ? VK_RMENU : VK_LMENU;
        default: return (UINT)w;
    }
}

bool IsInputMessage(UINT msg) {
    return (msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST) || (msg >= WM_KEYFIRST && msg <= WM_KEYLAST);
}

// The key or mouse button a message is about going down or up; 0 for any other message.
UINT PressedVk(UINT msg, WPARAM w, LPARAM l, bool* down) {
    *down = msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN || msg == WM_LBUTTONDOWN || msg == WM_RBUTTONDOWN || msg == WM_MBUTTONDOWN ||
            msg == WM_XBUTTONDOWN || msg == WM_LBUTTONDBLCLK || msg == WM_RBUTTONDBLCLK || msg == WM_MBUTTONDBLCLK || msg == WM_XBUTTONDBLCLK;
    switch (msg) {
        case WM_KEYDOWN: case WM_SYSKEYDOWN: case WM_KEYUP: case WM_SYSKEYUP: return ResolveVk(w, l) & 0xFF;
        case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_LBUTTONDBLCLK: return VK_LBUTTON;
        case WM_RBUTTONDOWN: case WM_RBUTTONUP: case WM_RBUTTONDBLCLK: return VK_RBUTTON;
        case WM_MBUTTONDOWN: case WM_MBUTTONUP: case WM_MBUTTONDBLCLK: return VK_MBUTTON;
        case WM_XBUTTONDOWN: case WM_XBUTTONUP: case WM_XBUTTONDBLCLK: return HIWORD(w) == XBUTTON1 ? VK_XBUTTON1 : VK_XBUTTON2;
    }
    return 0;
}

// Draws the last frame into the game's own framebuffer. It still holds that frame, and F2 screenshots are read
// from it at the start of the next tick, so they include the overlay.
void DrawForScreenshot() {
    const int fbo = game::GameFramebuffer();
    ImDrawData* data = g_imgui ? ImGui::GetDrawData() : nullptr;
    if (fbo <= 0 || !data || !data->Valid || !wglGetCurrentContext()) return;
    if (!g_bindFramebuffer) g_bindFramebuffer = LoadBindFramebuffer();
    if (!g_bindFramebuffer) return;
    GLint previous = 0;
    glGetIntegerv(kGlFramebufferBinding, &previous);
    g_bindFramebuffer(kGlFramebuffer, (GLuint)fbo);
    DrawFrame(data);
    g_bindFramebuffer(kGlFramebuffer, (GLuint)previous);
}

// Passes a message to the game, remembering what it holds down.
LRESULT ToGame(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    bool down = false;
    if (const UINT vk = PressedVk(msg, w, l, &down)) {
        // The screenshot key can be any key. The game reads its messages between two frames, right after showing one.
        if (down && !g_heldInGame[vk]) DrawForScreenshot();
        g_heldInGame[vk] = down;
    }
    if (msg == WM_KILLFOCUS) std::fill(std::begin(g_heldInGame), std::end(g_heldInGame), false);  // it lets go of everything itself
    return DefSubclassProc(hwnd, msg, w, l);
}

// The menu key pressed and let go (see MenuKey). True: toggle the menu.
bool MenuKeyPressed(UINT msg, WPARAM w, LPARAM l) {
    bool down = false;
    const UINT vk = PressedVk(msg, w, l, &down);
    if (!vk) return false;
    const bool keyboard = msg >= WM_KEYFIRST && msg <= WM_KEYLAST;
    if (!keyboard) {
        if (down) g_menuKey.Cancel();
        return false;
    }
    const bool ours = vk == (UINT)Cfg().menuKey;
    if (!down) return g_menuKey.Up(ours, GetTickCount64());
    if (l & (1 << 30)) return false;  // held: it repeats
    const bool typing = g_menuOpen ? g_imgui && ImGui::GetIO().WantTextInput : game::ChatOpen();
    const MenuKey::Where where = typing                                     ? MenuKey::Where::Typing
                                 : !g_menuOpen && game::ScreenOpen() ? MenuKey::Where::Screen
                                                                            : MenuKey::Where::Playing;
    return g_menuKey.Down(ours, MapVirtualKeyW(vk, MAPVK_VK_TO_CHAR) != 0, where, GetTickCount64());
}

// A comctl32 subclass rather than swapping GWLP_WNDPROC: if another tool hooks the window after
// us, comctl32 can still take ours out of the chain, so nothing calls into us once unloaded.
LRESULT CALLBACK HookedWndProc(HWND hwnd, UINT msg, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    if (msg == WM_NCDESTROY) {  // the window's last message: let go of it; the next frame finds the new one
        RemoveWindowSubclass(hwnd, HookedWndProc, kSubclassId);
        g_subclassed = false;
        g_windowGone = true;
        return DefSubclassProc(hwnd, msg, w, l);
    }
    // Put the tab key back before the game closes (LWJGL handles the X button and Alt+F4 as SC_CLOSE).
    if (msg == WM_CLOSE || (msg == WM_SYSCOMMAND && (w & 0xFFF0) == SC_CLOSE)) game::WindowClosing();
    // The menu's key binder waits for the next key: it gets it, and nothing else does.
    if (g_menuOpen && ui::controls::CapturingKey() && (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN)) {
        if (!(l & (1 << 30))) ui::controls::KeyCaptured((int)ResolveVk(w, l));
        return 0;
    }
    if (MenuKeyPressed(msg, w, l)) {
        // Let go of in one of the game's screens: the game saw it go down, so it sees it come up too.
        const LRESULT r = msg == WM_KEYUP || msg == WM_SYSKEYUP ? ToGame(hwnd, msg, w, l) : 0;
        SetMenu(!g_menuOpen);
        return r;
    }
    // Alt+F4 closes the game with the menu open too.
    if (g_menuOpen && msg == WM_SYSKEYDOWN && w == VK_F4) return DefSubclassProc(hwnd, msg, w, l);
    if (g_menuOpen && msg == WM_KEYDOWN && w == VK_ESCAPE) {
        if (!ui::HandleEscape()) SetMenu(false);  // a field, the search or the HUD editor gets it first
        return 0;
    }

    // Gooseify's own /gs in the chat box: the game doesn't see Enter, so it isn't sent to the server.
    if (!g_menuOpen && msg == WM_KEYDOWN && w == VK_RETURN && game::TakeEnter()) return 0;

    // While the menu is open the pointer is ours: the game (LWJGL or GLFW) answers WM_SETCURSOR with no
    // cursor while it thinks the mouse is grabbed, so it never sees this message then.
    if (g_imgui && g_menuOpen && msg == WM_SETCURSOR && LOWORD(l) == HTCLIENT) {
        if (!ImGui_ImplWin32_WndProcHandler(hwnd, msg, w, l)) SetCursor(LoadCursorW(nullptr, IDC_ARROW));
        return TRUE;
    }
    if (g_imgui && g_menuOpen) {
        ImGui_ImplWin32_WndProcHandler(hwnd, msg, w, l);
        if (msg == WM_INPUT) return DefWindowProcW(hwnd, msg, w, l);  // raw mouse input: keep it from the game
        if (IsInputMessage(msg)) {  // the menu has focus
            // But the game still hears about keys it holds coming up, or the next press of them does nothing.
            bool down = false;
            const UINT vk = PressedVk(msg, w, l, &down);
            return vk && !down && g_heldInGame[vk] ? ToGame(hwnd, msg, w, l) : 0;
        }
    }
    return ToGame(hwnd, msg, w, l);
}

// Forge's loading screen draws from a thread of its own, and only the window's own thread can take its input (or
// may touch the game). Not for ever, in case some client always draws like that: HUDs without the menu key then.
bool OnWindowThread(HDC dc) {
    static ULONGLONG since = 0;
    const HWND wnd = WindowFromDC(dc);
    if (!wnd || GetWindowThreadProcessId(wnd, nullptr) == GetCurrentThreadId()) return true;
    const ULONGLONG now = GetTickCount64();
    if (!since) {
        since = now;
        GLOG("the game is drawing from another thread than its window's; waiting");
    }
    return now - since > 180'000;
}

void SubclassWindow() {
    g_subclassed = SetWindowSubclass(g_wnd, HookedWndProc, kSubclassId, 0) != FALSE;
}

// Takes ImGui's input and size from this window.
void AttachWindow(HWND wnd) {
    g_wnd = wnd;
    g_windowGone = false;
    ImGui_ImplWin32_Init(g_wnd);
    SubclassWindow();
    if (!g_subclassed) GLOG("couldn't hook window input (error %lu); the menu key won't work", GetLastError());
}

// The game replaced its window (switching to or from fullscreen). The GL context, and with it
// ImGui's font texture, carries over; only the window side starts again.
void MoveToNewWindow(HDC dc) {
    const HWND wnd = WindowFromDC(dc);
    if (!wnd) return;
    ImGui_ImplWin32_Shutdown();
    ImGui::GetIO().ClearInputKeys();  // releases sent to the old window never arrived
    ImGui::GetIO().ClearInputMouse();
    AttachWindow(wnd);
    GLOG("the game made a new window; moved to %p", (void*)g_wnd);
}

void InitImGui(HDC dc) {
    const HWND wnd = WindowFromDC(dc);
    if (!wnd) return;

    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    g_iniPath = paths::Narrow((paths::DataDir() / L"imgui.ini").wstring());
    io.IniFilename = g_iniPath.c_str();
    io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;  // leave the OS cursor to the game
    ImGui::StyleColorsDark();
    RECT client{};
    GetClientRect(wnd, &client);
    ui::InitFonts(client.bottom - client.top);

    ImGui_ImplOpenGL2_Init();
    // comctl32 owns the subclass chain; keep it loaded for the life of the game so the chain
    // never points into an unloaded module after we go.
    HMODULE cc = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN, L"comctl32.dll", &cc);
    AttachWindow(wnd);
    g_imgui = true;
    GLOG("ImGui ready on window %p", (void*)g_wnd);
}

void ShutdownImGui() {
    if (ui::controls::TakeTouched()) SaveConfig();  // unloaded with a setting half changed
    if (g_subclassed) {
        if (RemoveWindowSubclass(g_wnd, HookedWndProc, kSubclassId)) g_subclassed = false;
        else GLOG("couldn't unhook window input (error %lu)", GetLastError());
    }
    ImGui_ImplOpenGL2_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    g_imgui = false;
}

BOOL Swap(HDC dc) {
    const double from = perf::Clock();
    const BOOL ok = g_origSwap(dc);
    perf::Swapped(perf::Clock() - from);
    return ok;
}

bool InFront(HDC dc) {
    const HWND front = GetForegroundWindow();
    return front && front == WindowFromDC(dc);
}

BOOL WINAPI HookedSwapBuffers(HDC dc) {
    const InHook inside;
    static bool handlerSet = false;
    if (!handlerSet) {
        crash::InstallTerminateHandler();
        handlerSet = true;
    }
    if (UnloadRequested()) {
        if (g_imgui) {
            GLOG("unload: game layer");
            crash::Guard("unload: game layer", game::Shutdown);
            GLOG("unload: window hook and ImGui");
            ShutdownImGui();
            GLOG("unload: JVM");
            jvm::Shutdown();
        }
        if (!g_shutdownDone) perf::TestUnloaded();
        g_shutdownDone = true;
        if (perf::TestDone()) return g_origSwap(dc);
        perf::TestFrame(InFront(dc));
        return Swap(dc);
    }
    if (!OnWindowThread(dc)) return g_origSwap(dc);
    if (!perf::TestDone() && perf::TestFrame(InFront(dc))) return Swap(dc);
    if (!g_begun) return Swap(dc);

    perf::FrameStart();
    bool rebuild = g_menuOpen;
    if (!g_imgui) InitImGui(dc);
    else if (g_windowGone || !IsWindow(g_wnd)) MoveToNewWindow(dc), rebuild = true;
    else if (!g_subclassed) {
        static ULONGLONG tried = 0;
        if (GetTickCount64() - tried > 1000) {
            tried = GetTickCount64();
            SubclassWindow();
            if (g_subclassed) GLOG("window input hooked after all");
        }
    }
    if (g_imgui && !g_windowGone) {
        jvm::ProbeOnGameThread();  // runs once
        crash::Guard("game tick", game::Tick);
        {
            const perf::Step step("lobby");
            crash::Guard("lobby stats", chat::KeepStatsFresh);
        }

        // With the menu closed, the HUDs are put together some 60 times a second, and what that gave is drawn again
        // in the frames between: at 300 frames a second that's most of the work.
        using Clock = std::chrono::steady_clock;
        static Clock::time_point built;
        static bool menuWasOpen = false;
        const ImDrawData* last = ImGui::GetDrawData();
        rebuild |= menuWasOpen || !last || !last->Valid || Clock::now() - built >= std::chrono::milliseconds(15);
        if (rebuild) {
            built = Clock::now();
            menuWasOpen = g_menuOpen;
            KeepCursorUsable();
            // A new window or HUD size: new fonts, rasterised for it (NewFrame recreates the texture).
            if (ui::FontsNeedRebuild((int)ImGui::GetIO().DisplaySize.y)) {
                const perf::Step step("fonts");
                ui::InitFonts((int)ImGui::GetIO().DisplaySize.y);
                ImGui_ImplOpenGL2_DestroyFontsTexture();
            }
            ImGui_ImplOpenGL2_NewFrame();
            ImGui_ImplWin32_NewFrame();
            ImGui::NewFrame();
            // Not while typing in chat or on any other screen.
            const int key = Cfg().overlayKey;
            const bool keyDown = key && !g_menuOpen && !game::ScreenOpen() && GetForegroundWindow() == g_wnd &&
                                 (GetAsyncKeyState(key) & 0x8000);
            {
                const perf::Step step("HUDs");
                crash::Guard("ui", [&] { ui::Draw(g_menuOpen, keyDown); });
                ImGui::Render();
            }
        }
        const perf::Step step("drawing");
        DrawFrame(ImGui::GetDrawData());
    }
    perf::FrameEnd();
    return Swap(dc);
}
}  // namespace

// Where wglSwapBuffers starts, which is what gets hooked.
const void* SwapStart() {
    const HMODULE gl = GetModuleHandleW(L"opengl32.dll");
    return gl ? reinterpret_cast<const void*>(GetProcAddress(gl, "wglSwapBuffers")) : nullptr;
}

bool Install() {
    if (MH_Initialize() != MH_OK) return false;
    if (MH_CreateHookApi(L"opengl32", "wglSwapBuffers", reinterpret_cast<LPVOID>(&HookedSwapBuffers),
                         reinterpret_cast<LPVOID*>(&g_origSwap)) != MH_OK ||
        MH_EnableHook(MH_ALL_HOOKS) != MH_OK) {
        GLOG("couldn't hook wglSwapBuffers");
        MH_Uninitialize();
        return false;
    }
    if (const void* start = SwapStart()) std::memcpy(g_hooked, start, sizeof g_hooked);
    return true;
}

void Uninstall() {
    // A recorder that hooked it after us (OBS) goes through our hook: taking ours out would break its own, and it
    // may put our jump back later. Ours stays then, and only passes frames on.
    const void* start = SwapStart();
    if (start && std::memcmp(g_hooked, start, sizeof g_hooked) != 0) {
        g_keepHook = true;
        GLOG("another program hooked the game's drawing after us; ours stays in, doing nothing");
        return;
    }
    MH_DisableHook(MH_ALL_HOOKS);
    // Let frames that are already inside our hook finish. A frame can take long (a driver waiting for the
    // screen), so they're counted; the short sleeps are for the few instructions around the count.
    Sleep(50);
    for (int i = 0; i < 100 && g_inHook; ++i) Sleep(20);
    if (g_inHook) GLOG("a frame is still inside the render hook");
    Sleep(50);
    MH_Uninitialize();
}

void Begin() { g_begun = true; }

bool ShutdownDone() { return g_shutdownDone; }

bool SafeToFree() { return !g_subclassed && !g_inHook && !g_keepHook; }
bool MenuOpen() { return g_menuOpen; }

}  // namespace goose::render
