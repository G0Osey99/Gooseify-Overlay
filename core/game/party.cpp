#include "game/party.h"

#include <algorithm>
#include <regex>

namespace goose::chat {

void PartyList::Add(const std::string& names, const std::string& self) {
    // Ranks are in brackets, and /party list puts a dot after each name for whether they're online.
    static const std::regex rank(R"(\[[^\]]*\])"), word(R"([A-Za-z0-9_]{1,16})"), others(R"(\band \d+ other players?.*$)");
    const std::string plain = std::regex_replace(std::regex_replace(names, others, ""), rank, " ");
    for (std::sregex_iterator it(plain.begin(), plain.end(), word), end; it != end; ++it)
        if (const std::string n = it->str(); n != self && n != "and") names_.insert(n);
}

void PartyList::OnLine(const std::string& line, const std::string& self) {
    if (self != self_) names_.clear(), self_ = self;  // another account
#define NAME R"((?:\[[^\]]+\] )*(\w{1,16}))"
    static const std::regex joinedTheirs("^You have joined " NAME "'s party!$"), with("^You'll be partying with: (.+)$"),
        joined("^" NAME " joined the party\\.$"),
        gone("^" NAME " (?:has left the party|has been removed from the party|was removed from (?:the|your) party because they disconnected)\\.$"),
        passedOn("^The party was transferred to " NAME " because " NAME " left$"),
        over("^(?:You left the party\\.|You are not (?:currently )?in a party\\.?|You have been kicked from the party by .+|" NAME
             " has disbanded the party!|The party was disbanded because .+)$"),
        list(R"(^Party Members \(\d+\)$)"), listed(R"(^Party (?:Leader|Moderators|Members): (.+)$)"), says("^Party > " NAME "(?: \\[[^\\]]+\\])?: ");
#undef NAME
    for (size_t from = 0; from <= line.size();) {
        const size_t end = (std::min)(line.find('\n', from), line.size());
        std::string l = line.substr(from, end - from);
        from = end + 1;
        while (!l.empty() && (l.back() == ' ' || l.back() == '\r')) l.pop_back();
        std::smatch m;
        if (std::regex_match(l, m, joinedTheirs)) names_.clear(), Add(m[1], self);
        else if (std::regex_match(l, m, with) || std::regex_match(l, m, joined) || std::regex_match(l, m, listed)) Add(m[1], self);
        else if (std::regex_match(l, m, gone)) names_.erase(m[1]);
        else if (std::regex_match(l, m, passedOn)) names_.erase(m[2]);
        else if (std::regex_match(l, over) || std::regex_match(l, list)) names_.clear();
        else if (std::regex_search(l, m, says)) Add(m[1], self);
    }
}

}  // namespace goose::chat
