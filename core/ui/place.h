#pragma once
#include <vector>

// Where a panel goes when others are in its way. Nothing here draws, so the unit tests can run it.
namespace goose::ui::place {

struct Box {
    float x = 0, y = 0, w = 0, h = 0;
};
float Overlap(const Box& a, const Box& b);  // the area they share

// The place nearest `want` that's on a screen of w x h (`margin` from its edges) and clear of `taken`,
// `gap` apart. If nothing is clear, the place that covers the least. `avoid` (the game's chat) is only
// kept clear when that's not too far to go. want itself when it's already clear.
Box Apart(const Box& want, const std::vector<Box>& taken, const Box& avoid, float w, float h, float margin, float gap);

}  // namespace goose::ui::place
