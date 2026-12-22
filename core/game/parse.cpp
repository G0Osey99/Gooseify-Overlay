#include "game/parse.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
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
        R"(^(?:(?:Party|Guild|Officer|Team|TEAM) > |From |To )?((?:\[[^\]]+\] )*)([A-Za-z0-9_]{1,16})(?: \[[^\]]+\])?: )");
    std::smatch m;
    if (!std::regex_search(plain, m, re)) return {};
    if (m[1].str().find("[NPC]") != std::string::npos) return {};
    // Server lines shaped like chat ("ONLINE: a, b" from /who, "Tip: ...").
    static const std::unordered_set<std::string> kServerWords = {"ONLINE", "Tip", "TIP", "Note", "NOTE", "Warning",
                                                                 "WARNING", "Hint", "Reminder", "Objective",
                                                                 "Winner", "Winners", "WINNER", "Kills", "Leader", "Team", "Teams",
                                                                 "Discord", "Website", "Store", "Forums", "Map", "Mode", "Players",
                                                                 "Server", "Time", "Rewards", "Damage", "Health", "Moderators",
                                                                 "Members", "Reason", "Link", "Click", "Friends", "https", "http"};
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

std::string SidebarText(const std::string& line) {
    std::string s = StripColors(line);
    for (const auto& [mark, as] : {std::pair{"\xE2\x9C\x93", "+"}, {"\xE2\x9C\x94", "+"}, {"\xE2\x9C\x97", "x"}, {"\xE2\x9C\x98", "x"}})
        for (size_t at; (at = s.find(mark)) != std::string::npos;) s.replace(at, 3, as);
    std::erase_if(s, [](char c) { return (unsigned char)c >= 0x80; });
    return s;
}

namespace {
// Bed Wars' timetable. The next event says which tiers the generators are at, and how long the game has run.
const struct Event {
    const char* name;
    int at;  // seconds into the game
    int diamond, emerald;  // the tiers until then
} kEvents[] = {{"Diamond II", 360, 1, 1},   {"Emerald II", 720, 2, 1}, {"Diamond III", 1080, 2, 2},  {"Emerald III", 1440, 3, 2},
               {"Bed Gone", 1800, 3, 3}, {"Sudden Death", 2400, 3, 3}, {"Game End", 3000, 3, 3}};
}  // namespace

