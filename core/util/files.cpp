#include "util/files.h"

#include <windows.h>

#include <ctime>
#include <fstream>
#include <iterator>

#include "util/log.h"
#include "util/paths.h"

namespace goose::files {

Read ReadAll(const std::filesystem::path& file, std::string& out, int waitMs) {
    for (int waited = 0;; waited += 50) {
        std::error_code ec;
        const auto status = std::filesystem::status(file, ec);
        if (status.type() == std::filesystem::file_type::not_found) return Read::Missing;
        std::ifstream in(file, std::ios::binary);
        if (in && status.type() != std::filesystem::file_type::directory) {
            out.assign(std::istreambuf_iterator<char>(in), {});
            if (!in.bad()) return Read::Ok;
        }
        if (waited >= waitMs) break;
        Sleep(50);
    }
    GLOG("%s can't be read right now", paths::Narrow(file.filename().wstring()).c_str());
    return Read::Busy;
}

void SetAside(const std::filesystem::path& file) {
    auto kept = file;
    kept.replace_extension("");
    kept += ".damaged-" + std::to_string((long long)std::time(nullptr)) + ".json";
    std::error_code ec;
    std::filesystem::rename(file, kept, ec);
    GLOG("%s makes no sense; %s", paths::Narrow(file.filename().wstring()).c_str(),
         ec ? "couldn't set it aside" : ("set aside as " + paths::Narrow(kept.filename().wstring())).c_str());
}

#ifdef _WIN32
Lock::Lock() {
    mutex_ = CreateMutexW(nullptr, FALSE, L"Local\\Gooseify.files");
    // A game that hangs or crashes with it mustn't stop this one from saving.
    if (mutex_ && WaitForSingleObject(mutex_, 500) == WAIT_TIMEOUT) {
        CloseHandle(mutex_);
        mutex_ = nullptr;
    }
}
Lock::~Lock() {
    if (!mutex_) return;
    ReleaseMutex(mutex_);
    CloseHandle(mutex_);
}
#else
Lock::Lock() = default;
Lock::~Lock() = default;
#endif

}  // namespace goose::files
