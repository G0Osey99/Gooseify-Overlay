#pragma once
#include <string>

namespace goose::text {

// The first `max` bytes of UTF-8 text at most, without cutting a character in half: half of one can't
// be saved as JSON.
inline std::string Cut(std::string s, size_t max) {
    if (s.size() <= max) return s;
    while (max && ((unsigned char)s[max] & 0xC0) == 0x80) --max;
    s.resize(max);
    return s;
}

}  // namespace goose::text
