#pragma once
#include <cwctype>
#include <string>

// What a game window's title says about its Minecraft version. Vanilla's reads "Minecraft 1.8.9", Lunar's
// "Lunar Client 1.8.9 (v2.16.1-2446/master)", newer games' "Minecraft* 1.21.4 - Multiplayer".
namespace launcher {

// The version, when the title names one that isn't 1.8.9; empty when it's 1.8.9 or can't be told.
inline std::wstring WrongVersion(const std::wstring& title) {
    std::wstring first;
    for (size_t i = 0; i < title.size();) {
        if (!std::iswdigit(title[i]) || (i && (std::iswalnum(title[i - 1]) || title[i - 1] == L'.'))) {  // "v2.16" is the client's own
            ++i;
            continue;
        }
        size_t end = i;
        while (end < title.size() && (std::iswdigit(title[end]) || (title[end] == L'.' && end + 1 < title.size() && std::iswdigit(title[end + 1])))) ++end;
        const std::wstring v = title.substr(i, end - i);
        if (v == L"1.8.9") return {};
        if (first.empty() && v.find(L'.') != std::wstring::npos) first = v;
        i = end;
    }
    // Only where the version has its known place: a server's or a modpack's title can hold any number.
    for (const wchar_t* name : {L"Minecraft ", L"Minecraft* ", L"Lunar Client "})
        if (!first.empty() && title.rfind(name + first, 0) == 0) return first;
    return {};
}

// Whether the title says it's 1.8.9. Auto-inject only touches those.
inline bool RightVersion(const std::wstring& title) {
    for (size_t at = title.find(L"1.8.9"); at != std::wstring::npos; at = title.find(L"1.8.9", at + 1)) {
        auto part = [&](size_t i) { return i < title.size() && (std::iswalnum(title[i]) || title[i] == L'.'); };
        if (!(at && part(at - 1)) && !part(at + 5)) return true;
    }
    return false;
}

}  // namespace launcher
