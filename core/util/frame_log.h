#pragma once
#include <algorithm>
#include <array>
#include <cstdio>
#include <string>

// Finds the frames that took much longer than the others, which an FPS counter averages away, and says
// whether Gooseify's part of them was to blame. Pure, so it can be tested; perf.h feeds it.
namespace goose::perf {

// How long frames took, kept as counts so the slowest few can be told from the average.
class FrameTimes {
public:
    void Add(double ms) {
        ++n_;
        total_ += ms;
        ++counts_[(size_t)std::clamp(ms / kStep, 0.0, (double)counts_.size() - 1)];
    }
    int Count() const { return n_; }
    double Average() const { return n_ ? total_ / n_ : 0; }
    // The slowest `part` of frames (0.01: one in a hundred) took this long or longer. At most 100 ms.
    double Slowest(double part) const {
        int left = std::max(1, (int)(n_ * part));
        for (size_t i = counts_.size(); i-- > 0;)
            if ((left -= counts_[i]) <= 0) return i * kStep;
        return 0;
    }

private:
    static constexpr double kStep = 0.05;
    std::array<int, 2000> counts_{};
    int n_ = 0;
    double total_ = 0;
};

class FrameLog {
public:
    // took: from this frame's start to the next one's. ours: Gooseify's part of it; step: the longest piece of that.
    void Add(double took, double ours, const char* step, double stepMs) {
        if (took > kLoadingMs) return;  // a world loading, or the window in the background
        usual_ = usual_ ? usual_ + (std::min(took, usual_ * 3) - usual_) * 0.02 : took;
        times_.Add(took);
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
        const int frames = times_.Count();
        if (!frames) return "no frames yet";
        char s[400];
        int n = snprintf(s, sizeof s, "%d frames, %.2f ms each, the slowest 1%% from %.2f ms; %d slow", frames, times_.Average(), times_.Slowest(0.01), slow_);
        if (slow_) n += snprintf(s + n, sizeof s - n, " (up to %.0f ms), %d of them because of Gooseify", worst_, slowOurs_);
        snprintf(s + n, sizeof s - n, ". Gooseify: %.2f ms a frame, at most %.1f ms (%s: %.1f ms)", oursTotal_ / frames, oursWorst_, step_, stepMs_);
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
    FrameTimes times_;
    int slow_ = 0, slowOurs_ = 0;
    double worst_ = 0, oursTotal_ = 0, oursWorst_ = 0, stepMs_ = 0;
    const char* step_ = "-";
};

}  // namespace goose::perf
