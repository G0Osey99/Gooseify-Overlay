// Gooseify.exe: finds running Minecraft games and loads gooseify.dll into them, when asked or by itself.
//
//   Gooseify.exe            the window
//   Gooseify.exe --tray     starts as the icon by the clock ("Start with Windows" uses it)
//   Gooseify.exe --inject   no window: injects into the one game that's open, exit code 0 if it's loaded

#include <windows.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shlobj.h>

#include <GL/gl.h>

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "config.h"
#include "imgui.h"
#include "imgui_impl_opengl2.h"
#include "imgui_impl_win32.h"
#include "inject.h"
#include "net/http.h"
#include "net/updates.h"
#include "settings.h"
#include "ui/hud.h"
#include "ui/theme.h"
#include "util/crash.h"
#include "util/log.h"
#include "util/paths.h"
#include "util/report.h"
#include "version.h"
#include "view.h"

IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

// What the menu's theme and controls ask of the rest of Gooseify. The launcher always has the default look.
namespace goose {
Config& Cfg() {
    static Config c;
    return c;
}
bool SaveConfig() { return true; }
namespace ui::hud {
float MaxScale() { return 1; }
}
}  // namespace goose

namespace {

using namespace launcher;
using goose::paths::Widen;

constexpr const wchar_t* kClass = L"GooseifyLauncher";
constexpr const wchar_t* kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr UINT kTray = WM_APP + 1, kShow = WM_APP + 2;
constexpr UINT_PTR kOpenItem = 1, kAutoItem = 2, kQuitItem = 3;

HWND g_wnd;
HDC g_dc;
HGLRC g_gl;
float g_scale = 1;
bool g_newFonts = false;      // the window moved to a screen with another scaling
bool g_quit = false;
ULONGLONG g_awakeUntil = 0;   // drawing smoothly until then: something was just clicked or moved
UINT g_taskbarCreated = 0;
HANDLE g_single = nullptr;
View g_view;
AutoInject g_auto;
Unloads g_unloads;

// Injections run on threads of their own; what they say is picked up by the window's.
struct Try {
    bool running = true;
    Outcome outcome;
    bool told = false;
};
std::mutex g_mu;
std::map<unsigned long, Try> g_tries;  // by game

bool Shown() { return IsWindowVisible(g_wnd) && !IsIconic(g_wnd); }

// ---- The icon by the clock ----

NOTIFYICONDATAW Icon() {
    NOTIFYICONDATAW n{};
    n.cbSize = sizeof n;
    n.hWnd = g_wnd;
    n.uID = 1;
    return n;
}

void AddIcon() {
    NOTIFYICONDATAW n = Icon();
    n.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    n.uCallbackMessage = kTray;
    n.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1));
    wcscpy_s(n.szTip, L"Gooseify");
    Shell_NotifyIconW(NIM_ADD, &n);
}

void Bubble(const std::string& title, const std::string& text) {
    NOTIFYICONDATAW n = Icon();
    n.uFlags = NIF_INFO;
    n.dwInfoFlags = NIIF_NONE;
    wcsncpy_s(n.szInfoTitle, Widen(title).c_str(), _TRUNCATE);
    wcsncpy_s(n.szInfo, Widen(text).c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &n);
}

void ShowLauncher() {
    ShowWindow(g_wnd, IsIconic(g_wnd) ? SW_RESTORE : SW_SHOW);
    SetForegroundWindow(g_wnd);
    g_awakeUntil = GetTickCount64() + 500;
}

void TrayMenu() {
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, kOpenItem, L"Open Gooseify");
    AppendMenuW(m, MF_STRING | (g_view.settings.autoInject ? MF_CHECKED : 0), kAutoItem, L"Auto-inject");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, kQuitItem, L"Quit");
    SetMenuDefaultItem(m, kOpenItem, FALSE);
    POINT p{};
    GetCursorPos(&p);
    SetForegroundWindow(g_wnd);  // or the menu won't close when something else is clicked
    const int picked = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, 0, g_wnd, nullptr);
    PostMessageW(g_wnd, WM_NULL, 0, 0);
    DestroyMenu(m);
    if (picked == (int)kOpenItem) ShowLauncher();
    if (picked == (int)kQuitItem) g_quit = true;
    if (picked == (int)kAutoItem) {
        g_view.settings.autoInject = !g_view.settings.autoInject;
        SaveSettings(g_view.settings);
    }
}

