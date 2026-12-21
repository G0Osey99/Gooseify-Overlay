#include "util/log.h"

#include <cstdarg>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <mutex>
#include <share.h>

#include "util/paths.h"

namespace goose::log {

void Write(const char* fmt, ...) {
    static std::mutex mu;
    static FILE* file = [] {
        // _SH_DENYWR: other programs can still read the log while the game is running.
        // Past 2 MB, keep one previous log and start a new one.
        const auto path = paths::DataDir() / L"gooseify.log";
        std::error_code ec;
        if (std::filesystem::file_size(path, ec) > 2'000'000 && !ec)
            std::filesystem::rename(path, paths::DataDir() / L"gooseify.old.log", ec);
        return _wfsopen(path.c_str(), L"a", _SH_DENYNO);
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
