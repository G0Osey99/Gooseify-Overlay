#include <windows.h>

#include "core.h"
#include "util/threads.h"

BOOL APIENTRY DllMain(HMODULE self, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(self);
        // Never do real work inside DllMain (loader lock): hand off to a thread.
        HANDLE t = CreateThread(
            nullptr, 0, [](LPVOID p) -> DWORD { goose::Run(static_cast<HMODULE>(p)); return 0; }, self, 0, nullptr);
        if (t) CloseHandle(t);
    } else if (reason == DLL_PROCESS_DETACH && reserved) {
        // The game is exiting with Gooseify still loaded: our threads are already gone.
        goose::threads::ReleaseOnProcessExit();
    }
    return TRUE;
}
