#include "game/chat.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <mutex>
#include <regex>
#include <unordered_map>
#include <utility>

#include <windows.h>

#include "config.h"
#include "game/autoplay.h"
#include "game/parse.h"
#include "game/party.h"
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
std::atomic<bool> g_teamMode{false};
std::atomic<int> g_bedwars{0};
std::atomic<bool> g_milkWoreOff{false};
// Guarded by g_mu:
std::string g_sidebarServer;  // the sidebar's id for the server you're on; "" until it shows one
std::string g_leftServer;     // its id for the last one: still shown for a moment after you've moved
ULONGLONG g_movedAt = 0;
std::string g_newServer;      // an id that doesn't fit where you should be, seen once
GameRoster g_roster;
LiveGame g_game;
PartyList g_party;
std::string g_carded;  // the duel whose opponent has been looked up
bool g_pregameHere = false, g_gameHere = false;  // this server has been one
std::atomic<bool> g_stalled{false};

bool GameServer(const std::string& s) { return s.rfind("mini", 0) == 0 || s.rfind("mega", 0) == 0; }

// The key encounters count games by: the server from "Sending you to", else the sidebar's id.
std::string GameKey() {  // g_mu held
    return GameServer(g_server) ? g_server : g_sidebarServer;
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


std::string FirstWord(const std::string& msg) { return msg.substr(0, msg.find(' ')); }

std::string Lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char ch) { return (char)std::tolower(ch); });
    return s;
}

// You're somewhere else: the lobby list and its parties are stale. server: where to, if chat said.
void MovedTo(const std::string& server, const char* how) {
    session::StopClock();
    session::LeftServer();
    g_bedwars = 0;
    autoplay::LeftServer();
    session::Refresh();  // a game you were in may have just been saved
    stats::LeaveLobby();
    std::lock_guard lock(g_mu);
    g_players.clear();
    g_parties.clear();
    g_roster.Clear();
    g_game.Clear();
    g_server = server;
    if (!g_sidebarServer.empty()) g_leftServer = g_sidebarServer;
    g_movedAt = GetTickCount64();
    g_sidebarServer.clear();
    g_newServer.clear();
    g_pregameHere = g_gameHere = false;
    GLOG("new server %s (%s), lobby cleared", server.c_str(), how);
}

// Your base's trap going off, from a chat line or an on-screen title. Hypixel announces it both
// ways, so one alert covers both: a second one within a few seconds is the same trap.
void TrapAlert(const std::string& text) {
    static ULONGLONG last = 0;
    const ULONGLONG now = GetTickCount64();
    if (now - last < 4000) return;
    last = now;
    const std::string which = TrapName(Lower(text)), by = TrapSetOffBy(text);
    notify::Push(notify::Kind::Trap, "Trap set off",
                 which.empty() && by.empty() ? "An enemy walked into your base"
                 : by.empty()                ? which
                                             : (which.empty() ? "" : which + ", ") + "by " + by,
                 0xFFAA00);
}


// Server lines that warrant a corner notification: your bed going, or your base's trap going off.
void NotifyFromChat(const std::string& msg) {
    if (!ServerLine(msg)) return;  // player chat
    if (msg.rfind("BED DESTRUCTION > Your Bed", 0) == 0) {
        notify::Push(notify::Kind::Bed, "Your bed is gone", msg.substr(18), 0xFF5555);
        return;
    }
    if (g_place == Place::Game && msg == "All beds have been destroyed!") {
        notify::Push(notify::Kind::Bed, "All beds destroyed", "Nobody respawns from here on", 0xFF5555);
        return;
    }
    static const std::regex bed(R"(^BED DESTRUCTION > ([A-Z][a-z]+) Bed (.+)$)");
    if (std::smatch m; std::regex_match(msg, m, bed)) {
        std::string how = m[2].str();
        how[0] = (char)std::toupper((unsigned char)how[0]);
        notify::Push(notify::Kind::OtherBed, m[1].str() + " bed destroyed", how, 0xFFAA00);
        return;
    }
    const std::string lower = Lower(msg);
    if (lower.find("trap") == std::string::npos) return;
    // Kept in the log so the match can be checked against Hypixel's exact wording.
    GLOG("chat line about a trap: %s", msg.c_str());
    if (g_place == Place::Game && TrapWentOff(lower)) TrapAlert(msg);
}

