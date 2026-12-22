#pragma once
#include <algorithm>
#include <cmath>

// Text colours that can be read: WCAG contrast, and lightening a colour until it has enough.
namespace goose::ui {

inline float Luminance(unsigned rgb) {
    auto channel = [](unsigned v) {
        const float c = (v & 0xFF) / 255.f;
        return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
    };
    return 0.2126f * channel(rgb >> 16) + 0.7152f * channel(rgb >> 8) + 0.0722f * channel(rgb);
}

inline float Contrast(unsigned a, unsigned b) {
    const float x = Luminance(a), y = Luminance(b);
    return ((std::max)(x, y) + 0.05f) / ((std::min)(x, y) + 0.05f);
}

// rgb, mixed with as little white as it takes to reach the ratio on that (dark) background.
inline unsigned Legible(unsigned rgb, unsigned background, float ratio = 4.5f) {
    unsigned out = rgb;
    for (int step = 0; step <= 20 && Contrast(out, background) < ratio; ++step) {
        out = 0;
        for (int shift = 16; shift >= 0; shift -= 8) {
            const float c = (float)(rgb >> shift & 0xFF);
            out |= (unsigned)std::lround(c + (255 - c) * step / 20.f) << shift;
        }
    }
    return out;
}

}  // namespace goose::ui
