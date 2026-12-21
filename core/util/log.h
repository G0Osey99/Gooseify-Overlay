#pragma once

// Appends to %LOCALAPPDATA%\Gooseify\gooseify.log. Thread safe.
namespace goose::log {
void Write(const char* fmt, ...);
}

#define GLOG(...) ::goose::log::Write(__VA_ARGS__)