// Kill feed and bed lines are server messages. Player chat has "name: text", so skip anything with ": ".
void CountForSession(const std::string& msg) {
    if (msg.find(": ") != std::string::npos || g_place == Place::Hub) return;
    const std::string self = session::Self();
    if (self.empty() || g_mode != stats::GameMode::Bedwars) return;

    const bool isFinal = msg.size() >= 11 && msg.compare(msg.size() - 11, 11, "FINAL KILL!") == 0;
    if (isFinal) {
        std::string dead = FirstWord(msg);  // "<them>" or "<them>'s heart was ..."
        if (dead.ends_with("'s")) dead.resize(dead.size() - 2);
        if (dead == self) session::Count(session::Event::FinalDeath);  // "<you> was ... FINAL KILL!"
        else if (HasName(msg, self)) session::Count(session::Event::Final);      // "<them> was ... by <you>. FINAL KILL!"
    } else if (msg.rfind("BED DESTRUCTION > ", 0) == 0) {
        if (msg.find("BED DESTRUCTION > Your Bed") == 0) session::Count(session::Event::BedLost);
        else if (HasName(msg, self, 18)) session::Count(session::Event::Bed);
    }
}

// Deaths, final kills and beds, for who is out or respawning and for this game's own counts.
void FollowGame(const std::string& msg) {
    if (g_mode != stats::GameMode::Bedwars || g_place != Place::Game || !ServerLine(msg)) return;
    if (msg == "Your Magic Milk wore off!") g_milkWoreOff = true;
    const std::string self = session::Self();
    std::lock_guard lock(g_mu);
    g_game.OnLine(msg, [](const std::string& n) { return std::find(g_players.begin(), g_players.end(), n) != g_players.end(); }, self, GetTickCount64());
}

