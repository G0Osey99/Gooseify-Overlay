#include <windows.h>

#include "core.h"

BOOL APIENTRY DllMain(HMODULE self, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(self);
        // Never do real work inside DllMain (loader lock): hand off to a thread.
        HANDLE t = CreateThread(
            nullptr, 0, [](LPVOID p) -> DWORD { goose::Run(static_cast<HMODULE>(p)); return 0; }, self, 0, nullptr);
        if (t) CloseHandle(t);
    }
    return TRUE;
}