Sidebar ReadSidebar(const std::vector<std::string>& lines, const std::string& title) {
    using stats::GameMode;
    static const std::regex team(R"(^([A-Z]) (?:Red|Blue|Green|Yellow|Aqua|White|Pink|Gray): *(\+|x|\d+)?( +YOU)?)");
    static const std::regex event(R"(^ *([A-Za-z]+ [A-Za-z]+) in (\d+):(\d\d))");
    static const std::regex idLine(R"(^\d\d/\d\d/\d\d\s+([A-Za-z0-9]+))");
    Sidebar out;
    if (lines.empty()) return out;
    static const std::regex anyTeam(R"(^[A-Z] ?[^:0-9]{2,16}: ?)"), counted(R"(^[^:]{3,16}: ?\d+/(\d+)$)");
    bool teams = false, players = false, map = false;  // Bed Wars' teams; "Players: 3/8"; "Map: Lighthouse"
    int most = 0, like = 0;  // the most players the lobby takes; lines shaped like a team's in any language
    bool left = false, opponent = false, clock = false, streaks = false;
    std::string modeLine;
    for (const auto& l : lines) {
        std::smatch m;
        if (std::regex_search(l, m, team)) {
            teams = true, ++out.teams;
            const std::string state = m[2].str();
            if (!state.empty()) out.beds.push_back({l[0], state == "+", std::isdigit((unsigned char)state[0]) ? std::atoi(state.c_str()) : 0, m[3].matched});
        }
        out.dream |= l.find("[D]") != std::string::npos;
        out.privateGame |= l.find("[P]") != std::string::npos;
        like += std::regex_search(l, anyTeam) && l.size() > 1 && l[1] == ' ';
        if (std::regex_match(l, m, counted)) most = std::atoi(m[1].str().c_str());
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
        int before = 0;  // when the event before this one was
        for (const auto& e : kEvents) {
            std::string named = std::string(e.name) + " in";
            std::transform(named.begin(), named.end(), named.begin(), [](unsigned char c) { return (char)std::tolower(c); });
            if (starts(named.c_str())) {
                out.diamondTier = e.diamond, out.emeraldTier = e.emerald;
                if (std::regex_search(l, m, event)) {
                    out.event = e.name;
                    out.eventIn = std::atoi(m[2].str().c_str()) * 60 + std::atoi(m[3].str().c_str());
                    // Further off than it can be: a private game with a timetable of its own.
                    if (out.eventIn <= e.at - before) out.gameTime = e.at - out.eventIn;
                }
            }
            before = e.at;
        }
    }
    auto titled = [&](const char* with) { return title.find(with) != std::string::npos; };
    const int duel = stats::DuelTypeFrom(modeLine);
    const bool bedwars = titled("BED WARS"), skywars = titled("SKYWARS") || titled("SKY WARS");
    // A duel's title is DUELS or its type's ("SUMO"); its lines then say "Mode: Sumo Duel".
    if (titled("DUEL") || streaks || modeLine.find("duel") != std::string::npos || (duel && (title.empty() || stats::DuelTypeFrom(title)) && !bedwars && !skywars)) {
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
        out.teamMode = out.place == Place::Pregame && (modeLine.empty() ? most > 8 : modeLine.find("solo") == std::string::npos);
        out.foreign = bedwars && out.place == Place::Hub && !players && like >= 2;
        if (out.place == Place::Pregame) {
            out.bedwars = stats::BedwarsModeFrom(modeLine);
            out.dream |= !modeLine.empty() && !out.bedwars;
        }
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

std::string Sendable(const std::string& utf8) {
    std::string out;
    for (size_t i = 0; i < utf8.size();) {
        const unsigned char c = utf8[i];
        const size_t n = c < 0x80 ? 1 : c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : 2;
        const std::string one = utf8.substr(i, n);
        i += n;
        const bool bad = c < 0x20 || c == 0x7F || (c >= 0x80 && c < 0xC2) || n == 4 || one.size() < n || one == "\xC2\xA7";
        if (bad) continue;
        if (out.size() + n > 100) break;
        out += one;
    }
    const size_t first = out.find_first_not_of(' ');
    if (first == std::string::npos) return {};
    // "/ac " with nothing after it says nothing either.
    const std::string trimmed = out.substr(first, out.find_last_not_of(' ') - first + 1);
    return trimmed == "/ac" || trimmed == "/shout" ? std::string() : trimmed;
}

bool TrapWentOff(const std::string& lower) {
    return lower.find("trap") != std::string::npos &&
           (lower.find("triggered") != std::string::npos || lower.find("set off") != std::string::npos) &&
           lower.find("purchased") == std::string::npos;
}

std::string TrapName(const std::string& lower) {
    // The traps from the upgrades shop, by all the names they've had.
    static const std::pair<const char*, const char*> kTraps[] = {
        {"it's a trap", "It's a Trap! (blindness and slowness)"},
        {"counter-offensive", "Counter-Offensive Trap (your team gets speed)"},
        {"alarm", "Alarm Trap (invisible players revealed)"},
        {"miner fatigue", "Miner Fatigue Trap"},
        {"blindness trap", "Blindness Trap"},
        {"reveal", "Reveal Trap (the intruder is shown to you)"},
    };
    std::string which;
    for (const auto& [key, name] : kTraps)
        if (lower.find(key) != std::string::npos) which = name;
    return which;
}

std::string TrapSetOffBy(const std::string& plain) {
    static const std::regex re(R"(set off by (\w[\w ]{0,40}?) ?!)", std::regex::icase);
    std::smatch m;
    return std::regex_search(plain, m, re) ? m[1].str() : std::string();
}

bool ServerLine(const std::string& plain) {
    static const std::regex castle(R"(^(?:Red|Blue|Green|Yellow|Aqua|White|Pink|Gray) Bed: [^:]*$)");  // Castle names the bed first
    return plain.find(": ") == std::string::npos || std::regex_match(plain, castle);
}

bool DuelEnded(const std::string& plain) {
    static const std::regex summary(R"(^ *[A-Za-z' ]*Duels? - \d+:\d\d(?:\.\d+)? *$)");
    return ServerLine(plain) && (plain.find("WINNER!") != std::string::npos || std::regex_match(plain, summary));
}

std::string ShortServer(const std::string& s) {
    return s.rfind("mini", 0) == 0 ? "m" + s.substr(4) : s.rfind("mega", 0) == 0 ? "M" + s.substr(4) : s;
}

std::string FromLog(const std::string& raw) {
    // Valid UTF-8 already?
    bool utf8 = true;
    for (size_t i = 0; i < raw.size() && utf8;) {
        const unsigned char c = raw[i];
        const size_t more = c < 0x80 ? 0 : c >= 0xC2 && c < 0xE0 ? 1 : c >= 0xE0 && c < 0xF0 ? 2 : c >= 0xF0 && c < 0xF5 ? 3 : 9;
        utf8 = i + more < raw.size();
        for (size_t k = 1; utf8 && k <= more; ++k) utf8 = ((unsigned char)raw[i + k] & 0xC0) == 0x80;
        i += more + 1;
    }
    if (utf8) return raw;
    std::string out;
    for (const char ch : raw) {
        const unsigned char c = ch;
        if (c < 0x80) out += ch;
        else out += (char)(0xC0 | c >> 6), out += (char)(0x80 | (c & 0x3F));
    }
    return out;
}

std::vector<stats::LobbyPlayer> GameRoster::See(const std::vector<stats::LobbyPlayer>& now) {
    constexpr int kSure = 5;  // reads: a name gone before that was a placeholder from the start of the game
    for (auto& [name, s] : players_) s.here = false;
    for (const auto& p : now) {
        Seen& s = players_[p.name];
        s.here = true;
        ++s.times;
        if (!p.uuid.empty()) s.uuid = p.uuid;
    }
    std::erase_if(players_, [&](const auto& p) { return !p.second.here && p.second.times < kSure; });
    std::vector<stats::LobbyPlayer> all;
    for (const auto& [name, s] : players_) all.push_back({name, s.uuid});
    return all;
}

bool GameRoster::Away(const std::string& name) const {
    const auto it = players_.find(name);
    return it != players_.end() && !it->second.here;
}

}  // namespace goose::chat