// ---- Start with Windows: the current user's own list, seen and switched off in Task Manager too ----

std::wstring ExePath() {
    wchar_t self[32768];
    return std::wstring(self, GetModuleFileNameW(nullptr, self, 32768));
}
std::wstring RunCommand() { return L"\"" + ExePath() + L"\" --tray"; }

bool StartsWithWindows() {
    wchar_t value[33000];
    DWORD size = sizeof value;
    return RegGetValueW(HKEY_CURRENT_USER, kRunKey, L"Gooseify", RRF_RT_REG_SZ, nullptr, value, &size) == ERROR_SUCCESS && RunCommand() == value;
}

void SetStartWithWindows(bool on) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRunKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS) return;
    const std::wstring command = RunCommand();
    if (on) RegSetValueExW(key, L"Gooseify", 0, REG_SZ, reinterpret_cast<const BYTE*>(command.c_str()), (DWORD)((command.size() + 1) * sizeof(wchar_t)));
    else RegDeleteValueW(key, L"Gooseify");
    RegCloseKey(key);
}

// ---- Games ----

void Note(const std::string& text) {
    const std::time_t now = std::time(nullptr);
    std::tm tm{};
    localtime_s(&tm, &now);
    char stamp[16];
    std::strftime(stamp, sizeof stamp, "%H:%M  ", &tm);
    g_view.activity.insert(g_view.activity.begin(), stamp + text);
    if (g_view.activity.size() > 8) g_view.activity.pop_back();
    GLOG("launcher: %s", text.c_str());
}

void StartInject(unsigned long pid) {
    {
        std::lock_guard lock(g_mu);
        const auto it = g_tries.find(pid);
        if (it != g_tries.end() && it->second.running) return;
        g_tries[pid] = {};
    }
    std::thread([pid] {
        Outcome o{false, "Something went wrong. The log says what"};
        goose::crash::Guard("launcher: inject", [&] { o = Inject(pid); });
        std::lock_guard lock(g_mu);
        g_tries[pid].outcome = o;
        g_tries[pid].running = false;
    }).detach();
}

void UpdateGames() {
    auto games = FindGames();
    std::vector<std::pair<std::string, Outcome>> news;
    {
        std::lock_guard lock(g_mu);
        for (auto it = g_tries.begin(); it != g_tries.end();) {
            const auto g = std::find_if(games.begin(), games.end(), [&](const Game& x) { return x.pid == it->first; });
            Try& t = it->second;
            if (!t.running && !t.told) {
                t.told = true;
                news.emplace_back(g != games.end() ? g->title : "A game", t.outcome);
            }
            if (g == games.end()) {
                if (t.running) ++it;
                else it = g_tries.erase(it);
                continue;
            }
            if (g->state == State::Ready && t.running) {
                g->state = State::Injecting;
            } else if (g->state == State::Ready && !t.outcome.ok) {
                g->state = State::Failed;
                g->detail = t.outcome.message;
            }
            ++it;
        }
    }
    for (const unsigned long pid : g_unloads.Update(games, GetTickCount64())) {
        for (const Game& g : games)
            if (g.pid == pid) Note(g.title + ": Unloaded");
    }
    for (const auto& [title, o] : news) {
        Note(title + ": " + o.message);
        if (!Shown() || GetForegroundWindow() != g_wnd) Bubble(o.ok ? "Gooseify is ready" : "Gooseify couldn't be loaded", o.message);
    }
    for (const unsigned long pid : g_auto.Due(games, g_view.settings.autoInject, (unsigned long long)(g_view.settings.autoDelay * 1000), GetTickCount64())) {
        StartInject(pid);
        for (Game& g : games)
            if (g.pid == pid) g.state = State::Injecting;
    }
    g_view.games = std::move(games);
}

// ---- The window ----

bool ClaimSingle(int waitMs) {
    for (;; waitMs -= 100) {
        g_single = CreateMutexW(nullptr, FALSE, L"Local\\GooseifyLauncher");
        if (g_single && GetLastError() != ERROR_ALREADY_EXISTS) return true;
        if (g_single) CloseHandle(g_single);
        g_single = nullptr;
        if (waitMs <= 0) return false;
        Sleep(100);
    }
}

