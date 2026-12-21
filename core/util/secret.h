#pragma once
#include <optional>
#include <string>

// API keys as they're kept in config.json: encrypted by Windows (DPAPI) for this Windows account, so
// the file is no use to anyone it's copied or sent to.
namespace goose::secret {

std::optional<std::string> Protect(const std::string& plain);  // base64
// Nothing if it can't be read: damaged, or from another PC or Windows account.
std::optional<std::string> Unprotect(const std::string& base64);

}  // namespace goose::secret
