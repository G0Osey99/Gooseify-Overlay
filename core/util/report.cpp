#include "util/report.h"

#include <windows.h>

#include <chrono>
#include <filesystem>

#include "util/files.h"
#include "util/paths.h"
#include "version.h"

namespace goose::report {

namespace fs = std::filesystem;

std::string Collect() {
    std::string log, older;
    files::ReadAll(paths::DataDir() / L"gooseify.log", log);
    if (log.size() < 20'000 && files::ReadAll(paths::DataDir() / L"gooseify.old.log", older) == files::Read::Ok) log = older + log;

    // Java's newest report from the last day, if the game left one.
    std::string java;
    if (const std::string folder = GameFolder(log); !folder.empty()) {
        fs::path newest;
        fs::file_time_type at = fs::file_time_type::clock::now() - std::chrono::hours(24);
        std::error_code ec;
        for (fs::directory_iterator it(fs::path(paths::Widen(folder)), ec), end; !ec && it != end; it.increment(ec)) {
            const std::wstring name = it->path().filename().wstring();
            if (name.rfind(L"hs_err_pid", 0) != 0 || it->path().extension() != L".log") continue;
            std::error_code bad;
            const auto when = it->last_write_time(bad);
            if (!bad && when > at) at = when, newest = it->path();
        }
        if (!newest.empty()) files::ReadAll(newest, java);
    }
    return Build(GOOSE_VERSION, log, java);
}

}  // namespace goose::report
