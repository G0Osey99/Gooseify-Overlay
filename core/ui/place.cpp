#include "ui/place.h"

#include <algorithm>
#include <cmath>

namespace goose::ui::place {

float Overlap(const Box& a, const Box& b) {
    const float w = (std::min)(a.x + a.w, b.x + b.w) - (std::max)(a.x, b.x);
    const float h = (std::min)(a.y + a.h, b.y + b.h) - (std::max)(a.y, b.y);
    return w > 0 && h > 0 ? w * h : 0;
}

Box Apart(const Box& want, const std::vector<Box>& taken, const Box& avoid, float w, float h, float margin, float gap) {
    if (std::none_of(taken.begin(), taken.end(), [&](const Box& t) { return Overlap(want, t) > 0; })) return want;
    const float right = (std::max)(margin, w - margin - want.w), bottom = (std::max)(margin, h - margin - want.h);
    std::vector<float> xs = {want.x, margin, right}, ys = {want.y, margin, bottom};
    for (const Box& t : taken) {
        xs.push_back(t.x + t.w + gap);
        xs.push_back(t.x - gap - want.w);
        ys.push_back(t.y + t.h + gap);
        ys.push_back(t.y - gap - want.h);
    }
    const float area = (std::max)(1.f, want.w * want.h);
    Box best = want;
    float bestCost = 0;
    bool first = true;
    for (float x : xs)
        for (float y : ys) {
            const Box b{std::floor(std::clamp(x, margin, right)), std::floor(std::clamp(y, margin, bottom)), want.w, want.h};
            float covered = 0;
            for (const Box& t : taken) covered += Overlap(b, t);
            const float cost = covered / area * 100 * (w + h) + Overlap(b, avoid) / area * h * 0.5f + std::hypot(b.x - want.x, b.y - want.y);
            if (first || cost < bestCost) {
                best = b;
                bestCost = cost;
                first = false;
            }
        }
    return best;
}

}  // namespace goose::ui::place
