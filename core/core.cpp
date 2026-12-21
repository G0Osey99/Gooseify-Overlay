#include "core.h"

#include <atomic>

#include "config.h"
#include "game/jvm.h"
#include "game/log_watcher.h"
#include "render/hook.h"
#include "stats/hypixel.h"
#include "stats/encounters.h"
#include "stats/session.h"
#include "util/crash.h"
#include "util/log.h"

namespace goose {

namespace {
std::atomic<bool> g_unload{false};
}

void RequestUnload() { g_unload = true; }
bool UnloadRequested() { return g_unload; }

void Run(HMODULE self) {
    crash::InstallTerminateHandler();
    GLOG("---- Gooseify loaded ----");
    LoadConfig();
    stats::SetApiKey(Cfg().hypixelApiKey);
    encounters::Load();
    logwatch::SetPathOverride(Cfg().logPathOverride);

    if (!jvm::Init()) GLOG("no JavaVM found; is this really Minecraft?");
    stats::Start();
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
    }

    GLOG("unload: stopping threads");
    logwatch::Stop();
    session::Stop();
    stats::Stop();
    if (!render::SafeToFree()) {
        // Something still points at our window hook; freeing our code would crash the game.
        GLOG("---- Gooseify stopped (kept in memory: window hook still in use) ----");
        ExitThread(0);
    }
    GLOG("---- Gooseify unloaded ----");
    FreeLibraryAndExitThread(self, 0);
}

}  // namespace goose
