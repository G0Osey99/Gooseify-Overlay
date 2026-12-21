#include "util/log.h"

#include <cstdarg>
#include <cstdio>
#include <ctime>
#include <mutex>
#include <share.h>

#include "util/paths.h"

namespace goose::log {

void Write(const char* fmt, ...) {
    static std::mutex mu;
    static FILE* file = [] {
        // _SH_DENYWR: other programs can still read the log while the game is running.
        return _wfsopen((paths::DataDir() / L"gooseify.log").c_str(), L"a", _SH_DENYWR);
    }();
    if (!file) return;

    std::lock_guard lock(mu);
    std::time_t now = std::time(nullptr);
    std::tm tm{};
    localtime_s(&tm, &now);
    char stamp[32];
    std::strftime(stamp, sizeof stamp, "%H:%M:%S", &tm);
    std::fprintf(file, "[%s] ", stamp);

    va_list args;
    va_start(args, fmt);
    std::vfprintf(file, fmt, args);
    va_end(args);
    std::fputc('\n', file);
    std::fflush(file);
}

}  // namespace goose::log
