#pragma once
#include <string>
#include <vector>

#include "stats/hypixel.h"

// A player's stats as Minecraft chat text (section-sign colour codes): the /gs card, and the pieces
// that chat and the game's own tab list share. No game calls, so the tests can run it.
namespace goose::game::card {

const char* RatioColor(stats::GameMode mode, double v);  // section-sign colour code
std::string OwnTag(const stats::PlayerStats& s);  // your note as a coloured "[Avoid]", or ""

// "[1184✪]  FKDR 13.06  WLR 4.36": what says most in that mode.
std::string Headline(const stats::PlayerStats& s, const stats::Playing& now);
// Their tags, one line each: "Sniper from Urchin - queues into streamers".
std::vector<std::string> TagLines(const stats::PlayerStats& s);
// What pointing at a tag in chat shows: name, figures, and every tag's service and reason.
std::string Hover(const stats::PlayerStats& s, const stats::Playing& now);
// The /gs card, one chat line each. seen: earlier games together.
std::vector<std::string> Lines(const stats::PlayerStats& s, const stats::Playing& now, int seen);

// One line about someone who invited you to a party, in Bed Wars' figures: "Name <what>  [1184✪]  FKDR 13.06".
std::string InviteLine(const stats::PlayerStats& s, const std::string& what);
// One about someone who said your name, in the figures of the mode you're in.
std::string MentionLine(const stats::PlayerStats& s, const stats::Playing& now);
// False if they're known to be under the FKDR or stars set for party invites.
bool MeetsInviteMinimum(const stats::PlayerStats& s);

}  // namespace goose::game::card