void RestartAsAdmin() {
    const std::wstring self = ExePath();
    SHELLEXECUTEINFOW e{};
    e.cbSize = sizeof e;
    e.hwnd = g_wnd;
    e.lpVerb = L"runas";
    e.lpFile = self.c_str();
    e.lpParameters = L"--restarted";
    e.nShow = SW_SHOWNORMAL;
    if (ShellExecuteExW(&e)) g_quit = true;  // otherwise they said no to Windows' question
}

void Act(const Clicked& did) {
    if (did.settings) {
        SaveSettings(g_view.settings);
        if (g_view.settings.updateCheck) goose::updates::Start();
    }
    if (did.startWithWindows) {
        SetStartWithWindows(g_view.startWithWindows);
        g_view.startWithWindows = StartsWithWindows();  // it may not have worked
    }
    if (did.inject) {
        StartInject(did.inject);
        UpdateGames();
    }
    if (did.unload) {
        const Outcome o = Unload(did.unload);
        if (o.ok) {
            g_unloads.Asked(did.unload, GetTickCount64());
        } else {
            Note(o.message);
            MessageBoxW(g_wnd, Widen(o.message).c_str(), L"Gooseify", MB_OK | MB_ICONINFORMATION);
        }
        UpdateGames();
    }
    if (did.copyReport) {
        goose::crash::Guard("launcher: crash report", [] {
            ImGui::SetClipboardText(goose::report::Collect().c_str());
            g_view.reportCopied = true;
        });
    }
    if (did.openLogs) ShellExecuteW(g_wnd, L"open", goose::paths::DataDir().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    if (did.openReleases) ShellExecuteW(g_wnd, L"open", goose::updates::kReleasesPage, nullptr, nullptr, SW_SHOWNORMAL);
    if (did.restartAsAdmin) RestartAsAdmin();
}

// Windows without a graphics driver (remote desktop, some virtual machines) only takes small textures, and draws
// blocks for letters when the fonts don't fit in one. Smaller letters then.
void MakeFonts() {
    GLint most = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &most);
    for (float scale = g_scale;; scale *= 0.85f) {
        InitFonts(scale);
        unsigned char* pixels = nullptr;
        int w = 0, h = 0;
        ImGui::GetIO().Fonts->GetTexDataAsRGBA32(&pixels, &w, &h);
        if (most <= 0 || (std::max)(w, h) <= most || scale < 0.7f) return;
    }
}

