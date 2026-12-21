#include "game/chat.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <mutex>
#include <regex>

#include "stats/hypixel.h"
#include "stats/session.h"
#include "util/log.h"

namespace goose::chat {

namespace {
std::mutex g_mu;
std::vector<std::string> g_players;
std::atomic<Source> g_source{Source::Log};

bool NameChar(char ch) { return std::isalnum((unsigned char)ch) || ch == '_'; }

// True if `name` appears in `msg` as a whole username (not part of a longer one).
bool HasName(const std::string& msg, const std::string& name, size_t from = 0) {
    if (name.empty()) return false;
    for (size_t at = msg.find(name, from); at != std::string::npos; at = msg.find(name, at + 1)) {
        const bool startOk = at == 0 || !NameChar(msg[at - 1]);
        const bool endOk = at + name.size() >= msg.size() || !NameChar(msg[at + name.size()]);
        if (startOk && endOk) return true;
    }
    return false;
}

std::string FirstWord(const std::string& msg) { return msg.substr(0, msg.find(' ')); }

// Kill feed and bed lines are server messages. Player chat has "name: text", so skip anything with ": ".
void CountForSession(const std::string& msg) {
    if (msg.find(": ") != std::string::npos) return;
    const std::string self = session::Self();
    if (self.empty()) return;

    const bool isFinal = msg.size() >= 11 && msg.compare(msg.size() - 11, 11, "FINAL KILL!") == 0;
    if (isFinal) {
        if (FirstWord(msg) == self) session::Count(session::Event::FinalDeath);  // "<you> was ... FINAL KILL!"
        else if (HasName(msg, self)) session::Count(session::Event::Final);      // "<them> was ... by <you>. FINAL KILL!"
    } else if (msg.rfind("BED DESTRUCTION > ", 0) == 0) {
        if (msg.find("BED DESTRUCTION > Your Bed") == 0) session::Count(session::Event::BedLost);
        else if (HasName(msg, self, 18)) session::Count(session::Event::Bed);
    }
}
}  // namespace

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

void OnMessage(const std::string& text) {
    static const std::regex quit(R"(^(\w{1,16}) has quit!$)");
    std::string msg = StripColors(text);
    while (!msg.empty() && (msg.back() == '\r' || msg.back() == '\n' || msg.back() == ' ')) msg.pop_back();
    std::smatch m;

    if (msg.find("Protect your bed and destroy the enemy beds.") != std::string::npos) {
        session::GameStarted();
        return;
    }
    CountForSession(msg);

    // Only /who gives real names. Hypixel scrambles names in pregame "X has joined (n/m)!" lines,
    // so looking those up would mark everyone as nicked.
    if (msg.rfind("ONLINE: ", 0) == 0) {
        std::vector<std::string> names;
        std::string list = msg.substr(8);
        size_t start = 0;
        while (start < list.size()) {
            size_t end = list.find(", ", start);
            names.push_back(list.substr(start, end == std::string::npos ? std::string::npos : end - start));
            if (end == std::string::npos) break;
            start = end + 2;
        }
        {
            std::lock_guard lock(g_mu);
            g_players = names;
        }
        GLOG("/who: %d players (from %s)", (int)names.size(), Name(CurrentSource()));
        for (const auto& n : names) stats::Request(n);
    } else if (std::regex_match(msg, m, quit)) {
        std::lock_guard lock(g_mu);
        g_players.erase(std::remove(g_players.begin(), g_players.end(), m[1].str()), g_players.end());
    } else if (msg.find("1st Killer - ") != std::string::npos || msg == "You have been eliminated!") {
        session::Refresh();  // your result for this game is final
    } else if (msg.rfind("Sending you to ", 0) == 0) {
        session::LeftServer();
        session::Refresh();  // you left a server; a game you were in may have just been saved  // new server: the lobby list is stale
        std::lock_guard lock(g_mu);
        g_players.clear();
        GLOG("new server, lobby cleared");
    }
}

std::vector<std::string> Players() {
    std::lock_guard lock(g_mu);
    return g_players;
}

void SetSource(Source s) {
    if (g_source.exchange(s) != s) GLOG("chat source: %s", Name(s));
}
Source CurrentSource() { return g_source; }
const char* Name(Source s) { return s == Source::Game ? "game chat" : "latest.log"; }

}  // namespace goose::chat
