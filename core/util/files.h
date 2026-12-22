#pragma once
#include <filesystem>
#include <string>

// Reading Gooseify's own files. Two games can run at once and share them, so whoever saves takes the
// Lock, reads what's there and changes only its own part.
namespace goose::files {

enum class Read {
    Ok,
    Missing,  // there's no file: start from nothing
    Busy,     // there is one, but it can't be read right now. It must not be overwritten
};
// The whole file. One that's busy is tried again for up to waitMs.
Read ReadAll(const std::filesystem::path& file, std::string& out, int waitMs = 0);

// Moves a file that makes no sense out of the way, to "<name>.damaged-<time>.json", so what's in it can
// still be rescued.
void SetAside(const std::filesystem::path& file);

// Held while a file is read, changed and written back, so another game's change isn't lost.
class Lock {
public:
    Lock();
    ~Lock();
    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;

private:
    void* mutex_ = nullptr;
};

}  // namespace goose::files
