#include "ui/rows.h"

#include <algorithm>

namespace goose::ui::columns {

namespace {
bool Tagged(const Row& r) {
    return std::any_of(r.s->tags.begin(), r.s->tags.end(), [](const stats::Tag& t) { return !t.info && t.verified; });
}
}  // namespace

void Sort(std::vector<Row>& rows, int order, const stats::Playing& now) {
    auto rank = [](const Row& r) { return r.s->state == stats::State::Nicked ? 0 : r.s->state == stats::State::Ok ? 1 : 2; };
    std::stable_sort(rows.begin(), rows.end(), [&](const Row& a, const Row& b) {
        if (order == 0 && a.team != b.team) {  // teams together; players without a team last
            if (!a.team || !b.team) return a.team != 0;
            return a.team < b.team;
        }
        if (order == 3 && Tagged(a) != Tagged(b)) return Tagged(a);
        if (rank(a) != rank(b)) return rank(a) < rank(b);
        if (order == 2) return a.s->Experience(now) > b.s->Experience(now);
        return a.s->Ratio(now) > b.s->Ratio(now);
    });
}

void SteadyOrder::Sort(std::vector<Row>& rows, int order, const stats::Playing& now, unsigned long long ms) {
    constexpr unsigned long long kHoldMs = 2000;
    const bool loading = std::any_of(rows.begin(), rows.end(), [](const Row& r) { return r.s->state == stats::State::Pending && r.s->requested; });
    const bool same = order == order_ && (int)now.mode == mode_ && now.duel == duel_;
    auto at = [&](const Row& r) { return std::find(names_.begin(), names_.end(), r.s->name) - names_.begin(); };
    const bool anyKnown = std::any_of(rows.begin(), rows.end(), [&](const Row& r) { return at(r) < (long)names_.size(); });
    columns::Sort(rows, order, now);
    if (same && loading && anyKnown && ms - at_ < kHoldMs) {
        std::stable_sort(rows.begin(), rows.end(), [&](const Row& a, const Row& b) { return at(a) < at(b); });
    } else {
        at_ = ms;
    }
    order_ = order;
    mode_ = (int)now.mode;
    duel_ = now.duel;
    names_.clear();
    for (const Row& r : rows) names_.push_back(r.s->name);
}

std::vector<Team> Teams(const std::vector<Row>& rows, const stats::Playing& now, const std::vector<game::TeamState>& state) {
    if (now.mode == stats::GameMode::SkyWars) return {};
    std::vector<Team> teams;
    bool loading = false;
    for (const Row& r : rows) {
        if (!r.team) continue;
        auto t = std::find_if(teams.begin(), teams.end(), [&](const Team& x) { return x.team == r.team; });
        if (t == teams.end()) t = teams.insert(teams.end(), Team{r.team, r.letter});
        ++t->players;
        t->self |= r.self;
        loading |= r.s->state == stats::State::Pending;
        if (r.s->state != stats::State::Ok) continue;
        const double ratio = r.s->Ratio(now), experience = r.s->Experience(now);
        ++t->known;
        t->ratio += ratio;
        t->experience += experience;
        t->strength += ratio * ratio * experience;
    }
    const bool alone = std::none_of(teams.begin(), teams.end(), [](const Team& t) { return t.players > 1; });
    if (teams.empty() || (alone && state.empty())) return {};
    for (Team& t : teams) {
        for (const auto& s : state)
            if (s.letter && s.letter == t.letter) t.live = true, t.bed = s.bed, t.left = s.left;
        if (!t.known) continue;
        t.ratio /= t.known;
        t.experience /= t.known;
        t.strength /= t.known;
    }
    std::stable_sort(teams.begin(), teams.end(), [](const Team& a, const Team& b) {
        if (a.Out() != b.Out()) return b.Out();
        return a.strength != b.strength ? a.strength > b.strength : a.ratio > b.ratio;
    });
    teams[0].strongest = !loading && teams.size() > 1 && !teams[1].Out() && teams[0].strength > teams[1].strength;
    if (alone)
        for (Team& t : teams) t.known = 0;
    return teams;
}

Summary Summarize(const std::vector<Row>& rows, const stats::Playing& now) {
    Summary sum;
    for (const Row& r : rows) {
        if (r.self) continue;
        ++sum.players;
        sum.tagged += Tagged(r);
        sum.nicked += r.s->state == stats::State::Nicked;
        if (r.s->state != stats::State::Ok) continue;
        ++sum.known;
        sum.ratio += r.s->Ratio(now);
        sum.experience += r.s->Experience(now);
    }
    if (sum.known) {
        sum.ratio /= sum.known;
        sum.experience /= sum.known;
    }
    return sum;
}

}  // namespace goose::ui::columns