void Render() {
    if (g_newFonts) {
        g_newFonts = false;
        ImGui_ImplOpenGL2_DestroyFontsTexture();
        MakeFonts();
        ImGui_ImplOpenGL2_CreateFontsTexture();
    }
    ImGui_ImplOpenGL2_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();
    const Clicked did = Draw(g_view);
    ImGui::Render();
    const ImVec2 size = ImGui::GetIO().DisplaySize;
    const ImVec4 bg = goose::ui::T().window;
    glViewport(0, 0, (int)size.x, (int)size.y);
    glClearColor(bg.x, bg.y, bg.z, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    ImGui_ImplOpenGL2_RenderDrawData(ImGui::GetDrawData());
    SwapBuffers(g_dc);
    Act(did);
}

SIZE WindowSize(float scale, UINT dpi) {
    RECT r{0, 0, (LONG)(kWidth * scale), (LONG)(kHeight * scale)};
    AdjustWindowRectExForDpi(&r, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, FALSE, 0, dpi);
    return {r.right - r.left, r.bottom - r.top};
}

LRESULT CALLBACK WndProc(HWND wnd, UINT msg, WPARAM w, LPARAM l) {
    if (g_taskbarCreated && msg == g_taskbarCreated) AddIcon();  // Explorer restarted
    if (ImGui::GetCurrentContext() && ImGui_ImplWin32_WndProcHandler(wnd, msg, w, l)) return 1;
    switch (msg) {
        case WM_CLOSE:
            if (g_view.settings.keepRunning) ShowWindow(wnd, SW_HIDE);
            else g_quit = true;
            return 0;
        case WM_DPICHANGED: {
            const RECT& r = *reinterpret_cast<const RECT*>(l);
            g_scale = HIWORD(w) / 96.f;
            g_newFonts = true;
            SetWindowPos(wnd, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        case WM_QUERYENDSESSION: return TRUE;
        case WM_ENDSESSION:
            if (w) g_quit = true;
            return 0;
        case kShow: ShowLauncher(); return 0;
        case kTray:
            if (LOWORD(l) == WM_LBUTTONUP || LOWORD(l) == NIN_BALLOONUSERCLICK) ShowLauncher();
            if (LOWORD(l) == WM_RBUTTONUP) TrayMenu();
            return 0;
        case WM_ERASEBKGND: return 1;
        default: return DefWindowProcW(wnd, msg, w, l);
    }
}

bool MakeWindow() {
    const HINSTANCE self = GetModuleHandleW(nullptr);
    WNDCLASSEXW c{};
    c.cbSize = sizeof c;
    c.style = CS_OWNDC;
    c.lpfnWndProc = WndProc;
    c.hInstance = self;
    c.hIcon = LoadIconW(self, MAKEINTRESOURCEW(1));
    c.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    c.lpszClassName = kClass;
    if (!RegisterClassExW(&c)) return false;
    g_wnd = CreateWindowExW(0, kClass, L"Gooseify", WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, CW_USEDEFAULT, CW_USEDEFAULT, 100, 100,
                            nullptr, nullptr, self, nullptr);
    if (!g_wnd) return false;
    const BOOL dark = TRUE;
    DwmSetWindowAttribute(g_wnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof dark);

    // Sized for its screen, smaller if that screen is, and in the middle.
    const UINT dpi = GetDpiForWindow(g_wnd);
    g_scale = dpi / 96.f;
    MONITORINFO mi{};
    mi.cbSize = sizeof mi;
    GetMonitorInfoW(MonitorFromWindow(g_wnd, MONITOR_DEFAULTTONEAREST), &mi);
    const RECT& a = mi.rcWork;
    SIZE size = WindowSize(g_scale, dpi);
    size.cy = (std::min)(size.cy, a.bottom - a.top);  // the page scrolls
    SetWindowPos(g_wnd, nullptr, a.left + (a.right - a.left - size.cx) / 2, a.top + (a.bottom - a.top - size.cy) / 2, size.cx, size.cy, SWP_NOZORDER | SWP_NOACTIVATE);

    g_dc = GetDC(g_wnd);
    PIXELFORMATDESCRIPTOR pfd{};
    pfd.nSize = sizeof pfd;
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    const int format = ChoosePixelFormat(g_dc, &pfd);
    if (!format || !SetPixelFormat(g_dc, format, &pfd)) return false;
    g_gl = wglCreateContext(g_dc);
    return g_gl && wglMakeCurrent(g_dc, g_gl);
}

int RunWindow(bool tray, bool restarted) {
    if (!ClaimSingle(restarted ? 5000 : 0)) {
        if (HWND other = FindWindowW(kClass, nullptr)) {
            DWORD pid = 0;
            GetWindowThreadProcessId(other, &pid);
            AllowSetForegroundWindow(pid);
            if (!tray) PostMessageW(other, kShow, 0, 0);
        }
        return 0;
    }
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    g_taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    g_view.settings = LoadSettings();
    g_view.startWithWindows = StartsWithWindows();
    if (!MakeWindow()) {
        MessageBoxW(nullptr, L"Gooseify couldn't open its window. Updating your graphics driver may help.\n\nUntil then: open Minecraft 1.8.9, then run Gooseify.exe --inject",
                    L"Gooseify", MB_OK | MB_ICONERROR);
        return 1;
    }
    ChangeWindowMessageFilterEx(g_wnd, kShow, MSGFLT_ALLOW, nullptr);  // from a second start, when this one is the administrator's
    if (g_taskbarCreated) ChangeWindowMessageFilterEx(g_wnd, g_taskbarCreated, MSGFLT_ALLOW, nullptr);

    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    ImGui_ImplWin32_InitForOpenGL(g_wnd);
    MakeFonts();
    ImGui_ImplOpenGL2_Init();
    AddIcon();
    DeleteOldCopies();
    if (g_view.settings.updateCheck) goose::updates::Start();
    UpdateGames();
    if (!tray) {
        Render();  // so it doesn't open white
        ShowLauncher();
    }

    ULONGLONG lookedAt = 0;
    while (!g_quit) {
        const ULONGLONG now = GetTickCount64();
        // Behind a game it draws once a second, and in the tray not at all.
        const DWORD wait = !Shown() ? 1000 : now < g_awakeUntil ? 15 : GetForegroundWindow() == g_wnd ? 250 : 1000;
        MsgWaitForMultipleObjectsEx(0, nullptr, wait, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) g_quit = true;
            if (msg.hwnd == g_wnd && msg.message != WM_TIMER) g_awakeUntil = GetTickCount64() + 400;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (g_quit) break;
        goose::crash::Guard("launcher", [&] {
            if (GetTickCount64() - lookedAt >= 1000) {
                lookedAt = GetTickCount64();
                UpdateGames();
                g_view.dllMissing = DllMissing();
                if (g_view.settings.updateCheck) goose::updates::KeepChecking();
                g_view.update = g_view.settings.updateCheck ? goose::updates::Found() : "";
            }
            if (Shown()) Render();
        });
    }

    NOTIFYICONDATAW icon = Icon();
    Shell_NotifyIconW(NIM_DELETE, &icon);
    ShowWindow(g_wnd, SW_HIDE);
    goose::http::Cancel();
    goose::updates::Stop();
    goose::http::Close();
    ImGui_ImplOpenGL2_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    wglMakeCurrent(nullptr, nullptr);
    wglDeleteContext(g_gl);
    ReleaseDC(g_wnd, g_dc);
    DestroyWindow(g_wnd);
    CloseHandle(g_single);
    return 0;
}

// ---- Without a window ----

void Say(const std::string& text) {
    const std::string line = text + "\r\n";
    DWORD written = 0;
    // Where the output goes when it's sent to a file or a pipe; else the terminal this was started from.
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (out && out != INVALID_HANDLE_VALUE && WriteFile(out, line.data(), (DWORD)line.size(), &written, nullptr)) return;
    if (!AttachConsole(ATTACH_PARENT_PROCESS) && GetLastError() != ERROR_ACCESS_DENIED) return;
    HANDLE console = CreateFileW(L"CONOUT$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (console == INVALID_HANDLE_VALUE) return;
    const std::wstring wide = Widen(line);
    WriteConsoleW(console, wide.c_str(), (DWORD)wide.size(), &written, nullptr);
    CloseHandle(console);
}

int InjectNow() {
    std::vector<Game> open;
    std::string why = "No Minecraft window found. Start the game first";
    for (const Game& g : FindGames()) {
        if (g.state == State::Ready || g.state == State::Loaded) open.push_back(g);
        if (g.state == State::WrongVersion) why = "That game is Minecraft " + g.detail + ". Gooseify only works in 1.8.9";
        if (g.state == State::Java32) why = "The game runs on 32-bit Java. Gooseify needs 64-bit Java";
        if (g.state == State::NeedsAdmin) why = "The game runs as administrator, so Gooseify has to as well";
    }
    if (open.size() > 1) why = "More than one game is open. Pick one in Gooseify's window";
    if (open.size() != 1) {
        Say(why);
        return 1;
    }
    DeleteOldCopies();
    const Outcome o = Inject(open[0].pid);
    Say(open[0].title + ": " + o.message);
    return o.ok ? 0 : 1;
}

}  // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    goose::crash::InstallTerminateHandler();
    int argc = 0;
    bool tray = false, inject = false, restarted = false;
    if (LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc)) {
        for (int i = 1; i < argc; ++i) {
            const std::wstring a = argv[i];
            tray |= a == L"--tray";
            inject |= a == L"--inject";
            restarted |= a == L"--restarted";
        }
        LocalFree(argv);
    }
    const int code = inject ? InjectNow() : RunWindow(tray, restarted);
    // Not `return`: that destroys our globals while an injection may still be waiting for a slow game and about
    // to use them. This ends its thread first. The game itself isn't affected.
    ExitProcess((UINT)code);
}
