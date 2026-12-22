#pragma once
// Just enough of <windows.h> for Gooseify's UI and stats code to build on macOS and Linux, for the
// preview renderer (tools/preview) and tests/state_tests.cpp. Never used for the real DLL.
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <thread>

typedef void* HMODULE;
typedef unsigned long DWORD;
typedef unsigned long long ULONGLONG;
inline void Sleep(DWORD ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
#define INVALID_FILE_ATTRIBUTES ((DWORD)-1)
#define _TRUNCATE ((size_t)-1)

unsigned long long GetTickCount64();  // defined by whoever uses this: a fixed "now" in tools/preview/stubs.cpp
inline DWORD GetFileAttributesW(const wchar_t*) { return INVALID_FILE_ATTRIBUTES; }
inline DWORD GetFileAttributesA(const char*) { return INVALID_FILE_ATTRIBUTES; }

template <size_t N>
inline int strncpy_s(char (&dst)[N], const char* src, size_t) {
    std::snprintf(dst, N, "%s", src);
    return 0;
}
inline int strncpy_s(char* dst, size_t n, const char* src, size_t) {
    std::snprintf(dst, n, "%s", src);
    return 0;
}
#define sscanf_s sscanf
inline time_t _mkgmtime(std::tm* tm) { return timegm(tm); }
inline int localtime_s(std::tm* out, const time_t* t) { return localtime_r(t, out) ? 0 : 1; }
