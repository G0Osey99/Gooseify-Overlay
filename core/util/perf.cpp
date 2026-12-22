#include "util/perf.h"

#include <chrono>

#include "util/frame_log.h"
#include "util/log.h"

namespace goose::perf {

namespace {
FrameLog g_log;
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

std::string Summary() { return g_log.Line(); }

}  // namespace goose::perf
