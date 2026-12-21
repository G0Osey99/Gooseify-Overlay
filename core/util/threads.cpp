#include "util/threads.h"

#include <atomic>

namespace goose::threads {

namespace {
// Plain array: nothing here may need destroying at exit.
std::thread* g_tracked[32];
std::atomic<int> g_count{0};
}  // namespace

void Track(std::thread* t) {
    for (int i = 0; i < g_count; ++i)
        if (g_tracked[i] == t) return;  // restarted after an unload/reload of the same module
    const int i = g_count.fetch_add(1);
    if (i < 32) g_tracked[i] = t;
}

void ReleaseOnProcessExit() {
    const int n = g_count < 32 ? g_count.load() : 32;
    for (int i = 0; i < n; ++i)
        if (g_tracked[i] && g_tracked[i]->joinable()) g_tracked[i]->detach();  // the thread is already gone
}

}  // namespace goose::threads
