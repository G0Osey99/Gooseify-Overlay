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

// Without the spaces, line ends and quotes that come along when a key is copied.
inline std::string Trim(const std::string& s) {
    static constexpr const char* kJunk = " \t\r\n\"'`";
    const size_t a = s.find_first_not_of(kJunk);
    return a == std::string::npos ? std::string() : s.substr(a, s.find_last_not_of(kJunk) - a + 1);
}

}  // namespace goose::text
