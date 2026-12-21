#pragma once
#include <thread>

// Long-lived worker threads. On a normal unload each module stops and joins its own. When the game
// exits instead, Windows ends every thread first and then runs our global destructors, and a
// std::thread that still holds a thread calls std::terminate there, which crashes the game on exit.
// So each worker is registered here, and DllMain lets them all go when the process is ending.
namespace goose::threads {

void Track(std::thread* t);   // after creating it
void ReleaseOnProcessExit();  // DllMain, DLL_PROCESS_DETACH while the process is ending

}  // namespace goose::threads
