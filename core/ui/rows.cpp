#include "ui/rows.h"

#include <algorithm>

namespace goose::ui::columns {

void Sort(std::vector<Row>& rows, int mode) {
    auto tagged = [](const Row& r) {
        return std::any_of(r.s->tags.begin(), r.s->tags.end(), [](const stats::Tag& t) { return !t.info && t.verified; });
    };
    auto rank = [](const Row& r) { return r.s->state == stats::State::Nicked ? 0 : r.s->state == stats::State::Ok ? 1 : 2; };
    std::stable_sort(rows.begin(), rows.end(), [&](const Row& a, const Row& b) {
        if (mode == 0 && a.team != b.team) {  // teams together; players without a team last
            if (!a.team || !b.team) return a.team != 0;
            return a.team < b.team;
        }
        if (mode == 3 && tagged(a) != tagged(b)) return tagged(a);
        if (rank(a) != rank(b)) return rank(a) < rank(b);
        if (mode == 2) return a.s->stars > b.s->stars;
        return a.s->Fkdr() > b.s->Fkdr();
    });
}

std::vector<Team> Teams(const std::vector<Row>& rows) {
    std::vector<Team> teams;
    for (const Row& r : rows) {
        if (!r.team) continue;
        auto t = std::find_if(teams.begin(), teams.end(), [&](const Team& x) { return x.team == r.team; });
        if (t == teams.end()) t = teams.insert(teams.end(), Team{r.team, r.letter});
        ++t->players;
        t->self |= r.self;
        if (r.s->state != stats::State::Ok) continue;
        ++t->known;
        t->fkdr += r.s->Fkdr();
    }
    if (std::none_of(teams.begin(), teams.end(), [](const Team& t) { return t.players > 1; })) return {};
    for (Team& t : teams)
        if (t.known) t.fkdr /= t.known;
    std::stable_sort(teams.begin(), teams.end(), [](const Team& a, const Team& b) { return a.fkdr > b.fkdr; });
    return teams;
}

}  // namespace goose::ui::columns
