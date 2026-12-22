#pragma once
#include <algorithm>
#include <cstdio>
#include <string>

// Finds the frames that took much longer than the others, which an FPS counter averages away, and says
// whether Gooseify's part of them was to blame. Pure, so it can be tested; perf.h feeds it.
namespace goose::perf {

class FrameLog {
public:
    // took: from this frame's start to the next one's. ours: Gooseify's part of it; step: the longest piece of that.
    void Add(double took, double ours, const char* step, double stepMs) {
        if (took > kLoadingMs) return;  // a world loading, or the window in the background
        usual_ = usual_ ? usual_ + (std::min(took, usual_ * 3) - usual_) * 0.02 : took;
        ++frames_;
        total_ += took;
        oursTotal_ += ours;
        if (ours > oursWorst_) oursWorst_ = ours, step_ = step, stepMs_ = stepMs;
        if (took < usual_ * 2 || took < usual_ + 6) return;
        ++slow_;
        worst_ = std::max(worst_, took);
        slowOurs_ += ours * 2 > took - usual_;  // without it, the frame would have been about half as late, or less
    }

    int Slow() const { return slow_; }
    int SlowOurs() const { return slowOurs_; }

    // One line on everything since the last Clear.
    std::string Line() const {
        if (!frames_) return "no frames yet";
        char s[300];
        int n = snprintf(s, sizeof s, "%d frames, %.1f ms each; %d slow", frames_, total_ / frames_, slow_);
        if (slow_) n += snprintf(s + n, sizeof s - n, " (up to %.0f ms), %d of them because of Gooseify", worst_, slowOurs_);
        snprintf(s + n, sizeof s - n, ". Gooseify: %.2f ms a frame, at most %.1f ms (%s: %.1f ms)", oursTotal_ / frames_, oursWorst_, step_, stepMs_);
        return s;
    }

    void Clear() {
        const double usual = usual_;
        *this = {};
        usual_ = usual;
    }

private:
    static constexpr double kLoadingMs = 1000;
    double usual_ = 0;  // a typical frame lately
    int frames_ = 0, slow_ = 0, slowOurs_ = 0;
    double total_ = 0, worst_ = 0, oursTotal_ = 0, oursWorst_ = 0, stepMs_ = 0;
    const char* step_ = "-";
};

}  // namespace goose::perf
