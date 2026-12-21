#pragma once
#include <filesystem>
#include <string>

namespace goose::paths {
// %LOCALAPPDATA%\Gooseify, created on first use.
std::filesystem::path DataDir();

// Writes the whole file or nothing: a temp file next to it, then swapped in, so a crash or a full
// disk mid-write never leaves a half-written file. False if it couldn't (the old file stays).
bool WriteAtomic(const std::filesystem::path& file, const std::string& content);

std::wstring Widen(const std::string& utf8);
std::string Narrow(const std::wstring& wide);
}  // namespace goose::paths
