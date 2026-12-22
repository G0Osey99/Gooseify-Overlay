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

// The frame test (Debug page): the game's frames before, with and after Gooseify, for the log. See frame_test.h.
void StartTest();                 // before the first frame
bool TestFrame(bool inFront);     // each frame, first. True: Gooseify should do nothing in this one
bool TestStarting();              // still timing the frames without Gooseify. From any thread
void TestUnloaded();              // Gooseify is out of the frame; time the ones that follow
bool TestDone();                  // no test, or its last part is over. From any thread
void Swapped(double ms);          // the driver's own part of the frame that just ended
double Clock();                   // milliseconds

std::string Summary();  // this minute so far

}  // namespace goose::perf