// Someone said your name: their stats, once per person every few minutes.
void WatchForYourName(const std::string& msg) {
    if (!Cfg().mentionStats || g_place == Place::Pregame) return;  // names are scrambled there
    const std::string self = session::Self(), from = ChatSender(msg);
    if (self.empty() || from.empty() || from == self || PrivateChat(msg)) return;
    if (!HasName(Lower(msg), Lower(self), msg.find(": ") + 2)) return;
    static std::unordered_map<std::string, ULONGLONG> told;
    const ULONGLONG now = GetTickCount64();
    std::erase_if(told, [&](const auto& t) { return now - t.second > 5 * 60'000; });
    if (told.emplace(from, now).second) lookup::Mention(from);
}
}  // namespace

void OnMessage(const std::string& text, int tick) {
    static const std::regex quit(R"(^(\w{1,16}) has quit!$)");
    static const std::regex joined(R"(^(\w{1,16}) has joined \((\d+)/(\d+)\)!$)");
    std::string msg = StripColors(text);
    while (!msg.empty() && (msg.back() == '\r' || msg.back() == '\n' || msg.back() == ' ')) msg.pop_back();
    std::smatch m;

    // Centred with spaces. The whole line, since anyone can type it after their name.
    if (msg.find_first_not_of(' ') != std::string::npos &&
        msg.compare(msg.find_first_not_of(' '), std::string::npos, "Protect your bed and destroy the enemy beds.") == 0) {
        if (g_place == Place::Hub) return;  // Housing lets its owners send any line
        // A Bed Wars duel says this too, but counts towards Duels.
        if (g_mode == stats::GameMode::Bedwars) {
            session::GameStarted();
            std::lock_guard lock(g_mu);
            g_game.Clear();
        }
        session::StartClock(g_mode);
        autoplay::GameStarted();
        return;
    }
    if (autoplay::OnLocraw(msg)) return;
    CountForSession(msg);
    FollowGame(msg);
    NotifyFromChat(msg);
    {
        const std::string self = session::Self();
        std::lock_guard lock(g_mu);
        g_party.OnLine(msg, self);
    }
    // latest.log splits the message up, so invites are only seen in the game's own chat.
    if (tick >= 0) {
        if (const auto invite = ReadPartyInvite(msg)) {
            lookup::Invite(invite->from, invite->leader);
            return;
        }
        WatchForYourName(msg);
    }

    // A party is moved into the pregame lobby together, so its members' join lines share a tick.
    // The names are scrambled by Hypixel here, but the count is all we need.
    if (tick >= 0 && std::regex_match(msg, m, joined)) {
        if (g_stalled) return;  // lines pile up while the game loads: these didn't arrive together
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
        session::StopClock();
        autoplay::Eliminated();
    } else if ((msg.find("1st Killer - ") != std::string::npos && ServerLine(msg)) ||
               (g_mode == stats::GameMode::Duels && g_place == Place::Game && DuelEnded(msg))) {
        session::Refresh();
        session::StopClock();
        autoplay::GameEnded();  // the end-of-game summary
    } else if (msg.rfind("Sending you to ", 0) == 0) {
        g_group = {};  // joins from the old server's tick don't carry over
        std::string server = msg.substr(15);
        while (!server.empty() && (server.back() == '!' || server.back() == ' ')) server.pop_back();
        MovedTo(server, "chat");
    }
}

void EndBatch() { FlushJoinGroup(); }
void SetStalled(bool stalled) { g_stalled = stalled; }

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

// Until the new server's sidebar arrives, the game still shows the old one's, and its tab list. g_mu held.
static bool ArrivingLocked() {
    if (GetTickCount64() - g_movedAt > 15'000) g_leftServer.clear();  // back on it, then
    return g_sidebarServer.empty() && !g_leftServer.empty();
}
bool Arriving() {
    std::lock_guard lock(g_mu);
    return ArrivingLocked();
}

// Follows moves chat didn't announce: a disconnect, Limbo, or a line Gooseify never saw. True if you're
// somewhere else now.
static bool MovedUnannounced(Place p, const std::string& id) {
    static ULONGLONG emptySince = 0;  // game thread only
    static bool gone = false;
    if (p == Place::Unknown) {  // no sidebar: for a moment, that says nothing
        const ULONGLONG now = GetTickCount64();
        if (!emptySince) emptySince = now;
        if (gone || now - emptySince < 5000) return false;
        gone = true;
        std::lock_guard lock(g_mu);
        return !g_players.empty() || !g_server.empty() || !g_sidebarServer.empty();
    }
    emptySince = 0;
    gone = false;
    if (id.empty()) return false;
    std::lock_guard lock(g_mu);
    if (id == g_sidebarServer) {
        g_newServer.clear();
        return false;
    }
    const bool announced = GameServer(g_server);
    if (announced ? id == ShortServer(g_server) : g_sidebarServer.empty() && id != g_leftServer) {
        g_sidebarServer = id;  // where you should be
        return false;
    }
    if (g_sidebarServer.empty() && id == g_leftServer) return false;  // still the old sidebar
    // Twice in a row, since a sidebar can be caught half written.
    return std::exchange(g_newServer, id) == id;
}

void SetPlace(Place p, const std::string& serverId, stats::GameMode mode, int duel, bool teamMode, int bedwars, bool counts) {
    // A sidebar caught while it's rebuilt can read as a hub. On the same server that takes two in a row, since
    // leaving a game forgets everything about it.
    {
        static bool hubOnce = false;  // game thread only
        const Place was = g_place;
        std::lock_guard lock(g_mu);
        const bool doubtful = p == Place::Hub && (was == Place::Game || was == Place::Pregame) && !g_sidebarServer.empty() &&
                              (serverId.empty() || serverId == g_sidebarServer);
        if (doubtful && !std::exchange(hubOnce, true)) return;
        hubOnce = false;
    }
    if (MovedUnannounced(p, serverId)) {
        MovedTo("", p == Place::Unknown ? "no sidebar" : "sidebar");
        std::lock_guard lock(g_mu);
        g_sidebarServer = serverId;
        if (serverId.empty()) g_leftServer.clear();
    }
    {
        std::lock_guard lock(g_mu);
        if (ArrivingLocked() && serverId == g_leftServer) return;  // it says nothing about where you are now
    }
    if (p != Place::Unknown) {  // no sidebar for a moment says nothing about the mode
        const bool sameMode = g_mode.exchange(mode) == mode, sameDuel = g_duel.exchange(duel) == duel;
        if (!sameMode || !sameDuel) GLOG("mode: %s%s%s", stats::Name(mode), duel ? ", " : "", duel ? stats::DuelName(duel) : "");
    }
    if (p == Place::Pregame) g_teamMode = teamMode, g_bedwars = bedwars;  // the game's own sidebar doesn't say
    if (!counts && (p == Place::Pregame || p == Place::Game)) session::DoesNotCount();
    const Place old = g_place.exchange(p);
    bool started = false;
    {
        std::lock_guard lock(g_mu);
        static Place before = Place::Unknown;  // the last place that was known
        const bool left = p == Place::Hub && (before == Place::Game || before == Place::Pregame);
        if (p != Place::Unknown) before = p;
        started = p == Place::Game && g_pregameHere && !g_gameHere;
        g_pregameHere |= p == Place::Pregame;
        g_gameHere |= p == Place::Game;
        if (old != p) GLOG("place: %s%s%s", Name(p), serverId.empty() ? "" : " on ", serverId.c_str());
        // Leaving a game or pregame for a hub: those players are gone. (Games Gooseify doesn't cover also
        // read as "hub", so a /who there is kept unless you came from one it does.)
        if (left) {
            g_players.clear();
            g_parties.clear();
            g_roster.Clear();
            g_game.Clear();
            stats::LeaveLobby();
        }
    }
    // Bed Wars says when it starts, to the second; the others are only seen to have.
    if (started && mode != stats::GameMode::Bedwars) {
        session::StartClock(mode);
        autoplay::GameStarted();
    }
}

void SetBedwarsMode(int mode) { g_bedwars = mode; }
int CurrentBedwars() { return Cfg().bedwarsModeStats && g_mode == stats::GameMode::Bedwars ? g_bedwars.load() : 0; }

Life LifeOf(const std::string& name) {
    std::lock_guard lock(g_mu);
    return {g_roster.Away(name), g_game.Out(name), g_game.RespawnIn(name, GetTickCount64())};
}

bool TakeMilkWoreOff() { return g_milkWoreOff.exchange(false); }

LiveGame::Tally Tally() {
    std::lock_guard lock(g_mu);
    return g_game.Yours();
}

bool InParty(const std::string& name) {
    std::lock_guard lock(g_mu);
    return g_party.Has(name);
}

Place CurrentPlace() { return g_place; }
bool TeamMode() { return g_teamMode; }

bool GameHere() {
    std::lock_guard lock(g_mu);
    return g_gameHere;
}

bool Away(const std::string& name) {
    std::lock_guard lock(g_mu);
    return g_roster.Away(name);
}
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

// A duel against one player: their stats in chat, once.
static void ShowOpponent(const std::vector<stats::LobbyPlayer>& players) {
    if (!Cfg().duelCard || g_mode != stats::GameMode::Duels || players.size() != 2) return;
    const std::string self = session::Self();
    if ((players[0].name == self) == (players[1].name == self)) return;
    {
        std::lock_guard lock(g_mu);
        if (const std::string key = GameKey(); key.empty() || std::exchange(g_carded, key) == key) return;
    }
    lookup::Card(players[players[0].name == self].name);
}

void SetPlayersFromTab(const std::vector<stats::LobbyPlayer>& players) {
    static std::vector<stats::LobbyPlayer> last;  // game thread only
    std::vector<stats::LobbyPlayer> everyone;
    {
        std::lock_guard lock(g_mu);
        if (ArrivingLocked()) return;  // the lobby you left
        everyone = g_roster.See(players);
        std::vector<std::string> names;
        for (const auto& p : everyone) names.push_back(p.name);
        if (names == g_players && everyone == last) return;
        last = everyone;
        g_players = names;
    }
    stats::SetLobby(everyone);
    ShowOpponent(everyone);
}

// Adds the lobby to encounters once each player is known not to be a nick, or can't be looked up at all.
static void RecordEncounters(const std::vector<std::string>& players) {
    std::string key;
    {
        std::lock_guard lock(g_mu);
        // Without the sidebar (reading latest.log), a game server's name has to do.
        if (g_place == Place::Game || g_place == Place::Pregame || (g_place == Place::Unknown && GameServer(g_server))) key = GameKey();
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
    if (g_place == Place::Game && TrapWentOff(lower)) TrapAlert(t + " " + sub);
}

void SetSource(Source s) {
    if (g_source.exchange(s) != s) GLOG("chat source: %s", Name(s));
}
Source CurrentSource() { return g_source; }
const char* Name(Source s) { return s == Source::Game ? "game chat" : "latest.log"; }

}  // namespace goose::chat
