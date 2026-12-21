#include "game/log_watcher.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <mutex>
#include <thread>

#include "game/chat.h"
#include "game/parse.h"
#include "util/log.h"
#include "util/threads.h"
#include "util/crash.h"
#include "util/paths.h"

namespace fs = std::filesystem;

namespace goose::logwatch {

namespace {
std::mutex g_mu;
std::string g_activePath;
std::string g_override;
std::atomic<bool> g_running{false};
std::thread g_thread;

std::wstring Env(const wchar_t* name) {
    wchar_t buf[MAX_PATH]{};
    DWORD n = GetEnvironmentVariableW(name, buf, MAX_PATH);
    return n && n < MAX_PATH ? std::wstring(buf, n) : std::wstring();
}

// The most recently written latest.log among the places launchers keep it.
fs::path FindLog() {
    {
        std::lock_guard lock(g_mu);
        if (!g_override.empty()) return paths::Widen(g_override);
    }
    wchar_t cwd[MAX_PATH]{};
    GetCurrentDirectoryW(MAX_PATH, cwd);
    const fs::path appdata = Env(L"APPDATA"), home = Env(L"USERPROFILE");
    std::vector<fs::path> candidates = {
        fs::path(cwd) / L"logs" / L"latest.log",                                       // this game's own folder
        appdata / L".minecraft" / L"logs" / L"latest.log",                             // vanilla / OptiFine / Forge
        appdata / L".minecraft" / L"logs" / L"blclient" / L"minecraft" / L"latest.log",  // Badlion
        home / L".lunarclient" / L"offline" / L"multiver" / L"logs" / L"latest.log",   // older Lunar
    };
    // Current Lunar: one folder per version, e.g. .lunarclient\profiles\1.8\logs\latest.log
    std::error_code dirEc;
    for (const auto& profile : fs::directory_iterator(home / L".lunarclient" / L"profiles", dirEc))
        candidates.push_back(profile.path() / L"logs" / L"latest.log");
    // Another launcher's log may be there too, even newer than this game's. This game's own folder wins if
    // it has a log written since the game started; then any written since; then the newest.
    FILETIME started{}, unused{};
    GetProcessTimes(GetCurrentProcess(), &started, &unused, &unused, &unused);
    auto number = [](const FILETIME& t) { return (ULONGLONG)t.dwHighDateTime << 32 | t.dwLowDateTime; };
    fs::path best;
    ULONGLONG bestTime = 0;
    for (const auto& p : candidates) {
        WIN32_FILE_ATTRIBUTE_DATA info{};
        if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &info)) continue;
        const ULONGLONG written = number(info.ftLastWriteTime);
        if (&p == &candidates[0] && written >= number(started)) return p;
        if (best.empty() || written > bestTime) {
            best = p;
            bestTime = written;
        }
    }
    return best;
}

HANDLE Open(const fs::path& path) {
    return CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                       FILE_ATTRIBUTE_NORMAL, nullptr);
}

bool SameFile(HANDLE a, HANDLE b) {
    BY_HANDLE_FILE_INFORMATION x{}, y{};
    return GetFileInformationByHandle(a, &x) && GetFileInformationByHandle(b, &y) && x.dwVolumeSerialNumber == y.dwVolumeSerialNumber &&
           x.nFileIndexHigh == y.nFileIndexHigh && x.nFileIndexLow == y.nFileIndexLow;
}

void HandleLine(const std::string& raw) {
    static const std::string tag = "[CHAT] ";
    size_t at = raw.find(tag);
    if (at == std::string::npos) return;
    // Once the game's own chat is readable (M3), the log is only a fallback.
    if (chat::CurrentSource() == chat::Source::Log) chat::OnMessage(chat::FromLog(raw.substr(at + tag.size())));
}

void Loop() {
    fs::path path;
    HANDLE file = INVALID_HANDLE_VALUE;
    LONGLONG offset = 0;
    std::string partial;
    ULONGLONG lastSearch = 0;

    auto readNew = [&] {
        if (file == INVALID_HANDLE_VALUE) return;
        LARGE_INTEGER size{};
        GetFileSizeEx(file, &size);
        if (size.QuadPart < offset) offset = 0;  // the game started a new log
        while (size.QuadPart > offset) {
            char buf[16384];
            LARGE_INTEGER pos{};
            pos.QuadPart = offset;
            SetFilePointerEx(file, pos, nullptr, FILE_BEGIN);
            DWORD want = (DWORD)std::min<LONGLONG>(sizeof buf, size.QuadPart - offset), got = 0;
            if (!ReadFile(file, buf, want, &got, nullptr) || got == 0) break;
            offset += got;
            partial.append(buf, got);
            size_t nl;
            while ((nl = partial.find('\n')) != std::string::npos) {
                HandleLine(partial.substr(0, nl));
                partial.erase(0, nl + 1);
            }
        }
    };

    while (g_running) {
        // Look for a newer log every 10 s: you may have switched instances, and at midnight the game
        // moves its log away and starts another under the same name.
        if (GetTickCount64() - lastSearch > 10000) {
            lastSearch = GetTickCount64();
            const fs::path found = FindLog();
            if (!found.empty() && (found != path || file == INVALID_HANDLE_VALUE)) {
                if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
                path = found;
                file = Open(path);
                LARGE_INTEGER size{};
                if (file != INVALID_HANDLE_VALUE) GetFileSizeEx(file, &size);
                offset = size.QuadPart;  // only new lines from here on
                partial.clear();
                std::lock_guard lock(g_mu);
                g_activePath = paths::Narrow(path.wstring());
                GLOG("following %s", g_activePath.c_str());
            } else if (!found.empty()) {
                const HANDLE now = Open(path);
                if (now != INVALID_HANDLE_VALUE && !SameFile(now, file)) {
                    readNew();  // the old one's last lines
                    CloseHandle(file);
                    file = now;
                    offset = 0;
                    partial.clear();
                    GLOG("the game started a new log");
                } else if (now != INVALID_HANDLE_VALUE) {
                    CloseHandle(now);
                }
            }
        }
        readNew();
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
}
}  // namespace

void Start() {
    if (g_running.exchange(true)) return;
    g_thread = std::thread([] {
        crash::InstallTerminateHandler();
        while (g_running && !crash::Guard("log watcher", Loop)) Sleep(1000);  // restart after a logged error
    });
    threads::Track(&g_thread);
}

void Stop() {
    g_running = false;
    if (g_thread.joinable()) g_thread.join();
}

std::string ActivePath() {
    std::lock_guard lock(g_mu);
    return g_activePath;
}

void SetPathOverride(const std::string& path) {
    std::lock_guard lock(g_mu);
    g_override = path;
}

}  // namespace goose::logwatch
