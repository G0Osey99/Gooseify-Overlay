#include "inject.h"

#include <windows.h>
#include <tlhelp32.h>

#include <filesystem>
#include <map>
#include <mutex>

#include "title.h"
#include "util/paths.h"

namespace launcher {

namespace fs = std::filesystem;
using goose::paths::Narrow;

namespace {
constexpr DWORD kRights = PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION | PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ;

// These names are the DLL's own (core/core.cpp).
std::wstring InstanceName(DWORD pid) { return L"Local\\Gooseify." + std::to_wstring(pid); }
std::wstring UnloadName(DWORD pid) { return L"Local\\Gooseify.Unload." + std::to_wstring(pid); }

fs::path OurDll() {
    wchar_t self[32768];
    const DWORD n = GetModuleFileNameW(nullptr, self, 32768);
    return fs::path(std::wstring(self, n)).parent_path() / L"gooseify.dll";
}

std::wstring ExeName(DWORD pid) {
    std::wstring name;
    if (HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
        wchar_t buf[1024];
        DWORD len = 1024;
        if (QueryFullProcessImageNameW(p, 0, buf, &len)) name = fs::path(std::wstring(buf, len)).filename().wstring();
        CloseHandle(p);
    }
    return name;
}

BOOL CALLBACK CollectWindow(HWND hwnd, LPARAM lp) {
    auto& out = *reinterpret_cast<std::vector<Game>*>(lp);
    if (!IsWindowVisible(hwnd)) return TRUE;
    // LWJGL 2 (vanilla / OptiFine / Forge 1.8.9) or GLFW (Lunar, newer launchers).
    wchar_t cls[64]{};
    GetClassNameW(hwnd, cls, 64);
    if (wcscmp(cls, L"LWJGL") != 0 && wcscmp(cls, L"GLFW30") != 0) return TRUE;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    for (const Game& g : out)
        if (g.pid == pid) return TRUE;  // one game, two windows
    const std::wstring exe = ExeName(pid);
    if (_wcsicmp(exe.c_str(), L"javaw.exe") != 0 && _wcsicmp(exe.c_str(), L"java.exe") != 0) return TRUE;

    wchar_t title[256]{};
    GetWindowTextW(hwnd, title, 256);
    Game g;
    g.pid = pid;
    g.title = title[0] ? Narrow(title) : "Minecraft";
    g.knownVersion = RightVersion(title);
    if (Loaded(pid)) {
        g.state = State::Loaded;
    } else if (const std::wstring version = WrongVersion(title); !version.empty()) {
        g.state = State::WrongVersion;
        g.detail = Narrow(version);
    } else if (HANDLE p = OpenProcess(kRights, FALSE, pid)) {
        BOOL wow64 = FALSE;
        if (IsWow64Process(p, &wow64) && wow64) g.state = State::Java32;
        CloseHandle(p);
    } else if (GetLastError() == ERROR_ACCESS_DENIED) {
        g.state = State::NeedsAdmin;
    }
    out.push_back(g);
    return TRUE;
}

bool HasModule(DWORD pid, const std::wstring& path) {
    HANDLE snap = INVALID_HANDLE_VALUE;
    for (int i = 0; i < 5 && snap == INVALID_HANDLE_VALUE; ++i) {  // Windows asks to try again while the game is loading things
        snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, pid);
        if (snap == INVALID_HANDLE_VALUE && GetLastError() != ERROR_BAD_LENGTH) return false;
    }
    if (snap == INVALID_HANDLE_VALUE) return false;
    bool found = false;
    MODULEENTRY32W m{};
    m.dwSize = sizeof m;
    for (BOOL more = Module32FirstW(snap, &m); more && !found; more = Module32NextW(snap, &m)) found = _wcsicmp(m.szExePath, path.c_str()) == 0;
    CloseHandle(snap);
    return found;
}

enum class Load { Ok, Refused, Slow };

// A game that hasn't answered yet still will: asking it a second time would load the DLL twice, and unloading
// would then leave it in. So the next try waits for the first one's answer.
std::mutex g_slowMu;
std::map<DWORD, HANDLE> g_slow;  // by game: the thread that's loading the DLL in it

HANDLE TakeSlow(DWORD pid) {
    std::lock_guard lock(g_slowMu);
    const auto it = g_slow.find(pid);
    if (it == g_slow.end()) return nullptr;
    const HANDLE thread = it->second;
    g_slow.erase(it);
    if (GetProcessIdOfThread(thread) == pid && WaitForSingleObject(thread, 0) == WAIT_TIMEOUT) return thread;
    CloseHandle(thread);  // it has answered since, or that game has closed
    return nullptr;
}

// Waits for the game to load the DLL. Takes the handle.
Load WaitForLoad(DWORD pid, HANDLE thread) {
    // A game that's still starting, or a virus scanner looking at the DLL, can hold this up.
    if (WaitForSingleObject(thread, 75'000) != WAIT_OBJECT_0) {
        std::lock_guard lock(g_slowMu);
        g_slow[pid] = thread;
        return Load::Slow;
    }
    DWORD module = 0;  // low 32 bits of the HMODULE; 0 means LoadLibraryW failed
    GetExitCodeThread(thread, &module);
    CloseHandle(thread);
    return module ? Load::Ok : Load::Refused;
}

// Has the game call LoadLibraryW on the DLL.
Load LoadInto(DWORD pid, HANDLE proc, const std::wstring& dll) {
    const size_t bytes = (dll.size() + 1) * sizeof(wchar_t);
    void* remote = VirtualAllocEx(proc, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!remote) return Load::Refused;
    Load result = Load::Refused;
    if (WriteProcessMemory(proc, remote, dll.c_str(), bytes, nullptr)) {
        const auto loadLibrary = reinterpret_cast<LPTHREAD_START_ROUTINE>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "LoadLibraryW")));
        if (HANDLE thread = CreateRemoteThread(proc, nullptr, 0, loadLibrary, remote, 0, nullptr)) result = WaitForLoad(pid, thread);
    }
    if (result != Load::Slow) VirtualFreeEx(proc, remote, 0, MEM_RELEASE);  // the game still has to read it if it's slow
    return result;
}
}  // namespace

