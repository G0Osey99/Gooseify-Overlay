#pragma once
#include <string>

#include "util/frame_log.h"

// Times the game's frames before Gooseify does anything, with it, and after it's gone, so something it leaves
// behind shows up as a difference between the first and the last. Pure, so it can be tested; perf.h feeds it.
namespace goose::perf {

class FrameTest {
public:
    enum Stage { Off, Before, With, Waiting, After, Done };

    static constexpr double kSettleMs = 3000;    // skipped first: the game just came to the front, or we just loaded
    static constexpr double kMeasureMs = 10000;  // of frames with the game in front
    static constexpr double kGiveUpMs = 60000;

    void Begin() { Go(Before); }
    void Unloaded() { Go(stage_ == Off || stage_ == Before ? Done : After); }
    Stage Now() const { return stage_; }

    // Once a frame. swap: how long the last one waited to be handed to the driver.
    // Returns a line for the log when a stage ends, else nothing.
    std::string Frame(double now, bool inFront, double swap) {
        if (stage_ == Off || stage_ == Waiting || stage_ == Done) return "";
        if (!since_) since_ = now;
        const double took = last_ ? now - last_ : 0;
        last_ = inFront ? now : 0;
        if (!inFront) front_ = 0;
        else if (!front_) front_ = now;
        if (inFront && took && now - front_ > kSettleMs) {
            times_.Add(took);
            measured_ += took;
            swaps_ += swap;
        }
        if (measured_ < kMeasureMs && now - since_ < kGiveUpMs) return "";

        const char* name = stage_ == Before ? "before Gooseify" : stage_ == With ? "with Gooseify" : "after unloading";
        char s[200];
        if (times_.Count()) {
            snprintf(s, sizeof s, "%s: %.2f ms a frame, slowest 1%% from %.2f ms, slowest 0.1%% from %.2f ms, %.2f ms in the driver's swap",
                     name, times_.Average(), times_.Slowest(0.01), times_.Slowest(0.001), swaps_ / times_.Count());
        } else {
            snprintf(s, sizeof s, "%s: not measured, the game wasn't in front", name);
        }
        Go(stage_ == Before ? With : stage_ == With ? Waiting : Done);
        return s;
    }

private:
    void Go(Stage s) {
        *this = {};
        stage_ = s;
    }

    Stage stage_ = Off;
    double since_ = 0, front_ = 0, last_ = 0, measured_ = 0, swaps_ = 0;
    FrameTimes times_;
};

}  // namespace goose::perf
