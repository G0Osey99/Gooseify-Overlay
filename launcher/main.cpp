// Gooseify.exe: finds a running Minecraft window and loads gooseify.dll into it.
//
// The DLL is copied to %TEMP% under a unique name first, so you can rebuild
// while an older copy is still loaded in the game.

#include <windows.h>
#include <conio.h>
#include <fcntl.h>
#include <io.h>
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

#include "title.h"

namespace fs = std::filesystem;

struct GameWindow {
    DWORD pid;
    std::wstring title;
    std::wstring exe;
};

static std::wstring ProcessImage(DWORD pid) {
    std::wstring path;
    if (HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
        wchar_t buf[MAX_PATH];
        DWORD len = MAX_PATH;
        if (QueryFullProcessImageNameW(p, 0, buf, &len)) path.assign(buf, len);
        CloseHandle(p);
    }
    return path;
}

static BOOL CALLBACK CollectGameWindows(HWND hwnd, LPARAM lp) {
    auto* out = reinterpret_cast<std::vector<GameWindow>*>(lp);
    if (!IsWindowVisible(hwnd)) return TRUE;

    // LWJGL 2 (vanilla / OptiFine / Forge 1.8.9) or GLFW (Lunar, newer launchers).
    wchar_t cls[64]{};
    GetClassNameW(hwnd, cls, 64);
    if (wcscmp(cls, L"LWJGL") != 0 && wcscmp(cls, L"GLFW30") != 0) return TRUE;

    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    std::wstring exe = fs::path(ProcessImage(pid)).filename().wstring();
    if (_wcsicmp(exe.c_str(), L"javaw.exe") != 0 && _wcsicmp(exe.c_str(), L"java.exe") != 0) return TRUE;

    wchar_t title[256]{};
    GetWindowTextW(hwnd, title, 256);
    out->push_back({pid, title, exe});
    return TRUE;
}

// Deletes the copies earlier runs left in %TEMP%. One that's still loaded in a game can't be deleted,
// so it stays.
static void DeleteOldCopies(const fs::path& dir) {
    std::error_code ec;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        const std::wstring name = it->path().filename().wstring();
        if (name.rfind(L"gooseify_", 0) != 0 || it->path().extension() != L".dll") continue;
        std::error_code ignored;
        fs::remove(it->path(), ignored);
    }
}

enum class Result { Loaded, Failed, Slow };

static bool Running(const std::wstring& instance) {
    HANDLE m = OpenMutexW(SYNCHRONIZE, FALSE, instance.c_str());
    if (m) CloseHandle(m);
    return m != nullptr;
}

static Result Inject(DWORD pid, const std::wstring& dllPath) {
    HANDLE proc = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION | PROCESS_VM_OPERATION |
                                  PROCESS_VM_WRITE | PROCESS_VM_READ,
                              FALSE, pid);
    if (!proc) {
        std::wcerr << L"OpenProcess failed (" << GetLastError() << L"). Is the game running as admin?\n";
        return Result::Failed;
    }

    BOOL wow64 = FALSE;
    IsWow64Process(proc, &wow64);
    if (wow64) {
        std::wcerr << L"The game is running on 32-bit Java. Gooseify only supports 64-bit Java.\n";
        CloseHandle(proc);
        return Result::Failed;
    }

    const size_t bytes = (dllPath.size() + 1) * sizeof(wchar_t);
    void* remote = VirtualAllocEx(proc, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    bool ok = remote && WriteProcessMemory(proc, remote, dllPath.c_str(), bytes, nullptr);

    bool slow = false;
    if (ok) {
        auto loadLibrary = reinterpret_cast<LPTHREAD_START_ROUTINE>(
            GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "LoadLibraryW"));
        HANDLE thread = CreateRemoteThread(proc, nullptr, 0, loadLibrary, remote, 0, nullptr);
        ok = thread != nullptr;
        if (thread) {
            // A game that's still starting, or a virus scanner looking at the DLL, can hold this up.
            DWORD waited = WaitForSingleObject(thread, 15000);
            if (waited == WAIT_TIMEOUT) {
                std::wcout << L"\nThe game is slow to answer. Waiting up to a minute more... " << std::flush;
                waited = WaitForSingleObject(thread, 60000);
            }
            slow = waited != WAIT_OBJECT_0;
            DWORD exitCode = 0;  // low 32 bits of the HMODULE; 0 means LoadLibraryW failed
            if (!slow) GetExitCodeThread(thread, &exitCode);
            ok = exitCode != 0;
            CloseHandle(thread);
        }
    }

    if (remote && !slow) VirtualFreeEx(proc, remote, 0, MEM_RELEASE);  // the game still has to read it if it's slow
    CloseHandle(proc);
    return ok ? Result::Loaded : slow ? Result::Slow : Result::Failed;
}

