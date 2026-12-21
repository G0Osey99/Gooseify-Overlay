#include "game/parse.h"

#include <cctype>
#include <regex>
#include <unordered_set>

namespace goose::chat {

std::string StripColors(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        // '§' is 0xC2 0xA7 in UTF-8, followed by one format character.
        if ((unsigned char)s[i] == 0xC2 && i + 2 < s.size() && (unsigned char)s[i + 1] == 0xA7) {
            i += 2;
            continue;
        }
        out += s[i];
    }
    return out;
}

// Covers "[150✫] [MVP+] Name: hi", "Party > [VIP] Name: hi", "Guild > Name [TAG]: hi", "From [MVP+] Name: hi".
std::string ChatSender(const std::string& plain) {
    static const std::regex re(
        R"(^(?:(?:Party|Guild|Officer) > |From |To )?((?:\[[^\]]+\] )*)([A-Za-z0-9_]{1,16})(?: \[[^\]]+\])?: )");
    std::smatch m;
    if (!std::regex_search(plain, m, re)) return {};
    if (m[1].str().find("[NPC]") != std::string::npos) return {};
    // Server lines shaped like chat ("ONLINE: a, b" from /who, "Tip: ...").
    static const std::unordered_set<std::string> kServerWords = {"ONLINE", "Tip", "TIP", "Note", "NOTE", "Warning",
                                                                 "WARNING", "Hint", "Reminder", "Objective"};
    if (m[1].length() == 0 && kServerWords.count(m[2].str())) return {};
    return m[2].str();
}

bool PrivateChat(const std::string& plain) {
    for (const char* prefix : {"Party > ", "Guild > ", "Officer > ", "From ", "To "})
        if (plain.rfind(prefix, 0) == 0) return true;
    return false;
}

Place ClassifySidebar(const std::vector<std::string>& lines, std::string& serverId, const std::string& title) {
    static const std::regex team(R"(^[A-Z] (Red|Blue|Green|Yellow|Aqua|White|Pink|Gray): )");
    static const std::regex idLine(R"(^\d\d/\d\d/\d\d\s+([A-Za-z0-9]+))");
    bool teams = false, players = false, map = false;
    serverId.clear();
    for (const auto& l : lines) {
        std::smatch m;
        if (std::regex_search(l, team)) teams = true;
        if (l.rfind("Players: ", 0) == 0) players = true;
        if (l.rfind("Map: ", 0) == 0) map = true;
        if (serverId.empty() && std::regex_search(l, m, idLine)) serverId = m[1].str();
    }
    if (!title.empty() && title.find("BED WARS") == std::string::npos) teams = players = false;
    return lines.empty()    ? Place::Unknown
           : teams          ? Place::Game
           : players && map ? Place::Pregame
                            : Place::Hub;
}

char TeamColorCode(const std::string& formatted) {
    for (size_t i = 0; i + 2 < formatted.size(); ++i) {
        if ((unsigned char)formatted[i] != 0xC2 || (unsigned char)formatted[i + 1] != 0xA7) continue;
        const char c = (char)std::tolower((unsigned char)formatted[i + 2]);
        if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')) return c;
    }
    return 0;
}

char TeamLetter(const std::string& formatted) {
    const std::string s = StripColors(formatted);
    if (s.size() >= 3 && std::isupper((unsigned char)s[0]) && s[1] == ' ') return s[0];
    return 0;
}

bool TrapWentOff(const std::string& lower) {
    return lower.find("trap") != std::string::npos &&
           (lower.find("triggered") != std::string::npos || lower.find("set off") != std::string::npos) &&
           lower.find("purchased") == std::string::npos;
}

std::string TrapName(const std::string& lower) {
    // The four traps from the upgrades shop.
    static const std::pair<const char*, const char*> kTraps[] = {
        {"it's a trap", "It's a Trap! (blindness and slowness)"},
        {"counter-offensive", "Counter-Offensive Trap (your team gets speed)"},
        {"alarm", "Alarm Trap (invisible players revealed)"},
        {"miner fatigue", "Miner Fatigue Trap"},
    };
    std::string which;
    for (const auto& [key, name] : kTraps)
        if (lower.find(key) != std::string::npos) which = name;
    return which;
}

}  // namespace goose::chat