bool Loaded(unsigned long pid) {
    if (HANDLE m = OpenMutexW(SYNCHRONIZE, FALSE, InstanceName(pid).c_str())) {
        CloseHandle(m);
        return true;
    }
    return GetLastError() == ERROR_ACCESS_DENIED;  // it's there, in a game run as administrator
}

std::vector<Game> FindGames() {
    std::vector<Game> games;
    EnumWindows(CollectWindow, reinterpret_cast<LPARAM>(&games));
    return games;
}

bool DllMissing() {
    std::error_code ec;
    return !fs::exists(OurDll(), ec);
}

Outcome Inject(unsigned long pid) {
    if (Loaded(pid)) return {true, "Gooseify is already loaded in this game"};
    if (DllMissing()) return {false, "gooseify.dll isn't next to Gooseify.exe. Unzip everything again, and check your virus scanner"};
    // Straight from our own folder. (Copies in %TEMP% under changing names are what malware does.)
    const std::wstring dll = OurDll().wstring();

    HANDLE proc = OpenProcess(kRights | SYNCHRONIZE, FALSE, pid);
    if (!proc) return {false, GetLastError() == ERROR_ACCESS_DENIED ? "The game runs as administrator, so Gooseify has to as well" : "The game has closed"};
    BOOL wow64 = FALSE;
    if (IsWow64Process(proc, &wow64) && wow64) {
        CloseHandle(proc);
        return {false, "The game runs on 32-bit Java. Gooseify needs 64-bit Java"};
    }
    // One that was just unloaded takes a moment to leave the game. While it's there, loading it again does nothing.
    const HANDLE loading = TakeSlow(pid);
    bool left = loading != nullptr;
    for (int i = 0; !left && i < 30; ++i) {
        left = !HasModule(pid, dll);
        if (!left) Sleep(100);
    }
    if (!left) {
        CloseHandle(proc);
        return {false, "An unloaded Gooseify is still in this game's memory. Restart the game to load it again"};
    }
    const Load load = loading ? WaitForLoad(pid, loading) : LoadInto(pid, proc, dll);
    bool running = false, closed = false;  // the DLL is in; now it has to start
    for (int i = 0; load == Load::Ok && !running && !closed && i < 100; ++i) {
        running = Loaded(pid);
        if (!running) closed = WaitForSingleObject(proc, 100) == WAIT_OBJECT_0;
    }
    closed = closed || WaitForSingleObject(proc, 0) == WAIT_OBJECT_0;
    CloseHandle(proc);
    if (closed) return {false, "The game closed"};
    if (running) return {true, "Loaded. Press Right Shift in the game, or your own menu key"};
    if (load == Load::Slow) return {false, "The game hasn't answered. Gooseify may still load once it does, so give it a minute"};
    if (load == Load::Ok) return {false, "Gooseify got in but didn't start. The log says why"};
    return {false, "The game refused gooseify.dll. Check whether your virus scanner blocked it"};
}

Outcome Unload(unsigned long pid) {
    HANDLE e = OpenEventW(EVENT_MODIFY_STATE, FALSE, UnloadName(pid).c_str());
    if (!e) return {false, "Couldn't reach it from here. Unload it in the game: Gooseify's menu, About"};
    const bool ok = SetEvent(e) != FALSE;
    CloseHandle(e);
    return {ok, ok ? "Unloading" : "Couldn't reach it from here. Unload it in the game: Gooseify's menu, About"};
}

void DeleteOldCopies() {
    std::error_code ec;
    for (fs::directory_iterator it(fs::temp_directory_path(ec), ec), end; !ec && it != end; it.increment(ec)) {
        const std::wstring name = it->path().filename().wstring();
        if (name.rfind(L"gooseify_", 0) != 0 || it->path().extension() != L".dll") continue;
        std::error_code ignored;
        fs::remove(it->path(), ignored);  // one that's still loaded in a game can't be deleted, so it stays
    }
}

}  // namespace launcher
