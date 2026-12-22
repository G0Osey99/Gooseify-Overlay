#include "ui/columns.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

#include "config.h"
#include "game/chat.h"
#include "imgui_internal.h"
#include "stats/notes.h"
#include "stats/session.h"
#include "ui/icons.h"
#include "ui/theme.h"
#include "ui/widgets.h"

namespace goose::ui::columns {

const std::vector<Column>& All() {
    constexpr unsigned kBed = 1, kSky = 2, kDuels = 4;
    static const std::vector<Column> all = {
        {"hp", "HP", "Health", true},
        {"seen", "Seen", "Games together before"},
        {"stars", "Stars", "Stars", false, kBed | kSky},
        {"title", "Title", "Title for this duel type, from its wins", false, kDuels},
        {"fkdr", "FKDR", "FKDR", false, kBed},
        {"mfkdr", "MFKDR", "Monthly FKDR (Urchin)", false, kBed},
        {"kdr", "KDR", "Kills/deaths", false, kSky | kDuels},
        {"wlr", "WLR", "Win/loss ratio"},
        {"bblr", "BBLR", "Beds broken/lost", false, kBed},
        {"finals", "Finals", "Final kills", false, kBed},
        {"kills", "Kills", "Kills", false, kSky | kDuels},
        {"wins", "Wins", "Wins"},
        {"beds", "Beds", "Beds broken", false, kBed},
        {"ws", "WS", "Winstreak", false, kBed | kDuels},
        {"best", "Best WS", "Best winstreak", false, kDuels},
        {"ping", "Ping", "Ping (Bordic)"},
        {"tags", "Tags", "Tags: the services' and your own notes"},
    };
    return all;
}

const Column* Find(const std::string& id) {
    for (const auto& c : All())
        if (id == c.id) return &c;
    return nullptr;
}

std::vector<std::string>& Configured(stats::GameMode mode, bool tab) {
    Config& c = Cfg();
    if (mode == stats::GameMode::SkyWars) return tab ? c.skywarsTabColumns : c.skywarsColumns;
    if (mode == stats::GameMode::Duels) return tab ? c.duelsTabColumns : c.duelsColumns;
    return tab ? c.tabColumns : c.overlayColumns;
}

namespace {
int g_shown = -1;  // a stats::GameMode picked in the menu; -1: the one being played
}
stats::Playing Shown() {
    const stats::Playing now = chat::NowPlaying();
    return g_shown < 0 || g_shown == (int)now.mode ? now : stats::Playing{(stats::GameMode)g_shown, 0};
}
void Show(stats::GameMode mode) { g_shown = (int)mode; }
void ShowPlayed() { g_shown = -1; }

const char* Missing(const std::string& id) {
    const Config& c = Cfg();
    if (id == "mfkdr" && (c.urchinKey.empty() || !c.urchinMonthly)) return "MFKDR needs an Urchin key, and Monthly FKDR on, under Services";
    if (id == "ping" && !c.bordicWinstreak) return "Ping needs Bordic's ping and winstreaks on, under Services";
    if (id == "tags" && c.urchinKey.empty() && c.xadiaKey.empty() && c.watcherKey.empty() && c.bordicKey.empty() && notes::Count() == 0)
        return "Tags needs a key for a tag service, under Services, or a note of your own";
    return nullptr;
}

std::vector<const Column*> Visible(stats::GameMode mode, bool tab) {
    // Below 720p the overlay would cover half the screen: leave out the totals, keep the ratios.
    const bool small = !tab && Font().height > 0 && Font().height < 720;
    std::vector<const Column*> out;
    for (const auto& id : Configured(mode, tab)) {
        const Column* col = Find(id);
        if (!col || !col->In(mode) || (col->tabOnly && !tab) || Missing(id))
            continue;
        const bool total = id == "finals" || id == "beds" || id == "bblr" || id == "kills" || (id == "wins" && mode != stats::GameMode::Duels);
        if (small && total) continue;
        out.push_back(col);
    }
    return out;
}

std::vector<const Column*> Short(stats::GameMode mode) {
    if (mode == stats::GameMode::Duels) return {Find("title"), Find("wlr")};
    return {Find("stars"), Find(mode == stats::GameMode::SkyWars ? "kdr" : "fkdr")};
}

void NameMarks(const Row& r, const ImVec2& from) {
    const ImVec2 end = ImGui::GetItemRectMax();
    const float gap = ImGui::GetFontSize() * 0.4f;
    if (r.out) {
        const float y = std::floor((from.y + end.y) * 0.5f) + 0.5f;
        ImGui::GetWindowDrawList()->AddLine({from.x, y}, {end.x, y}, ImGui::GetColorU32(T().text), 1.5f);
    }
    if (r.party) {
        ImGui::SameLine(0, gap);
        ImGui::TextColored(T().party, ICON_USERS);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("In your party");
    }
    if (r.respawn > 0 && !r.out) {
        ImGui::SameLine(0, gap);
        ImGui::TextColored(T().mild, "%ds", r.respawn);
    }
}

float RowPaddingY() { return Cfg().compactRows || (Font().height > 0 && Font().height < 720) ? 1.f : 4.f; }

namespace {

// A placeholder bar while a player's stats load.
void Skeleton(float width, bool right) {
    const float h = ImGui::GetTextLineHeight();
    ImVec2 p = ImGui::GetCursorScreenPos();
    if (right) p.x += (std::max)(0.f, ImGui::GetContentRegionAvail().x - width);
    const ImVec2 a{p.x, p.y + h * 0.25f}, b{p.x + width, p.y + h * 0.75f};
    ImGui::GetWindowDrawList()->AddRectFilled(a, b, ImGui::GetColorU32(ImVec4{1, 1, 1, 0.08f}), h * 0.25f);
    ImGui::Dummy({width, h});
}

// A small filled label, e.g. "Nick".
void Badge(const char* text, const ImVec4& color) {
    const ImVec2 size = ImGui::CalcTextSize(text);
    const float padX = ImGui::GetFontSize() * 0.35f;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddRectFilled(p, {p.x + size.x + padX * 2, p.y + size.y},
                                              ImGui::GetColorU32(ImVec4{color.x, color.y, color.z, 0.18f}),
                                              T().smallRounding);
    ImGui::SetCursorScreenPos({p.x + padX, p.y});
    ImGui::TextColored(color, "%s", text);
    ImGui::SameLine(0, padX);
    ImGui::Dummy({0, 0});
}

void Ratio(double v, const ImVec4& color) {
    char text[32];
    snprintf(text, sizeof text, "%.2f", v);
    RightText(color, text);
}
// Muted text over this cell and the empty ones after it, so it doesn't widen the column. Stops short of
// the next cell that has something in it.
void Across(const std::string& text, const std::vector<const Column*>& cols, const Column* from) {
    ImGuiTable* table = ImGui::GetCurrentTable();
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    float right = table->WorkRect.Max.x;
    int cell = ImGui::TableGetColumnIndex();
    for (size_t i = std::find(cols.begin(), cols.end(), from) - cols.begin() + 1; i < cols.size(); ++i) {
        const std::string id = cols[i]->id;
        ++cell;
        if (id == "hp" || id == "seen" || id == "ping" || id == "tags") {
            right = table->Columns[cell].WorkMinX - ImGui::GetStyle().CellPadding.x;
            break;
        }
    }
    const ImVec2 p = ImGui::GetCursorScreenPos(), end{(std::max)(p.x, right), p.y + ImGui::GetTextLineHeight()};
    ImGui::PushStyleColor(ImGuiCol_Text, T().textDim);
    w->DrawList->PushClipRect(p, end, false);
    ImGui::RenderTextEllipsis(w->DrawList, p, end, end.x, end.x, text.c_str(), nullptr, nullptr);
    w->DrawList->PopClipRect();
    ImGui::PopStyleColor();
    ImGui::Dummy({0, ImGui::GetTextLineHeight()});
}
void Number(int v, const ImVec4& color) { RightText(color, std::to_string(v)); }

}  // namespace

ImVec4 TeamColor(char team) {
    const int idx = team >= '0' && team <= '9' ? team - '0' : team - 'a' + 10;
    return idx < 0 || idx > 15 ? T().text : Rgb(T().mcPalette[idx]);
}

void TeamStripe(char team) {
    if (!team) return;
    const int idx = team >= '0' && team <= '9' ? team - '0' : team - 'a' + 10;
    if (idx < 0 || idx > 15) return;
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    const float h = ImGui::GetTextLineHeight();
    const float y = ImGui::GetCursorScreenPos().y;
    const float x = w->Pos.x + T().hudPadding.x * 0.4f;
    w->DrawList->AddRectFilled({x, y + 1}, {x + 3, y + h - 1}, ImGui::GetColorU32(Rgb(T().mcPalette[idx])), 1.5f);
}

void DrawCells(const Row& r, const std::vector<const Column*>& cols, const stats::Playing& now, bool menuOpen) {
    const stats::PlayerStats& s = *r.s;
    const bool bedwars = now.mode == stats::GameMode::Bedwars;
    const stats::BedwarsRecord bed = s.Bed(now);
    const stats::Record& rec = now.mode == stats::GameMode::SkyWars ? s.sky.all : s.duels.Of(now.duel);  // unused in Bed Wars
    const ImVec4 plain = r.self ? T().textBright : T().text;
    const bool ok = s.state == stats::State::Ok;
    const float skeleton = ImGui::GetFontSize() * 1.6f;
    // Placeholder bars only while stats are coming: names in hubs and pregame lobbies aren't looked up.
    auto pending = [&](const Column& col) {
        if (s.requested) Skeleton(skeleton, RightAligned(col));
        else RightText(T().textUnknown, "-");
    };
    bool stateShown = false;  // the row's state is said once, in the first stats column
    for (const Column* col : cols) {
        ImGui::TableNextColumn();
        const std::string id = col->id;
        if (id == "hp") {
            if (r.tab && r.tab->health >= 0)
                Number(r.tab->health, r.tab->health >= 15 ? T().good : r.tab->health >= 8 ? T().mild : T().bad);
            continue;
        }
        if (id == "seen") {
            if (r.seen > 0) RightText(r.seen >= 3 ? T().caution : T().textSoft, std::to_string(r.seen) + "x");
            continue;
        }
        if (id == "ping") {
            // Hypixel sends every player's ping as 1 or 0, so prefer Bordic's recorded average.
            if (s.pingAvg > 0) {
                RightText(PingColor(s.pingAvg), std::to_string(s.pingAvg), PingAge(s.pingDay));  // and how old Bordic's figure is
            } else if (r.tab && r.tab->ping > 1) {
                Number(r.tab->ping, PingColor(r.tab->ping));
            } else {
                RightText(T().textUnknown, "-");
            }
            continue;
        }
        if (id == "tags") {
            DrawTags(s);
            continue;
        }
        if (!ok) {
            if (stateShown) {
                if (s.state == stats::State::Pending) pending(*col);
                continue;
            }
            stateShown = true;
            switch (s.state) {
                case stats::State::Pending: pending(*col); break;
                case stats::State::Nicked: Badge("Nick", T().bad); break;
                case stats::State::NoKey: RightText(T().textUnknown, "-"); break;  // DrawKeyProblem says why
                case stats::State::Error: {
                    std::string text = s.error.empty() ? "Lookup failed" : s.error;
                    text[0] = (char)std::toupper((unsigned char)text[0]);
                    if (menuOpen) {  // the HUDs only take clicks while the menu is open
                        ImGui::PushID(s.name.c_str());
                        ImGui::PushStyleColor(ImGuiCol_Button, T().none);
                        ImGui::PushStyleColor(ImGuiCol_Text, T().textSoft);
                        if (ImGui::SmallButton(ICON_ROTATE_CCW)) stats::Retry(s.name);
                        ImGui::PopStyleColor(2);
                        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Look up %s again", s.name.c_str());
                        ImGui::PopID();
                        ImGui::SameLine(0, 4);
                    }
                    Across(text, cols, col);
                    break;
                }
                default: break;
            }
            continue;
        }
        if (id == "stars") {
            LevelCell(s.LevelText(now.mode));
        } else if (id == "title") {
            const stats::DuelTitle title = stats::TitleFor(now.duel, rec.wins);
            if (title.text.empty()) ImGui::TextColored(T().textUnknown, "-");
            else {
                ImGui::TextColored(TeamColor(title.color), "%s", title.text.c_str());
            }
        } else if (id == "fkdr") Ratio(bed.Fkdr(), FkdrColor(bed.Fkdr()));
        else if (id == "mfkdr") {
            if (!s.HasMonthly() || (s.monthlyFinals == 0 && s.monthlyFinalDeaths == 0))
                RightText(T().textUnknown, "-");
            else
                Ratio(s.Mfkdr(), FkdrColor(s.Mfkdr()));
        } else if (id == "wlr") {
            const double wlr = bedwars ? bed.Wlr() : rec.Wlr();
            Ratio(wlr, now.mode == stats::GameMode::Duels ? RatioColor(now.mode, wlr) : plain);
        } else if (id == "kdr") Ratio(rec.Kdr(), now.mode == stats::GameMode::SkyWars ? RatioColor(now.mode, rec.Kdr()) : plain);
        else if (id == "bblr") Ratio(bed.Bblr(), plain);
        else if (id == "kills") Number(rec.kills, T().text);
        else if (id == "finals") Number(bed.finals, T().text);
        else if (id == "wins") Number(bedwars ? bed.wins : rec.wins, T().text);
        else if (id == "beds") Number(bed.beds, T().text);
        else if (id == "ws" && bedwars && !now.bedwars) DrawWinstreak(s);
        else if (id == "ws" || id == "best") {
            const int ws = id != "ws" ? rec.bestWinstreak : bedwars ? bed.winstreak : rec.winstreak;
            RightText(ws < 0 ? T().textUnknown : T().text, ws < 0 ? "?" : std::to_string(ws));  // "?": hidden
        }
    }
}

void DrawSummary(const Summary& lobby, stats::GameMode mode) {
    if (!lobby.known && !lobby.tagged && !lobby.nicked) return;
    const float gap = ImGui::GetFontSize() * 0.9f, inner = ImGui::GetFontSize() * 0.35f;
    bool first = true;
    auto next = [&](float space) {
        if (!first) ImGui::SameLine(0, space);
        first = false;
    };
    if (lobby.known) {
        next(0);
        ImGui::TextColored(T().textDim, "Average");
        next(gap);
        if (mode == stats::GameMode::Bedwars) {
            LevelInline(stats::BedwarsLevelText((int)std::lround(lobby.experience)));
        } else {
            ImGui::TextColored(T().text, "%.0f", lobby.experience);
            next(inner);
            ImGui::TextColored(T().textDim, mode == stats::GameMode::Duels ? "wins" : "stars");
        }
        next(gap);
        ImGui::TextColored(RatioColor(mode, lobby.ratio), "%.2f", lobby.ratio);
        next(inner);
        ImGui::TextColored(T().textDim, "%s", stats::RatioName(mode));
    }
    if (lobby.tagged) {
        next(gap);
        ImGui::TextColored(T().bad, "%d tagged", lobby.tagged);
    }
    if (lobby.nicked) {
        next(gap);
        ImGui::TextColored(T().caution, "%d nicked", lobby.nicked);
    }
}

void DrawTeams(const std::vector<Team>& teams, stats::GameMode mode) {
    if (teams.empty()) return;
    const float gap = ImGui::GetFontSize() * 0.9f, inner = ImGui::GetFontSize() * 0.35f;
    ImGui::TextColored(T().textDim, "Teams");
    const float line = ImGui::GetCursorScreenPos().x + ImGui::GetFontSize() * 28;  // about as wide as the table
    for (const Team& t : teams) {
        ImGui::SameLine(0, gap);
        if (ImGui::GetCursorScreenPos().x + ImGui::GetFontSize() * 4 > line) ImGui::NewLine();
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * (t.Out() ? 0.5f : 1.f));
        if (t.strongest) {
            ImGui::TextColored(T().caution, ICON_TROPHY);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Strongest team, by %s and %s", stats::RatioName(mode), mode == stats::GameMode::Duels ? "wins" : "stars");
            ImGui::SameLine(0, inner);
        }
        const ImVec2 from = ImGui::GetCursorScreenPos();
        ImGui::PushFont(FontFor(Font().hudStrong));
        // Duels don't all have team letters.
        const std::string name = t.letter ? std::string(1, t.letter) : t.self ? "You" : teams.size() == 2 ? "Them" : "?";
        ImGui::TextColored(TeamColor(t.team), "%s", name.c_str());
        ImGui::PopFont();
        if (t.live) {
            ImGui::SameLine(0, inner);
            if (t.bed) ImGui::TextColored(T().good, ICON_BED);
            else if (t.Out()) ImGui::TextColored(T().bad, ICON_X);
            else ImGui::TextColored(T().mild, ICON_USER "%d", t.left);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip(t.bed ? "Bed still there" : t.Out() ? "Eliminated" : "Bed gone, %d left", t.left);
        }
        if (t.known) {
            ImGui::SameLine(0, inner);
            ImGui::TextColored(RatioColor(mode, t.ratio), "%.2f", t.ratio);
        } else if (!t.live) {
            ImGui::SameLine(0, inner);
            ImGui::TextColored(T().textUnknown, "-");
        }
        ImGui::PopStyleVar();
        if (t.self) {
            const ImVec2 to = ImGui::GetItemRectMax();
            ImGui::GetWindowDrawList()->AddLine({from.x, to.y}, {to.x, to.y}, ImGui::GetColorU32(T().textBright), 1.5f);
        }
    }
}

