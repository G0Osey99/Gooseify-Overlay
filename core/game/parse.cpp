#include "game/parse.h"

#include <algorithm>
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

std::optional<PartyInvite> ReadPartyInvite(const std::string& plain) {
    static const std::regex re(
        R"(^\s*(?:\[[^\]]+\] )*(\w{1,16}) has invited you to join (?:their|(?:\[[^\]]+\] )*(\w{1,16})'s) party!\s*$)");
    for (size_t from = 0; from <= plain.size();) {
        const size_t end = (std::min)(plain.find('\n', from), plain.size());
        const std::string line = plain.substr(from, end - from);
        std::smatch m;
        if (std::regex_match(line, m, re)) return PartyInvite{m[1].str(), m[2].str()};
        from = end + 1;
    }
    return std::nullopt;
}

std::optional<std::string> LookupCommand(const std::string& typed) {
    static const std::regex command(R"(^\s*/gs(?:\s+(.*?))?\s*$)", std::regex::icase), name(R"(^\w{1,16}$)");
    std::smatch m;
    if (!std::regex_match(typed, m, command)) return std::nullopt;
    const std::string who = m[1].str();
    return std::regex_match(who, name) ? who : std::string();
}

bool PrivateChat(const std::string& plain) {
    for (const char* prefix : {"Party > ", "Guild > ", "Officer > ", "From ", "To "})
        if (plain.rfind(prefix, 0) == 0) return true;
    return false;
}

Sidebar ReadSidebar(const std::vector<std::string>& lines, const std::string& title) {
    using stats::GameMode;
    static const std::regex team(R"(^[A-Z] (Red|Blue|Green|Yellow|Aqua|White|Pink|Gray): )");
    static const std::regex idLine(R"(^\d\d/\d\d/\d\d\s+([A-Za-z0-9]+))");
    Sidebar out;
    if (lines.empty()) return out;
    bool teams = false, players = false, map = false;  // Bed Wars' teams; "Players: 3/8"; "Map: Lighthouse"
    bool left = false, opponent = false, clock = false, streaks = false;
    std::string modeLine;
    for (const auto& l : lines) {
        std::smatch m;
        if (std::regex_search(l, team)) teams = true;
        if (out.serverId.empty() && std::regex_search(l, m, idLine)) out.serverId = m[1].str();
        std::string s = l;
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)std::tolower(c); });
        s.erase(0, s.find_first_not_of(' '));
        auto starts = [&](const char* with) { return s.rfind(with, 0) == 0; };
        players |= starts("players: ");
        map |= starts("map: ");
        left |= starts("players left") || starts("teams left") || starts("next event");
        opponent |= starts("opponent");
        clock |= starts("time left");
        streaks |= starts("overall winstreak") || starts("mode winstreak");
        if (starts("mode: ")) modeLine = s.substr(6);
    }
    auto titled = [&](const char* with) { return title.find(with) != std::string::npos; };
    const int duel = stats::DuelTypeFrom(modeLine);
    const bool bedwars = titled("BED WARS"), skywars = titled("SKYWARS") || titled("SKY WARS");
    // A duel's title is DUELS or its type's ("SUMO"); its lines then say "Mode: Sumo Duel".
    if (titled("DUEL") || streaks || modeLine.find("duel") != std::string::npos || (duel && !bedwars && !skywars)) {
        out.mode = GameMode::Duels;
        out.duel = duel ? duel : stats::DuelTypeFrom(title);
        out.place = players && map                                        ? Place::Pregame
                    : opponent || clock || teams || !modeLine.empty()     ? Place::Game
                                                                          : Place::Hub;
    } else if (skywars) {
        out.mode = GameMode::SkyWars;
        out.place = left ? Place::Game : players && map ? Place::Pregame : Place::Hub;
    } else {
        const bool ours = bedwars || title.empty();
        out.place = ours && teams ? Place::Game : ours && players && map ? Place::Pregame : Place::Hub;
    }
    return out;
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
