#include "core.h"

#include "version.h"

#include <atomic>
#include <filesystem>
#include <string>

#include "config.h"
#include "game/jvm.h"
#include "game/log_watcher.h"
#include "net/http.h"
#include "net/updates.h"
#include "render/hook.h"
#include "stats/hypixel.h"
#include "stats/providers.h"
#include "stats/encounters.h"
#include "stats/notes.h"
#include "stats/session.h"
#include "util/crash.h"
#include "util/log.h"
#include "util/paths.h"
#include "util/perf.h"

namespace goose {

namespace {
std::atomic<bool> g_unload{false};
}

void RequestUnload() { g_unload = true; }
bool UnloadRequested() { return g_unload; }

// rundll32 rather than ShellExecute, which can pump messages: this is the game's thread.
void OpenPage(const wchar_t* url) {
    wchar_t system[MAX_PATH];
    if (!GetSystemDirectoryW(system, MAX_PATH)) return;
    const std::wstring exe = std::wstring(system) + L"\\rundll32.exe";
    std::wstring cmd = L"\"" + exe + L"\" url.dll,FileProtocolHandler " + url;
    STARTUPINFOW si{sizeof si};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        GLOG("couldn't open the browser (error %lu)", GetLastError());
        return;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
}

// One Gooseify per game: a second copy would hook rendering and input on top of the first.
// The launcher checks the same name before injecting.
HANDLE ClaimInstance() {
    wchar_t name[64];
    swprintf_s(name, L"Local\\Gooseify.%lu", GetCurrentProcessId());
    HANDLE m = CreateMutexW(nullptr, FALSE, name);
    if (m && GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(m);
        return nullptr;
    }
    return m;
}

// The launcher's Unload button sets this event.
HANDLE UnloadEvent() {
    wchar_t name[64];
    swprintf_s(name, L"Local\\Gooseify.Unload.%lu", GetCurrentProcessId());
    return CreateEventW(nullptr, TRUE, FALSE, name);
}

void Run(HMODULE self) {
    HANDLE instance = ClaimInstance();
    if (!instance) FreeLibraryAndExitThread(self, 0);  // already loaded in this game
    HANDLE unload = UnloadEvent();
    if (unload) ResetEvent(unload);
    crash::InstallTerminateHandler();
    GLOG("---- Gooseify %s loaded ----", GOOSE_VERSION);
    crash::WatchNative(self);  // after the first log line, which may start a new file
    std::error_code ec;
    GLOG("game folder: %s", paths::Narrow(std::filesystem::current_path(ec).wstring()).c_str());  // where Java leaves its crash reports
    crash::Guard("config", LoadConfig);

    auto unloadAsked = [&](DWORD waitMs) {
        if (!unload) Sleep(waitMs);
        else if (WaitForSingleObject(unload, waitMs) == WAIT_OBJECT_0) g_unload = true;
        return g_unload.load();
    };
    // The frame test times the game first with nothing of ours running, like it does again after unloading.
    if (Cfg().frameTest) perf::StartTest();
    const bool hooked = render::Install();
    while (hooked && perf::TestStarting() && !unloadAsked(100)) {
    }

    if (Cfg().updateCheck) updates::Start();
    stats::SetApiKey(Cfg().hypixelApiKey);
    stats::providers::ApplyConfig();
    encounters::Start();
    crash::Guard("notes", notes::Load);
    logwatch::SetPathOverride(Cfg().logPathOverride);

    if (!jvm::Init()) GLOG("no JavaVM found; is this really Minecraft?");
    stats::Start();
    stats::providers::Start();
    session::Start();
    logwatch::Start();

    if (hooked) {
        render::Begin();
        while (!g_unload) unloadAsked(100);
        // ImGui and the WndProc subclass are torn down on the game thread during the next frame.
        while (!render::ShutdownDone()) Sleep(50);
    } else {
        GLOG("render hook failed; unloading");
        g_unload = true;  // so nothing below waits out a rate limit
    }

    GLOG("unload: stopping threads");
    // Each on its own: one that fails to save mustn't stop the rest, or end the game.
    http::Cancel();
    crash::Guard("unload: log", logwatch::Stop);
    crash::Guard("unload: session", session::Stop);
    crash::Guard("unload: tag services", stats::providers::Stop);
    crash::Guard("unload: stats", stats::Stop);
    crash::Guard("unload: encounters", encounters::Stop);
    crash::Guard("unload: notes", notes::Flush);
    updates::Stop();
    http::Close();
    if (hooked) {
        // The frame test's last part, with everything of ours stopped. A game that's minimised may draw no frames.
        for (int i = 0; i < 700 && !perf::TestDone(); ++i) Sleep(100);
        GLOG("unload: removing render hook");
        render::Uninstall();
    }
    if (unload) CloseHandle(unload);
    CloseHandle(instance);  // a fresh copy may load now
    if (!render::SafeToFree()) {
        // Something still points at our window hook; freeing our code would crash the game.
        crash::StopWatchingNative();
        GLOG("---- Gooseify stopped (kept in memory: a hook is still in use) ----");
        ExitThread(0);
    }
    crash::StopWatchingNative();
    GLOG("---- Gooseify unloaded ----");
    FreeLibraryAndExitThread(self, 0);
}

}  // namespace goose
