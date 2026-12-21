#pragma once
// Just enough of <windows.h> for Gooseify's UI code to build on macOS and Linux, for the preview
// renderer (tools/preview). Never used for the real DLL.
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <ctime>

typedef void* HMODULE;
typedef unsigned long DWORD;
#define INVALID_FILE_ATTRIBUTES ((DWORD)-1)
#define _TRUNCATE ((size_t)-1)

unsigned long long GetTickCount64();  // tools/preview/stubs.cpp: a fixed "now"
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