void DrawKeyProblem() {
    const stats::KeyState key = stats::Key();
    if (key == stats::KeyState::Ok) return;
    ImGui::TextColored(T().bad, "%s", key == stats::KeyState::Refused ? "Hypixel refused your API key. Change it in the menu, under Services"
                                                                      : "Add your Hypixel API key in the menu to see stats");
}

bool Chooser(const char* id, stats::GameMode mode, bool tab) {
    std::vector<std::string>& configured = Configured(mode, tab);
    bool changed = false;
    ImGui::PushID(id);
    // Shown columns first, in their order (draggable), then the hidden ones.
    std::vector<std::string> order = configured;
    for (const auto& c : All())
        if ((!c.tabOnly || tab) && c.In(mode) && std::find(order.begin(), order.end(), c.id) == order.end()) order.push_back(c.id);
    const float pad = ImGui::GetStyle().FramePadding.x;
    float x = 0;
    const float avail = ImGui::GetContentRegionAvail().x;
    for (size_t i = 0; i < order.size(); ++i) {
        const Column* col = Find(order[i]);
        if (!col || !col->In(mode)) continue;
        const bool on = std::find(configured.begin(), configured.end(), order[i]) != configured.end();
        const char* missing = Missing(order[i]);
        const float w = ImGui::CalcTextSize(col->header).x + pad * 2 + ImGui::GetFontSize() * 1.4f;
        if (i && x + w < avail) ImGui::SameLine(0, 6);
        else x = 0;
        x += w + 6;
        ImGui::PushID((int)i);
        ImGui::PushStyleColor(ImGuiCol_Button, on ? T().raised : T().none);
        ImGui::PushStyleColor(ImGuiCol_Text, on && !missing ? T().text : T().textDim);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1);
        ImGui::PushStyleColor(ImGuiCol_Border, on ? T().hairline : ImVec4{T().text.x, T().text.y, T().text.z, 0.12f});
        std::string label = std::string(on && missing ? ICON_EYE_OFF " " : on ? ICON_CHECK " " : ICON_X " ") + col->header;
        if (ImGui::Button(label.c_str())) {
            if (on) std::erase(configured, order[i]);
            else configured.push_back(order[i]);
            changed = true;
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s%s%s%s", col->name, missing ? "\n" : "", missing ? missing : "", on ? "\nDrag to reorder" : "");
        if (on && ImGui::BeginDragDropSource()) {
            ImGui::SetDragDropPayload("goose_col", order[i].c_str(), order[i].size() + 1);
            ImGui::TextUnformatted(col->header);
            ImGui::EndDragDropSource();
        }
        if (on && ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload* p = ImGui::AcceptDragDropPayload("goose_col")) {
                const std::string moved = (const char*)p->Data;
                auto from = std::find(configured.begin(), configured.end(), moved);
                auto to = std::find(configured.begin(), configured.end(), order[i]);
                if (from != configured.end() && to != configured.end() && from != to) {
                    const size_t ti = to - configured.begin();
                    configured.erase(from);
                    configured.insert(configured.begin() + (std::min)(ti, configured.size()), moved);
                    changed = true;
                }
            }
            ImGui::EndDragDropTarget();
        }
        ImGui::PopStyleColor(3);
        ImGui::PopStyleVar();
        ImGui::PopID();
    }
    ImGui::PopID();
    for (const auto& c : configured)  // ticked, but nothing to show
        if (const char* missing = Find(c) && Find(c)->In(mode) ? Missing(c) : nullptr) {
            ImGui::PushFont(Font().menuSmall);
            ImGui::TextColored(T().textDim, "%s", missing);
            ImGui::PopFont();
        }
    return changed;
}

}  // namespace goose::ui::columns
