#include "util/crash.h"

#include <windows.h>

#include <atomic>
#include <cstdlib>
#include <mutex>
#include <string>

#include "util/log.h"
#include "util/paths.h"

namespace goose::crash {

namespace {
std::string Backtrace() {
    void* frames[32];
    const USHORT n = CaptureStackBackTrace(1, 32, frames, nullptr);
    std::string out;
    for (USHORT i = 0; i < n; ++i) {
        HMODULE mod = nullptr;
        wchar_t path[MAX_PATH] = L"?";
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           static_cast<LPCWSTR>(frames[i]), &mod);
        if (mod) GetModuleFileNameW(mod, path, MAX_PATH);
        std::wstring name = path;
        name = name.substr(name.find_last_of(L"\\/") + 1);
        char line[400];
        snprintf(line, sizeof line, "\n    %s+0x%llx", paths::Narrow(name).c_str(),
                 (unsigned long long)((char*)frames[i] - (char*)mod));
        out += line;
    }
    return out;
}

void OnTerminate() {
    std::string what = "no active exception";
    if (auto ex = std::current_exception()) {
        try {
            std::rethrow_exception(ex);
        } catch (const std::exception& e) {
            what = std::string("exception: ") + e.what();
        } catch (...) {
            what = "non-standard exception";
        }
    }
    GLOG("FATAL: std::terminate (%s), thread %lu. Stack:%s", what.c_str(), GetCurrentThreadId(), Backtrace().c_str());
    std::abort();
}
}  // namespace

namespace {
char* g_ours = nullptr;  // our module's start
HMODULE g_java = nullptr;
void* g_handler = nullptr;
HANDLE g_crashLog = INVALID_HANDLE_VALUE;
std::atomic<bool> g_crashed{false};

HMODULE ModuleOf(void* address) {
    HMODULE m = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<LPCWSTR>(address), &m);
    return m;
}

// Runs in a crashing thread, so it only uses its own buffer and file: no heap, and none of the log's locks.
LONG CALLBACK OnException(EXCEPTION_POINTERS* info) {
    const DWORD code = info->ExceptionRecord->ExceptionCode;
    const bool stackGone = code == EXCEPTION_STACK_OVERFLOW;
    if (code != EXCEPTION_ACCESS_VIOLATION && code != EXCEPTION_ILLEGAL_INSTRUCTION && code != EXCEPTION_IN_PAGE_ERROR &&
        code != EXCEPTION_INT_DIVIDE_BY_ZERO && code != EXCEPTION_PRIV_INSTRUCTION && !stackGone)
        return EXCEPTION_CONTINUE_SEARCH;
    // Java raises and handles these all the time in its own code: only ones in ours, or in a library while
    // we're on the stack, are crashes of ours. (Java's compiled code belongs to no module.)
    void* at = info->ExceptionRecord->ExceptionAddress;
    const HMODULE where = ModuleOf(at), ours = reinterpret_cast<HMODULE>(g_ours);
    // Out of the way first: Java waits for all its threads to come through here when it pauses them.
    if (!where || where == g_java) return EXCEPTION_CONTINUE_SEARCH;
    void* frames[24];
    const USHORT n = stackGone ? 0 : CaptureStackBackTrace(0, 24, frames, nullptr);
    if (where != ours) {
        bool called = false;
        for (USHORT i = 0; i < n; ++i) called |= ModuleOf(frames[i]) == ours;
        if (!called) return EXCEPTION_CONTINUE_SEARCH;
    }
    if (g_crashed.exchange(true)) return EXCEPTION_CONTINUE_SEARCH;
    static char text[2600];
    int len = snprintf(text, sizeof text, "Native error 0x%08lx in %s+0x%llx, thread %lu. If the game closed just then, this is why; Java's own report is hs_err_pid%lu.log, in the game's folder. Our frames:",
                       code, where == ours ? "gooseify" : "a library we called", (unsigned long long)((char*)at - (char*)where),
                       GetCurrentThreadId(), GetCurrentProcessId());
    for (USHORT i = 0; i < n && len < (int)sizeof text - 40; ++i)
        if (ModuleOf(frames[i]) == ours) len += snprintf(text + len, sizeof text - len, " +0x%llx", (unsigned long long)((char*)frames[i] - g_ours));
    text[len++] = '\n';
    DWORD written = 0;
    WriteFile(g_crashLog, text, (DWORD)len, &written, nullptr);
    return EXCEPTION_CONTINUE_SEARCH;
}
}  // namespace

void WatchNative(void* module) {
    g_ours = static_cast<char*>(module);
    g_java = GetModuleHandleW(L"jvm.dll");
    g_crashLog = CreateFileW((paths::DataDir() / L"gooseify.log").c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                             nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (g_crashLog != INVALID_HANDLE_VALUE) g_handler = AddVectoredExceptionHandler(0, OnException);
}

void StopWatchingNative() {
    if (g_handler) RemoveVectoredExceptionHandler(g_handler);
    g_handler = nullptr;
    if (g_crashLog != INVALID_HANDLE_VALUE) CloseHandle(g_crashLog);
    g_crashLog = INVALID_HANDLE_VALUE;
}

void InstallTerminateHandler() { std::set_terminate(OnTerminate); }

void LogException(const char* where, const std::exception* e) {
    // A recurring error (e.g. once per frame) is logged once, then summarised every 30 s.
    static std::mutex mu;
    static std::string last;
    static unsigned long long lastAt = 0;
    static int repeats = 0;
    const std::string msg = std::string(where) + ": " + (e ? e->what() : "non-standard exception");
    const unsigned long long now = GetTickCount64();
    std::lock_guard lock(mu);
    if (msg == last && now - lastAt < 30'000) {
        ++repeats;
        return;
    }
    if (repeats) GLOG("  (previous error repeated %d more times)", repeats);
    GLOG("error in %s (recovered)", msg.c_str());
    last = msg;
    lastAt = now;
    repeats = 0;
}

}  // namespace goose::crash
