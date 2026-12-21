#include "game/card.h"

#include <cstdio>

#include "config.h"
#include "stats/notes.h"

namespace goose::game::card {

namespace {
#define SS "\xC2\xA7"  // the section sign, before a colour code
const std::string kDim = SS "7", kPlain = SS "f";

std::string Fixed(double v) {
    char text[32];
    snprintf(text, sizeof text, "%.2f", v);
    return text;
}

std::string Commas(int v) {
    std::string s = std::to_string(v);
    for (int i = (int)s.size() - 3; i > (v < 0 ? 1 : 0); i -= 3) s.insert(i, ",");
    return s;
}

std::string Item(const char* label, const std::string& value) { return kDim + label + " " + value; }
std::string Streak(int ws) { return kPlain + (ws < 0 ? "?" : Commas(ws)); }  // "?": hidden

// Text a service or you wrote, for one line of chat: no line breaks, and "?" for emoji, which neither
// the game's font nor JNI's string encoding has.
std::string OneLine(const std::string& text) {
    std::string out;
    for (size_t i = 0; i < text.size(); ++i) {
        const auto c = static_cast<unsigned char>(text[i]);
        if (c < 0x20 || c == 0x7F) out += ' ';
        else if (c >= 0xF0) {
            out += '?';
            while (i + 1 < text.size() && (static_cast<unsigned char>(text[i + 1]) & 0xC0) == 0x80) ++i;
        } else out += text[i];
    }
    return out;
}

char TagColor(unsigned rgb) {
    const int r = rgb >> 16 & 0xFF, g = rgb >> 8 & 0xFF, b = rgb & 0xFF;
    if (r > 0xC0) return g > 0xC0 ? (b > 0xC0 ? 'f' : 'e') : g > 0x80 ? '6' : b > 0xC0 ? 'd' : 'c';
    if (g > 0xC0) return b > 0xC0 ? 'b' : 'a';
    return b > 0xC0 ? '9' : '7';
}
}  // namespace

// The colour changes at the steps set on the menu's Overlay page, as in Gooseify's own tables.
const char* RatioColor(stats::GameMode mode, double v) {
    const auto& s = mode == stats::GameMode::SkyWars ? Cfg().kdrSteps : mode == stats::GameMode::Duels ? Cfg().wlrSteps : Cfg().fkdrSteps;
    return v < s[0] ? SS "7" : v < s[1] ? SS "f" : v < s[2] ? SS "e" : v < s[3] ? SS "6" : SS "c";
}

const char* StarColor(stats::GameMode mode, double stars) {
    const auto& s = mode == stats::GameMode::SkyWars ? Cfg().skyStarSteps : Cfg().starSteps;
    return stars < s[0] ? SS "7" : stars < s[1] ? SS "f" : stars < s[2] ? SS "6" : stars < s[3] ? SS "b" : SS "d";
}

std::string OwnTag(const stats::PlayerStats& s) {
    const stats::Tag* t = notes::OwnTag(s);
    return t ? std::string(SS) + TagColor(t->color) + "[" + t->shortText + "]" : std::string();
}

std::string Headline(const stats::PlayerStats& s, const stats::Playing& now) {
    std::string first;
    double wlr = s.Wlr();
    if (now.mode == stats::GameMode::Duels) {
        const stats::Record& r = s.duels.Of(now.duel);
        const stats::DuelTitle title = stats::TitleFor(now.duel, r.wins);
        first = title.text.empty() ? Item("Wins", kPlain + Commas(r.wins)) : std::string(SS) + title.color + title.text;
        return first + "  " + Item("WLR", RatioColor(now.mode, r.Wlr()) + Fixed(r.Wlr())) + "  " + Item("KDR", kPlain + Fixed(r.Kdr()));
    }
    if (now.mode == stats::GameMode::SkyWars) wlr = s.sky.all.Wlr();
    const double stars = s.Experience(now);
    first = StarColor(now.mode, stars) + std::to_string((int)stars) + "\xE2\x9C\xAB";  // U+272B, Hypixel's star
    return first + "  " + Item(stats::RatioName(now.mode), RatioColor(now.mode, s.Ratio(now)) + Fixed(s.Ratio(now))) + "  " +
           Item("WLR", kPlain + Fixed(wlr));
}

std::vector<std::string> Lines(const stats::PlayerStats& s, const stats::Playing& now, int seen) {
    using stats::State;
    std::vector<std::string> out;
    const std::string name = SS "b" + s.name + " ";
    switch (s.state) {
        case State::Ok: {
            out.push_back(name + kDim + "in " + stats::Title(now));
            out.push_back(Headline(s, now));
            if (now.mode == stats::GameMode::Bedwars) {
                std::string more = Item("Finals", kPlain + Commas(s.finals)) + "  " + Item("Wins", kPlain + Commas(s.wins)) + "  " +
                                   Item("BBLR", kPlain + Fixed(s.Bblr())) + "  " +
                                   Item("WS", (s.winstreakApprox ? kPlain + "~" : "") + Streak(s.winstreak));
                if (s.HasMonthly()) more += "  " + Item("Monthly FKDR", RatioColor(now.mode, s.Mfkdr()) + Fixed(s.Mfkdr()));
                out.push_back(more);
            } else {
                const stats::Record& r = now.mode == stats::GameMode::SkyWars ? s.sky.all : s.duels.Of(now.duel);
                std::string more = Item("Wins", kPlain + Commas(r.wins)) + "  " + Item("Kills", kPlain + Commas(r.kills));
                if (now.mode == stats::GameMode::Duels) more += "  " + Item("WS", Streak(r.winstreak)) + "  " + Item("Best", Streak(r.bestWinstreak));
                out.push_back(more);
            }
            break;
        }
        case State::Nicked: out.push_back(name + kDim + "isn't an account's name. A nick, or a typing mistake?"); break;
        case State::NoKey: out.push_back(name + kDim + "can't be looked up without a working Hypixel API key. Add it in the menu"); break;
        case State::Error: out.push_back(name + kDim + "couldn't be looked up (" + (s.error.empty() ? "no reason given" : s.error) + ")"); break;
        case State::Pending: out.push_back(name + kDim + "couldn't be looked up in time. Try again in a moment"); break;
    }
    for (const stats::Tag& t : s.tags) {
        std::string line = std::string(SS) + TagColor(t.color) + OneLine(t.label) + kDim;
        if (t.source != notes::kSource) line += " from " + t.source;
        if (!t.verified) line += " (unverified)";
        if (!t.reason.empty()) line += " - " + OneLine(t.reason);
        out.push_back(line);
    }
    if (s.state == State::Ok && (s.tagsFailed || s.tagsPending)) out.push_back(kDim + "Not every tag service answered");
    if (seen > 0) out.push_back(kDim + "Played together " + kPlain + std::to_string(seen) + kDim + (seen == 1 ? " time before" : " times before"));
    return out;
}

std::string InviteLine(const stats::PlayerStats& s, const std::string& what) {
    using stats::State;
    std::string line = SS "b" + s.name + " " + kDim + what + "  ";
    if (s.state == State::Ok) line += Headline(s, {});
    else line += s.state == State::Nicked ? SS "c" "nicked" : "no stats";
    for (const stats::Tag& t : s.tags) {
        line += std::string("  " SS) + TagColor(t.color) + OneLine(t.label) + (t.verified ? "" : " (unverified)");
        if (t.source == notes::kSource && !t.reason.empty()) line += kDim + " (" + OneLine(t.reason) + ")";  // what you wrote
    }
    if (s.state == State::Ok && (s.tagsFailed || s.tagsPending)) line += "  " + kDim + "not every tag service answered";
    return line;
}

bool MeetsInviteMinimum(const stats::PlayerStats& s) {
    return s.state != stats::State::Ok || (s.Fkdr() >= Cfg().inviteMinFkdr && s.stars >= Cfg().inviteMinStars);
}
#undef SS

}  // namespace goose::game::card
