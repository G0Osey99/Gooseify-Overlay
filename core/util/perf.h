#pragma once
#include <string>

// Times Gooseify's work in each frame. Slow frames are summed up in the log once a minute, and on the
// Debug page. All on the game thread.
namespace goose::perf {

void FrameStart();
void FrameEnd();

// Times a piece of the frame, until the end of the block. name: a literal. Not nested.
class Step {
public:
    explicit Step(const char* name);
    ~Step();
    Step(const Step&) = delete;
    Step& operator=(const Step&) = delete;

private:
    const char* name_;
    double from_;
};

std::string Summary();  // this minute so far

}  // namespace goose::perf
