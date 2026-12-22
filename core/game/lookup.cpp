#include "game/lookup.h"

#include <windows.h>

#include <algorithm>
#include <vector>

#include "config.h"
#include "game/card.h"
#include "game/chat.h"
#include "game/game.h"
#include "notify.h"
#include "stats/encounters.h"
#include "stats/hypixel.h"

namespace goose::lookup {

namespace {
enum class For { Card, Inviter, Leader, Mention };
struct Waiting {
    std::string name;
    For what = For::Card;
    std::string party;  // Inviter: whose party it is, if not theirs
    ULONGLONG since = 0;
    ULONGLONG gotStats = 0;  // when the stats came, while tag services are still answering; 0 before
};
std::vector<Waiting> g_waiting;
ULONGLONG g_lastPass = 0;
constexpr ULONGLONG kGiveUpMs = 20'000, kTagWaitMs = 3'000;

std::string Lower(std::string s) {
    for (auto& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

// True once there's nothing more to wait for.
bool Ready(Waiting& w, const stats::PlayerStats& s, ULONGLONG now) {
    if (s.state == stats::State::Pending) return now - w.since > kGiveUpMs;
    if (s.state != stats::State::Ok || !s.tagsPending) return true;
    if (!w.gotStats) w.gotStats = now;
    return now - w.gotStats > kTagWaitMs;
}
void Add(Waiting add) {
    const std::string name = add.name;
    for (const auto& w : g_waiting)
        if (w.what == add.what && Lower(w.name) == Lower(name)) return;  // already on its way
    // A failure from before is worth another try when it's asked for by name.
    if (stats::Snapshot({name})[0].state == stats::State::Error) stats::Retry(name);
    else stats::Request(name, stats::Priority::Lobby);
    add.since = GetTickCount64();
    g_waiting.push_back(std::move(add));
}

void PrintInvite(const Waiting& w, const stats::PlayerStats& s) {
    const std::string what = w.what == For::Leader ? "leads that party" : w.party.empty() ? "invited you" : "invited you to " + w.party + "'s party";
    const bool meets = game::card::MeetsInviteMinimum(s);
    game::PrintChat(game::card::InviteLine(s, what) + (w.what == For::Inviter && !meets ? "  \xC2\xA7" "8under your minimum" : ""));
    if (w.what == For::Leader || !meets) return;
    std::string body = chat::StripColors(game::card::InviteLine(s, ""));
    body.erase(0, body.find_first_not_of(' ', s.name.size()));  // the title has the name
    const bool warned = std::any_of(s.tags.begin(), s.tags.end(), [](const stats::Tag& t) { return !t.info && t.verified; });
    notify::Push(notify::Kind::Invite, s.name + " " + what, body, warned ? 0xFF5555 : 0x55FFFF);
}
}  // namespace

void Card(const std::string& name) { Add({name}); }

void Invite(const std::string& from, const std::string& leader) {
    if (!Cfg().inviteStats) return;
    Add({from, For::Inviter, leader});
    if (!leader.empty()) Add({leader, For::Leader});
}

void Mention(const std::string& from) { Add({from, For::Mention}); }

void Command(const std::string& name) {
    if (name.empty()) game::PrintChat("Type /gs and a player's name for their stats");
    else Card(name);
}

void Tick() {
    if (g_waiting.empty()) return;
    const ULONGLONG now = GetTickCount64();
    if (now - g_lastPass < 100) return;
    g_lastPass = now;
    std::erase_if(g_waiting, [&](Waiting& w) {
        const stats::PlayerStats s = stats::Snapshot({w.name})[0];
        if (!Ready(w, s, now)) {
            stats::Request(w.name, stats::Priority::Lobby);  // again if the service was down or the lobby changed
            return false;
        }
        if (w.what == For::Mention) {
            // Their name is already on screen, so nothing to add means nothing to say.
            if (s.state == stats::State::Ok || s.state == stats::State::Nicked) game::PrintChat(game::card::MentionLine(s, chat::NowPlaying()));
            return true;
        }
        if (w.what != For::Card) {
            PrintInvite(w, s);
            return true;
        }
        for (const auto& line : game::card::Lines(s, chat::NowPlaying(), s.state == stats::State::Nicked ? 0 : encounters::TimesBefore(s.name, s.uuid, chat::CurrentGameKey())))
            game::PrintChat(line);
        return true;
    });
}

}  // namespace goose::lookup
