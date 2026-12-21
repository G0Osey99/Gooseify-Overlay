#pragma once
#include <filesystem>
#include <string>

namespace goose::paths {
// %LOCALAPPDATA%\Gooseify, created on first use.
std::filesystem::path DataDir();

std::wstring Widen(const std::string& utf8);
std::string Narrow(const std::wstring& wide);
}  // namespace goose::paths
