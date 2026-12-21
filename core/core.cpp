#include "core.h"

#include "version.h"

#include <atomic>

#include "config.h"
#include "game/jvm.h"
#include "game/log_watcher.h"
#include "net/http.h"
#include "render/hook.h"
#include "stats/hypixel.h"
#include "stats/providers.h"
#include "stats/encounters.h"
#include "stats/notes.h"
#include "stats/session.h"
#include "util/crash.h"
#include "util/log.h"

namespace goose {

namespace {
std::atomic<bool> g_unload{false};
}

void RequestUnload() { g_unload = true; }
bool UnloadRequested() { return g_unload; }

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

void Run(HMODULE self) {
    HANDLE instance = ClaimInstance();
    if (!instance) FreeLibraryAndExitThread(self, 0);  // already loaded in this game
    crash::InstallTerminateHandler();
    GLOG("---- Gooseify %s loaded ----", GOOSE_VERSION);
    LoadConfig();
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

    if (render::Install()) {
        while (!g_unload) Sleep(100);
        // ImGui and the WndProc subclass are torn down on the game thread during the next frame.
        while (!render::ShutdownDone()) Sleep(50);
        GLOG("unload: removing render hook");
        render::Uninstall();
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
    http::Close();
    CloseHandle(instance);  // a fresh copy may load now
    if (!render::SafeToFree()) {
        // Something still points at our window hook; freeing our code would crash the game.
        GLOG("---- Gooseify stopped (kept in memory: window hook still in use) ----");
        ExitThread(0);
    }
    GLOG("---- Gooseify unloaded ----");
    FreeLibraryAndExitThread(self, 0);
}

}  // namespace goose
