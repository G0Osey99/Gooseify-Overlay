#include "game/live_game.h"

#include <cctype>

namespace goose::chat {

static bool NameChar(char ch) { return std::isalnum((unsigned char)ch) || ch == '_'; }

bool HasName(const std::string& msg, const std::string& name, size_t from) {
    if (name.empty()) return false;
    for (size_t at = msg.find(name, from); at != std::string::npos; at = msg.find(name, at + 1)) {
        const bool startOk = at == 0 || !NameChar(msg[at - 1]);
        const bool endOk = at + name.size() >= msg.size() || !NameChar(msg[at + name.size()]);
        if (startOk && endOk) return true;
    }
    return false;
}

void LiveGame::OnLine(const std::string& line, const std::function<bool(const std::string&)>& isPlayer, const std::string& self,
                      unsigned long long now) {
    if (line.rfind("BED DESTRUCTION > ", 0) == 0) {
        if (line.compare(18, 8, "Your Bed") != 0 && HasName(line, self, 18)) ++tally_.beds;
        return;
    }
    // Deaths start with who died: "Bob was killed by Alice.", "Bob fell into the void.", "Bob's heart was broken by Alice."
    size_t end = 0;
    while (end < line.size() && NameChar(line[end])) ++end;
    const std::string dead = line.substr(0, end);
    if (dead.empty() || !isPlayer(dead)) return;
    const bool final = line.ends_with("FINAL KILL!");
    if (!final) {
        if (line.back() != '.' || line.find("your party") != std::string::npos || line.find("the party") != std::string::npos) return;
        const size_t from = line.find(' ', end);
        if (from == std::string::npos) return;
        std::string verb = line.substr(from + 1, line.find_first_of(" .", from + 1) - from - 1);
        for (const char* other : {"disconnected", "reconnected", "purchased", "activated", "joined", "quit", "left", "has", "is"})
            if (verb == other) return;
    }
    const bool yours = dead != self && HasName(line, self, end);
    if (final) {
        out_.insert(dead);
        back_.erase(dead);
        tally_.finals += yours;
    } else {
        back_[dead] = now + kRespawnMs;
        tally_.kills += yours;
    }
}

int LiveGame::RespawnIn(const std::string& name, unsigned long long now) const {
    const auto it = back_.find(name);
    return it == back_.end() || now >= it->second ? 0 : (int)((it->second - now + 999) / 1000);
}

}  // namespace goose::chat
