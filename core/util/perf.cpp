#include "util/perf.h"

#include <atomic>
#include <chrono>

#include "util/frame_log.h"
#include "util/frame_test.h"
#include "util/log.h"

namespace goose::perf {

namespace {
FrameLog g_log;
FrameTest g_test;
std::atomic<bool> g_testDone{true};
std::atomic<bool> g_testStarting{false};
double g_swap = 0;
double g_start = 0, g_ours = 0;  // the current frame's
double g_since = 0;              // when g_log was last cleared
const char* g_step = "-";        // the longest step in it
double g_stepMs = 0;

double Now() {
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}
}  // namespace

void FrameStart() {
    const double now = Now();
    if (g_start) g_log.Add(now - g_start, g_ours, g_step, g_stepMs);
    if (!g_since) g_since = now;
    if (now - g_since > 60'000) {
        if (g_log.Slow()) GLOG("last minute: %s", g_log.Line().c_str());
        g_log.Clear();
        g_since = now;
    }
    g_start = now;
    g_ours = g_stepMs = 0;
    g_step = "-";
}

void FrameEnd() { g_ours = Now() - g_start; }

Step::Step(const char* name) : name_(name), from_(Now()) {}

Step::~Step() {
    const double took = Now() - from_;
    if (took > g_stepMs) g_stepMs = took, g_step = name_;
}

double Clock() { return Now(); }
void Swapped(double ms) { g_swap = ms; }

void StartTest() {
    g_test.Begin();
    g_testStarting = true;
    g_testDone = false;
    GLOG("frame test: stand still in the game; Gooseify starts once it has timed the frames without it");
}

bool TestFrame(bool inFront) {
    if (g_testDone) return false;
    const std::string line = g_test.Frame(Now(), inFront, g_swap);
    if (!line.empty()) GLOG("frame test, %s", line.c_str());
    if (g_test.Now() != FrameTest::Before) g_testStarting = false;
    if (g_test.Now() == FrameTest::Done) g_testDone = true;
    return g_test.Now() == FrameTest::Before;
}

void TestUnloaded() {
    if (g_testDone) return;
    g_test.Unloaded();
    g_testStarting = false;
    if (g_test.Now() == FrameTest::Done) g_testDone = true;
}

bool TestStarting() { return g_testStarting; }
bool TestDone() { return g_testDone; }

std::string Summary() { return g_log.Line(); }

}  // namespace goose::perf
