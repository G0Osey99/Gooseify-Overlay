#include "game/chat.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <mutex>
#include <regex>

#include <windows.h>

#include "game/autoplay.h"
#include "game/parse.h"
#include "game/game.h"
#include "game/lookup.h"
#include "notify.h"
#include "stats/encounters.h"
#include "stats/hypixel.h"
#include "stats/session.h"
#include "util/log.h"

namespace goose::chat {

namespace {
std::mutex g_mu;
std::vector<std::string> g_players;
std::string g_server;
std::vector<PartyJoin> g_parties;
std::atomic<Source> g_source{Source::Log};
std::atomic<Place> g_place{Place::Unknown};
std::atomic<stats::GameMode> g_mode{stats::GameMode::Bedwars};
std::atomic<int> g_duel{0};
std::string g_sidebarServer;  // guarded by g_mu

// The key encounters count games by: the server from "Sending you to", else the sidebar's id.
std::string GameKey() {  // g_mu held
    if (g_server.rfind("mini", 0) == 0) return g_server;
    return g_sidebarServer;
}

// Join lines seen so far in the current tick. Only touched on the thread that feeds chat.
struct JoinGroup {
    int tick = -1;
    PartyJoin join;
} g_group;

void FlushJoinGroup() {
    const PartyJoin j = g_group.join;
    g_group = {};
    if (j.size < 2) return;  // one player: not a party
    {
        std::lock_guard lock(g_mu);
        g_parties.push_back(j);
    }
    // Two solo players often land in the same tick; three rarely do.
    const bool sure = j.size > 2;
    char msg[128];
    snprintf(msg, sizeof msg, "%s\xC2\xA7" "e%d\xC2\xA7" "r joined (%d/%d)",
             !sure ? "Possible party of " : j.includesYou ? "Your party of " : "Party of ", j.size, j.lobbyCount, j.lobbyMax);
    game::PrintChat(msg);
    if (!j.includesYou)
        notify::Push(notify::Kind::Party, (sure ? "Party of " : "Possible party of ") + std::to_string(j.size) + " joined",
                     "Lobby now " + std::to_string(j.lobbyCount) + "/" + std::to_string(j.lobbyMax), 0xFFFF55);
    GLOG("party detected: %d joined together%s (%d/%d)", j.size, j.includesYou ? ", you included" : "", j.lobbyCount,
         j.lobbyMax);
}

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

std::string Lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char ch) { return (char)std::tolower(ch); });
    return s;
}

// Your base's trap going off, from a chat line or an on-screen title. Hypixel announces it both
// ways, so one alert covers both: a second one within a few seconds is the same trap.
void TrapAlert(const std::string& lower) {
    static ULONGLONG last = 0;
    const ULONGLONG now = GetTickCount64();
    if (now - last < 4000) return;
    last = now;
    const std::string which = TrapName(lower);
    notify::Push(notify::Kind::Trap, "Trap set off", which.empty() ? "An enemy walked into your base" : which, 0xFFAA00);
}


// Server lines that warrant a corner notification: your bed going, or your base's trap going off.
void NotifyFromChat(const std::string& msg) {
    if (msg.find(": ") != std::string::npos) return;  // player chat
    if (msg.rfind("BED DESTRUCTION > Your Bed", 0) == 0) {
        notify::Push(notify::Kind::Bed, "Your bed is gone", msg.substr(18), 0xFF5555);
        return;
    }
    const std::string lower = Lower(msg);
    if (lower.find("trap") == std::string::npos) return;
    // Kept in the log so the match can be checked against Hypixel's exact wording.
    GLOG("chat line about a trap: %s", msg.c_str());
    if (g_place == Place::Game && TrapWentOff(lower)) TrapAlert(lower);
}

// Kill feed and bed lines are server messages. Player chat has "name: text", so skip anything with ": ".
void CountForSession(const std::string& msg) {
    if (msg.find(": ") != std::string::npos) return;
    const std::string self = session::Self();
    if (self.empty() || g_mode != stats::GameMode::Bedwars) return;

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

void OnMessage(const std::string& text, int tick) {
    static const std::regex quit(R"(^(\w{1,16}) has quit!$)");
    static const std::regex joined(R"(^(\w{1,16}) has joined \((\d+)/(\d+)\)!$)");
    std::string msg = StripColors(text);
    while (!msg.empty() && (msg.back() == '\r' || msg.back() == '\n' || msg.back() == ' ')) msg.pop_back();
    std::smatch m;

    if (msg.find("Protect your bed and destroy the enemy beds.") != std::string::npos) {
        // A Bed Wars duel says this too, but counts towards Duels.
        if (g_mode == stats::GameMode::Bedwars) session::GameStarted();
        autoplay::GameStarted();
        return;
    }
    if (autoplay::OnLocraw(msg)) return;
    CountForSession(msg);
    NotifyFromChat(msg);
    // latest.log splits the message up, so invites are only seen in the game's own chat.
    if (tick >= 0) {
        if (const auto invite = ReadPartyInvite(msg)) {
            lookup::Invite(invite->from, invite->leader);
            return;
        }
    }

    // A party is moved into the pregame lobby together, so its members' join lines share a tick.
    // The names are scrambled by Hypixel here, but the count is all we need.
    if (tick >= 0 && std::regex_match(msg, m, joined)) {
        if (g_group.tick != tick) FlushJoinGroup();
        g_group.tick = tick;
        ++g_group.join.size;
        g_group.join.lobbyCount = std::stoi(m[2].str());
        g_group.join.lobbyMax = std::stoi(m[3].str());
        if (m[1].str() == session::Self()) g_group.join.includesYou = true;  // your own line isn't scrambled
        return;
    }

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
        for (const auto& n : names) stats::Request(n, stats::Priority::Lobby);
    } else if (std::regex_match(msg, m, quit)) {
        std::lock_guard lock(g_mu);
        g_players.erase(std::remove(g_players.begin(), g_players.end(), m[1].str()), g_players.end());
    } else if (msg == "You have been eliminated!") {
        session::Refresh();  // your result for this game is final
        autoplay::Eliminated();
    } else if (msg.find("1st Killer - ") != std::string::npos && msg.find(": ") == std::string::npos) {
        session::Refresh();
        autoplay::GameEnded();  // the end-of-game summary
    } else if (msg.rfind("Sending you to ", 0) == 0) {
        session::LeftServer();
        autoplay::LeftServer();
        session::Refresh();  // you left a server; a game you were in may have just been saved
        stats::LeaveLobby();
        g_group = {};        // joins from the old server's tick don't carry over
        // New server: the lobby list and its parties are stale.
        std::string server = msg.substr(15);
        while (!server.empty() && (server.back() == '!' || server.back() == ' ')) server.pop_back();
        std::lock_guard lock(g_mu);
        g_players.clear();
        g_parties.clear();
        g_server = server;
        GLOG("new server %s, lobby cleared", server.c_str());
    }
}