static int Launch() {
    std::wcout << L"Gooseify is not affiliated with or endorsed by Hypixel.\n\n";
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    fs::path dll = fs::path(self).parent_path() / L"gooseify.dll";
    if (!fs::exists(dll)) {
        std::wcerr << L"gooseify.dll not found next to Gooseify.exe\n";
        return 1;
    }

    std::vector<GameWindow> games;
    EnumWindows(CollectGameWindows, reinterpret_cast<LPARAM>(&games));
    if (games.empty()) {
        std::wcerr << L"No Minecraft window found. Start the game first.\n";
        return 1;
    }

    size_t pick = 0;
    if (games.size() > 1) {
        for (size_t i = 0; i < games.size(); ++i)
            std::wcout << i + 1 << L") [" << games[i].pid << L"] " << games[i].title << L"\n";
        std::wcout << L"Which one? ";
        std::wcin >> pick;
        if (pick < 1 || pick > games.size()) return 1;
        --pick;
    }

    if (const std::wstring version = launcher::WrongVersion(games[pick].title); !version.empty()) {
        std::wcerr << L"That game is Minecraft " << version << L". Gooseify only works in 1.8.9, so nothing was loaded.\n";
        return 1;
    }

    // The DLL holds this name while it's loaded (see core.cpp).
    const std::wstring instance = L"Local\\Gooseify." + std::to_wstring(games[pick].pid);
    if (Running(instance)) {
        std::wcerr << L"Gooseify is already loaded in this game. Unload it first (in its menu, under About:\n"
                      L"Unload Gooseify), then run this again.\n";
        return 1;
    }

    DeleteOldCopies(fs::temp_directory_path());
    fs::path temp = fs::temp_directory_path() / (L"gooseify_" + std::to_wstring(GetTickCount64()) + L".dll");
    std::error_code ec;
    fs::copy_file(dll, temp, fs::copy_options::overwrite_existing, ec);
    if (ec) {
        std::wcerr << L"Couldn't copy the DLL to " << temp.wstring() << L"\n";
        return 1;
    }

    std::wcout << L"Injecting into " << games[pick].title << L" (pid " << games[pick].pid << L")... " << std::flush;
    const Result result = Inject(games[pick].pid, temp.wstring());
    if (result == Result::Slow) {
        std::wcout << L"no answer yet.\nGooseify may still load once the game gets to it. Give it a minute before trying again.\n";
        return 1;
    }
    bool running = false;  // the DLL is in; now it has to start
    for (int i = 0; result == Result::Loaded && !running && i < 50; ++i) {
        running = Running(instance);
        if (!running) Sleep(100);
    }
    if (!running) {
        std::wcout << L"failed.\nIf it keeps failing, see gooseify.log in %LOCALAPPDATA%\\Gooseify, and whether your virus scanner blocked it.\n";
        return 1;
    }
    std::wcout << L"done.\nPress Right Shift in the game to open the menu (or your own menu key, if you changed it).\n";
    return 0;
}

int wmain() {
    // Window titles can be in any language; without this, one such letter ends all output.
    _setmode(_fileno(stdout), _O_U16TEXT);
    _setmode(_fileno(stderr), _O_U16TEXT);
    const int code = Launch();
    // Started with a double-click, this window is ours alone and would close before anyone could read it.
    DWORD pids[2];
    if (GetConsoleProcessList(pids, 2) == 1) {
        std::wcout << L"\nPress any key to close this window." << std::flush;
        _getwch();
    }
    return code;
}
