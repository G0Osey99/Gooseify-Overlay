#include "util/crash.h"

#include <windows.h>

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