void EndBatch() { FlushJoinGroup(); }

std::vector<std::string> Players() {
    std::lock_guard lock(g_mu);
    return g_players;
}

std::string Server() {
    std::lock_guard lock(g_mu);
    return g_server;
}

std::vector<PartyJoin> Parties() {
    std::lock_guard lock(g_mu);
    return g_parties;
}

void SetPlace(Place p, const std::string& serverId, stats::GameMode mode, int duel) {
    if (p != Place::Unknown) {  // no sidebar for a moment says nothing about the mode
        const bool sameMode = g_mode.exchange(mode) == mode, sameDuel = g_duel.exchange(duel) == duel;
        if (!sameMode || !sameDuel) GLOG("mode: %s%s%s", stats::Name(mode), duel ? ", " : "", duel ? stats::DuelName(duel) : "");
    }
    const Place old = g_place.exchange(p);
    std::lock_guard lock(g_mu);
    if (!serverId.empty()) g_sidebarServer = serverId;
    if (old == p) return;
    GLOG("place: %s%s%s", Name(p), serverId.empty() ? "" : " on ", serverId.c_str());
    // Leaving a game or pregame for a hub: those players are gone. (Games Gooseify doesn't cover also
    // read as "hub", so a /who there is kept unless you came from one it does.)
    if (p == Place::Hub && (old == Place::Game || old == Place::Pregame)) {
        g_players.clear();
        g_parties.clear();
        stats::LeaveLobby();
    }
}

Place CurrentPlace() { return g_place; }
stats::GameMode CurrentMode() { return g_mode; }
int CurrentDuel() { return g_duel; }

std::string CurrentGameKey() {
    std::lock_guard lock(g_mu);
    return GameKey();
}

const char* Name(Place p) {
    switch (p) {
        case Place::Hub: return "hub";
        case Place::Pregame: return "pregame lobby";
        case Place::Game: return "game";
        default: return "unknown";
    }
}

void SetPlayersFromTab(const std::vector<stats::LobbyPlayer>& players) {
    static std::vector<stats::LobbyPlayer> last;  // game thread only
    std::vector<std::string> names;
    for (const auto& p : players) names.push_back(p.name);
    {
        std::lock_guard lock(g_mu);
        if (names == g_players && players == last) return;
        last = players;
        g_players = names;
    }
    stats::SetLobby(players);
}

// Adds the lobby to encounters once each player is known not to be a nick, or can't be looked up at all.
static void RecordEncounters(const std::vector<std::string>& players) {
    std::string key;
    {
        std::lock_guard lock(g_mu);
        if (g_place == Place::Game || g_place == Place::Pregame) key = GameKey();
    }
    if (key.empty()) return;
    std::vector<stats::LobbyPlayer> met;
    for (const auto& s : stats::Snapshot(players)) {
        if (s.state == stats::State::Pending || s.state == stats::State::Nicked) continue;
        met.push_back({s.name, s.state == stats::State::Ok ? s.uuid : ""});
    }
    encounters::Record(met, key, session::Self(), CurrentMode());
}

void KeepStatsFresh() {
    static ULONGLONG last = 0;
    const ULONGLONG now = GetTickCount64();
    if (now - last < 1000) return;
    last = now;
    const auto players = Players();
    for (const auto& n : players) stats::Request(n, stats::Priority::Lobby);
    RecordEncounters(players);
}

void OnTitle(const std::string& title, const std::string& subtitle) {
    const std::string t = StripColors(title), sub = StripColors(subtitle);
    const std::string lower = Lower(t + " " + sub);
    if (lower.find("trap") == std::string::npos) return;
    GLOG("title about a trap: %s / %s", t.c_str(), sub.c_str());
    if (g_place == Place::Game && TrapWentOff(lower)) TrapAlert(lower);
}

void SetSource(Source s) {
    if (g_source.exchange(s) != s) GLOG("chat source: %s", Name(s));
}
Source CurrentSource() { return g_source; }
const char* Name(Source s) { return s == Source::Game ? "game chat" : "latest.log"; }

}  // namespace goose::chat
