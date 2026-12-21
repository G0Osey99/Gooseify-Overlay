#pragma once
#include <exception>

// Keeps a C++ exception in Gooseify from taking the game down, and records what happened.
namespace goose::crash {

// Logs a fatal error with a stack trace (module+offset per frame) if std::terminate is reached.
// MSVC keeps the terminate handler per thread, so every thread we run calls this.
void InstallTerminateHandler();

// Writes a line to the log when our own code, or a driver it called, crashes the game (a bad memory
// access and the like). The game still goes down; Java's own report says little about us.
void WatchNative(void* module);
void StopWatchingNative();

void LogException(const char* where, const std::exception* e);

// Runs f, logging and swallowing any exception. Returns false if one was thrown.
template <class F>
bool Guard(const char* where, F&& f) {
    try {
        f();
        return true;
    } catch (const std::exception& e) {
        LogException(where, &e);
    } catch (...) {
        LogException(where, nullptr);
    }
    return false;
}

}  // namespace goose::crash
