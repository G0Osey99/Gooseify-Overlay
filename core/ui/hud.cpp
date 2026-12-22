// The shared HUD panel, the HUD editor and layout profiles.
#include "ui/hud.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <map>
#include <optional>

#include "imgui_internal.h"
#include "ui/controls.h"
#include "ui/icons.h"
#include "ui/place.h"
#include "ui/screens.h"
#include "ui/theme.h"
#include "ui/widgets.h"

namespace goose::ui::hud {

namespace {

// Starting places, clear of the chat (bottom left) and the hotbar (bottom centre).
const Spec kSpecs[Count] = {
    {"overlay", "Player overlay", "Players", ICON_SWORDS, "Bed Wars", {0, 12, 12}},
    {"session", "Session Stats", "Session", ICON_TROPHY, "Session Stats", {2, 12, 300}},
    {"game", "Game HUD", "Game", ICON_TIMER, "Game", {3, 12, 12}},
    {"quests", "Quests", "Quests", ICON_LIST_CHECKS, "Quests", {1, 12, 200}},
    {"notify", "Notifications", "Notifications", ICON_BELL, nullptr, {1, 12, 12}},
};

struct State {
    ImVec2 pos{0, 0}, size{0, 0};
    int frame = -1;  // ImGui frame it was last drawn on
    bool sample = false;
    ImRect extras;  // around the extra windows it placed (notifications), as of extrasFrame
    int extrasFrame = -1;
};
State g_state[Count];
Id g_current = Overlay;
bool g_editing = false;
int g_selected = -1;
bool g_moving = false;  // a HUD is being dragged
Id g_extra = Overlay;   // whose extra window is being drawn
ImVec2 g_dragStart;
bool g_dirty = false;
std::vector<std::pair<ImVec2, ImVec2>> g_guides;  // lines to draw this frame (snapped edges)

float K() { return ImGui::GetIO().DisplaySize.y / 1080.f; }  // layout units to pixels

ImVec2 PosFor(const HudLayout& l, ImVec2 size) {
    const ImVec2 d = ImGui::GetIO().DisplaySize;
    const float k = K();
    ImVec2 p{l.anchor & 1 ? d.x - l.x * k - size.x : l.x * k, l.anchor & 2 ? d.y - l.y * k - size.y : l.y * k};
    // Keep at least part of it on screen, whatever the window size did.
    p.x = std::clamp(p.x, -size.x * 0.5f, (std::max)(0.f, d.x - size.x * 0.5f));
    p.y = std::clamp(p.y, 0.f, (std::max)(0.f, d.y - 24));
    return {std::floor(p.x), std::floor(p.y)};
}

// The layout for a HUD whose top-left is at p: anchored to the corner nearest its centre.
HudLayout FromRect(ImVec2 p, ImVec2 size, const HudLayout& keep) {
    const ImVec2 d = ImGui::GetIO().DisplaySize;
    const float k = K();
    HudLayout l = keep;
    const bool right = p.x + size.x * 0.5f > d.x * 0.5f, bottom = p.y + size.y * 0.5f > d.y * 0.5f;
    l.anchor = (right ? 1 : 0) | (bottom ? 2 : 0);
    l.x = (right ? d.x - p.x - size.x : p.x) / k;
    l.y = (bottom ? d.y - p.y - size.y : p.y) / k;
    return l;
}

// Whether this HUD is where Gooseify put it (a starting place or a built-in profile's), not where the
// user did.
bool Unmoved(Id id);

place::Box BoxOf(ImVec2 p, ImVec2 size) { return {p.x, p.y, size.x, size.y}; }

// Moves p so the HUD lines up with a screen edge (at the margin), the centre, or another HUD's edge,
// when one is within reach. Records the guide lines to draw.
ImVec2 Snap(Id id, ImVec2 p, ImVec2 size) {
    if (!Cfg().snapHuds || ImGui::GetIO().KeyAlt) return p;
    const ImVec2 d = ImGui::GetIO().DisplaySize;
    const float k = K(), reach = 8 * k, margin = 12 * k, gap = 8 * k;
    struct Cand {
        float value;  // the snapped top-left coordinate
        float line;   // where to draw the guide
    };
    std::vector<Cand> xs = {{margin, margin}, {d.x - margin - size.x, d.x - margin}, {(d.x - size.x) * 0.5f, d.x * 0.5f}};
    std::vector<Cand> ys = {{margin, margin}, {d.y - margin - size.y, d.y - margin}, {(d.y - size.y) * 0.5f, d.y * 0.5f}};
    const int frame = ImGui::GetFrameCount();
    for (int i = 0; i < Count; ++i) {
        const State& o = g_state[i];
        if (i == id || o.frame < frame - 1) continue;
        const ImVec2 a = o.pos, b{o.pos.x + o.size.x, o.pos.y + o.size.y};
        xs.push_back({a.x, a.x});                    // left edges line up
        xs.push_back({b.x - size.x, b.x});           // right edges line up
        xs.push_back({b.x + gap, b.x + gap * 0.5f});  // just right of it
        xs.push_back({a.x - gap - size.x, a.x - gap * 0.5f});
        ys.push_back({a.y, a.y});
        ys.push_back({b.y - size.y, b.y});
        ys.push_back({b.y + gap, b.y + gap * 0.5f});  // just below it
        ys.push_back({a.y - gap - size.y, a.y - gap * 0.5f});
    }
    auto best = [&](const std::vector<Cand>& cands, float v) -> const Cand* {
        const Cand* out = nullptr;
        for (const auto& c : cands)
            if (std::fabs(c.value - v) <= reach && (!out || std::fabs(c.value - v) < std::fabs(out->value - v))) out = &c;
        return out;
    };
    if (const Cand* c = best(xs, p.x)) {
        p.x = c->value;
        g_guides.push_back({{c->line, 0}, {c->line, d.y}});
    }
    if (const Cand* c = best(ys, p.y)) {
        p.y = c->value;
        g_guides.push_back({{0, c->line}, {d.x, c->line}});
    }
    return p;
}

float Overlap(const ImRect& a, const ImRect& b) {
    const float w = (std::min)(a.Max.x, b.Max.x) - (std::max)(a.Min.x, b.Min.x);
    const float h = (std::min)(a.Max.y, b.Max.y) - (std::max)(a.Min.y, b.Min.y);
    return w > 0 && h > 0 ? w * h : 0;
}

bool Drawn(int id) { return g_state[id].frame >= ImGui::GetFrameCount() - 1; }

// Everything a HUD covers: its panel and the extra windows around it.
ImRect Covers(int id) {
    const State& st = g_state[id];
    ImRect r(st.pos, {st.pos.x + st.size.x, st.pos.y + st.size.y});
    if (st.extrasFrame >= ImGui::GetFrameCount() - 1) r.Add(st.extras);
    return r;
}

// Where a panel of this size goes beside `subject`: wholly on screen, never over the subject if there's
// any other place, and over as little of `others` as possible. Below it first, then above, then beside.
ImVec2 PlaceBeside(const ImRect& subject, ImVec2 size, const std::vector<ImRect>& others) {
    const ImVec2 d = ImGui::GetIO().DisplaySize;
    const float gap = 8 * K(), margin = 12 * K();
    const float left = subject.Min.x, right = subject.Max.x - size.x, top = subject.Min.y, bottom = subject.Max.y - size.y;
    const float below = subject.Max.y + gap, above = subject.Min.y - gap - size.y;
    const float after = subject.Max.x + gap, before = subject.Min.x - gap - size.x;
    const ImVec2 places[] = {{left, below},  {right, below}, {left, above},    {right, above},
                             {after, top},   {before, top},  {after, bottom},  {before, bottom},
                             {(d.x - size.x) * 0.5f, (d.y - size.y) * 0.5f}};
    ImVec2 best;
    float bestCost = FLT_MAX;
    for (ImVec2 p : places) {
        p.x = std::floor(std::clamp(p.x, margin, (std::max)(margin, d.x - margin - size.x)));
        p.y = std::floor(std::clamp(p.y, margin, (std::max)(margin, d.y - margin - size.y)));
        const ImRect r(p, {p.x + size.x, p.y + size.y});
        float cost = Overlap(r, subject) * 1000;
        for (const ImRect& o : others) cost += Overlap(r, o);
        if (cost < bestCost) {
            best = p;
            bestCost = cost;
        }
    }
    return best;
}

// An editor window's size last frame, or a guess before it has been drawn.
ImVec2 WindowSize(const char* name, ImVec2 guess) {
    const ImGuiWindow* w = ImGui::FindWindowByName(name);
    return w && w->Size.x > 32 ? w->Size : guess;
}

// Profiles that ship with Gooseify.
LayoutProfile BuiltIn(const std::string& name) {
    LayoutProfile p;
    p.name = name;
    for (int i = 0; i < Count; ++i) {
        p.layouts[kSpecs[i].key] = kSpecs[i].layout;
        p.visible[kSpecs[i].key] = true;
    }
    if (name == "Minimal") {  // the overlay and the Game HUD, a little smaller
        p.visible["session"] = p.visible["quests"] = false;
        p.layouts["overlay"].scale = 0.9f;
        p.layouts["game"].scale = 0.9f;
    } else if (name == "Streaming") {  // everything on the right, leaving the left for a camera and chat
        p.layouts["overlay"] = {1, 12, 12};
        p.layouts["notify"] = {0, 12, 12};
        p.layouts["session"] = {3, 12, 140};
        p.layouts["game"] = {3, 12, 12};
        p.layouts["quests"] = {3, 12, 12};
    }
    return p;
}
const char* const kBuiltIns[] = {"Default", "Minimal", "Streaming"};

bool Unmoved(Id id) {
    static const std::array<LayoutProfile, std::size(kBuiltIns)> builtIns = {BuiltIn(kBuiltIns[0]), BuiltIn(kBuiltIns[1]), BuiltIn(kBuiltIns[2])};
    const HudLayout& l = Layout(id);
    return std::any_of(builtIns.begin(), builtIns.end(), [&](const LayoutProfile& p) {
        const HudLayout& b = p.layouts.at(kSpecs[id].key);
        return b.anchor == l.anchor && std::fabs(b.x - l.x) < 0.5f && std::fabs(b.y - l.y) < 0.5f;
    });
}

// Where a HUD goes: where its layout says, but one the user hasn't moved makes way for the others. How
// tall they are depends on the lobby and the window, so no fixed starting places could fit them all.
ImVec2 Place(Id id, ImVec2 size) {
    const ImVec2 p = PosFor(Layout(id), size);
    if (id == Overlay || size.x <= 0 || !Unmoved(id)) return p;
    // Who goes first: the ones the user placed, then in this order.
    static constexpr int kTurn[Count] = {0, 3, 2, 4, 1};  // overlay, session, game, quests, notifications
    std::vector<place::Box> taken;
    for (int i = 0; i < Count; ++i) {
        const State& o = g_state[i];
        if (i == id || !Drawn(i)) continue;
        if (i == Overlay || !Unmoved((Id)i) || kTurn[i] < kTurn[id]) taken.push_back(BoxOf(o.pos, o.size));
    }
    const ImVec2 d = ImGui::GetIO().DisplaySize;
    const float k = K();
    const place::Box chat{0, d.y - 300 * k, d.x * 0.35f, 300 * k};
    const place::Box b = place::Apart(BoxOf(p, size), taken, chat, d.x, d.y, 12 * k, 8 * k);
    return {b.x, b.y};
}

// How much to scale the HUD fonts for a HUD of this size: never so small that its smallest text is
// under 12 px, and exactly 1 when it's near it, which is sharpest.
float TextScale(const HudLayout& l) {
    const Fonts& f = Font();
    const float wanted = std::clamp(f.height / 56.f, 12.f, 40.f) * Cfg().hudScale * l.scale / f.hud->FontSize;
    const float scale = (std::max)(wanted, 12 / f.hudSmall->FontSize);
    return std::fabs(scale - 1) < 0.04f ? 1.f : scale;
}

// What the last change to the profiles replaced.
struct Before {
    std::string what;
    std::map<std::string, HudLayout> layouts;
    std::vector<LayoutProfile> profiles;
    bool visible[Count];
};
std::optional<Before> g_before;

void Remember(std::string what) {
    Before b{std::move(what), {}, Cfg().layoutProfiles, {}};
    for (int i = 0; i < Count; ++i) {
        b.layouts[kSpecs[i].key] = Layout((Id)i);
        b.visible[i] = Visible((Id)i);
    }
    g_before = std::move(b);
}

}  // namespace

const Spec& Get(Id id) { return kSpecs[id]; }

HudLayout& Layout(Id id) {
    auto& layouts = Cfg().hudLayouts;
    auto it = layouts.find(kSpecs[id].key);
    if (it != layouts.end()) return it->second;
    HudLayout l = kSpecs[id].layout;
    // Before layouts, HUD positions were ImGui window positions in imgui.ini: keep them.
    if (kSpecs[id].legacyName) {
        if (const ImGuiWindowSettings* s = ImGui::FindWindowSettingsByID(ImHashStr(kSpecs[id].legacyName))) {
            l.anchor = 0;
            l.x = s->Pos.x / K();
            l.y = s->Pos.y / K();
        }
    } else if (id == Notify && Cfg().notifyX >= 0) {
        const ImVec2 d = ImGui::GetIO().DisplaySize;
        l.anchor = 0;
        l.x = Cfg().notifyX * d.x / K();
        l.y = Cfg().notifyY * d.y / K();
    }
    return layouts.emplace(kSpecs[id].key, l).first->second;
}

bool& Visible(Id id) {
    Config& c = Cfg();
    switch (id) {
        case Overlay: return c.overlayVisible;
        case Session: return c.sessionHud;
        case Game: return c.gameHud;
        case Quests: return c.questsHud;
        default: return c.notifications;
    }
}

ImVec2 PlacedPos(Id id, ImVec2 size) { return Place(id, size); }

float PastOthers(Id id, float x, float y, ImVec2 size, bool up) {
    const float gap = 8 * K();
    for (int tries = 0; tries < Count; ++tries) {
        bool moved = false;
        for (int i = 0; i < Count; ++i) {
            const State& o = g_state[i];
            if (i == id || !Drawn(i) || place::Overlap(BoxOf({x, up ? y - size.y : y}, size), BoxOf(o.pos, o.size)) <= 0) continue;
            y = up ? o.pos.y - gap : o.pos.y + o.size.y + gap;
            moved = true;
        }
        if (!moved) break;
    }
    return y;
}

namespace {
void PushPanel(const HudLayout& l, bool border, ImVec4 borderColor, float alpha) {
    const Theme& t = T();
    ImVec4 panel = t.hudPanel;
    panel.w *= (std::max)(l.opacity, kMinHudOpacity);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, panel);
    ImGui::PushStyleColor(ImGuiCol_Border, borderColor);
    ImGui::PushStyleColor(ImGuiCol_TableHeaderBg, t.none);
    ImGui::PushStyleColor(ImGuiCol_TableRowBgAlt, t.rowStripe);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, t.hudRounding);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, t.hudPadding);
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, t.hudCellPadding);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {8, 4});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, border ? 1.f : 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha);
    ImGui::PushFont(Font().hud);
}
void PopPanel() {
    ImGui::PopFont();
    ImGui::PopStyleVar(6);
    ImGui::PopStyleColor(4);
}
constexpr ImGuiWindowFlags kPanelFlags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
                                         ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoScrollbar |
                                         ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav |
                                         ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings;
}  // namespace

bool BeginExtra(Id id, const char* name, ImVec2 pos, ImVec2 pivot, float alpha) {
    const HudLayout& l = Layout(id);
    g_extra = id;
    ImGui::SetNextWindowPos(pos, ImGuiCond_Always, pivot);
    PushPanel(l, false, T().hudBorder, alpha);
    const bool open = ImGui::Begin(name, nullptr, kPanelFlags | ImGuiWindowFlags_NoInputs);
    if (open) ImGui::SetWindowFontScale(TextScale(l));
    return open;
}

void EndExtra() {
    const ImGuiWindow* w = ImGui::GetCurrentWindow();
    const ImRect r(w->Pos, {w->Pos.x + w->Size.x, w->Pos.y + w->Size.y});
    State& st = g_state[g_extra];
    if (st.extrasFrame == ImGui::GetFrameCount()) st.extras.Add(r);
    else st.extras = r;
    st.extrasFrame = ImGui::GetFrameCount();
    ImGui::End();
    PopPanel();
}

ImVec2 LastPos(Id id) { return g_state[id].pos; }
ImVec2 LastSize(Id id) { return g_state[id].size; }

bool Begin(Id id, bool menuOpen, bool hasData) {
    g_current = id;
    State& st = g_state[id];
    st.sample = g_editing || (menuOpen && !hasData);
    const HudLayout& l = Layout(id);
    ImGui::SetNextWindowPos(Place(id, st.size), ImGuiCond_Always);
    const bool selected = g_editing && g_selected == id;
    // Edges show while arranging; the selected HUD's in the accent.
    PushPanel(l, menuOpen, selected ? T().accent : T().hudBorder, 1);
    ImGuiWindowFlags flags = kPanelFlags;
    if (!menuOpen) flags |= ImGuiWindowFlags_NoInputs;  // click-through while you play
    char name[48];
    snprintf(name, sizeof name, "##hud_%s", kSpecs[id].key);
    const bool open = ImGui::Begin(name, nullptr, flags);
    if (open) ImGui::SetWindowFontScale(TextScale(l));
    return open;
}

bool Sample() { return g_state[g_current].sample; }

void Header(const std::string& detail, const char* title) {
    const bool label = Sample() && !g_editing;  // live preview in the menu: say it's made up
    HudTitle(kSpecs[g_current].icon, title ? title : kSpecs[g_current].title, label ? (detail.empty() ? "Sample" : detail + "  \xC2\xB7  sample") : detail);
}

void Empty(const char* text) {
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ImGui::GetFontSize() * 16);
    ImGui::TextColored(T().textDim, "%s", text);
    ImGui::PopTextWrapPos();
}

void End() {
    const Id id = g_current;
    State& st = g_state[id];
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    st.pos = w->Pos;
    st.size = w->Size;
    st.frame = ImGui::GetFrameCount();
    if (g_editing) {
        // The whole panel is the drag handle. ItemAdd without ItemSize, so the window doesn't grow.
        const ImRect r(w->Pos, {w->Pos.x + w->Size.x, w->Pos.y + w->Size.y});
        const ImGuiID hid = w->GetID("##move");
        ImGui::ItemAdd(r, hid);
        bool hovered = false, held = false;
        ImGui::ButtonBehavior(r, hid, &hovered, &held, ImGuiButtonFlags_PressedOnClick);
        if (ImGui::IsItemActivated()) {
            g_selected = id;
            g_dragStart = st.pos;
        }
        if (held && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {  // past a click's wobble: a click only selects
            const ImVec2 delta = ImGui::GetMouseDragDelta(ImGuiMouseButton_Left, 0);
            const ImVec2 p = Snap(id, {g_dragStart.x + delta.x, g_dragStart.y + delta.y}, st.size);
            Layout(id) = FromRect(p, st.size, Layout(id));
            g_dirty = true;
            g_moving = true;
        }
        if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
        if (hovered && g_selected != id)
            w->DrawList->AddRect(r.Min, r.Max, ImGui::GetColorU32(ImVec4{T().text.x, T().text.y, T().text.z, 0.35f}), T().hudRounding, 0, 1.5f);
    }
    ImGui::End();
    PopPanel();
    if (g_dirty && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        SaveConfig();
        g_dirty = false;
    }
}

bool Editing() { return g_editing; }
const char* MenuPage(Id id) { return id == Overlay ? "Overlay" : id == Notify ? "Alerts" : "HUDs"; }

void SetEditing(bool on) {
    if (g_editing && !on && g_dirty) SaveConfig();
    g_editing = on;
    g_selected = -1;
    g_dirty = false;
    g_moving = false;
}

void EditorBackdrop() {
    g_guides.clear();
    const ImVec2 d = ImGui::GetIO().DisplaySize;
    ImGui::GetBackgroundDrawList()->AddRectFilled({0, 0}, d, IM_COL32(0, 0, 0, 150));
}

void EditorChrome() {
    const Theme& t = T();
    const ImVec2 d = ImGui::GetIO().DisplaySize;
    ImDrawList* fg = ImGui::GetForegroundDrawList();
    for (const auto& [a, b] : g_guides) fg->AddLine(a, b, ImGui::GetColorU32(ImVec4{t.accent.x, t.accent.y, t.accent.z, 0.8f}), 1);

    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) g_moving = false;

    // The toolbar: top centre, or bottom centre when a HUD is in the way there.
    const float edge = 12 * K(), scale = Font().uiScale;
    const ImVec2 bar = WindowSize("##hud_editor", {520 * scale, 110 * scale});
    ImRect barTop({(d.x - bar.x) * 0.5f, edge}, {(d.x + bar.x) * 0.5f, edge + bar.y});
    ImRect barBottom({barTop.Min.x, d.y - edge - bar.y}, {barTop.Max.x, d.y - edge});
    float atTop = 0, atBottom = 0;
    for (int i = 0; i < Count; ++i) {
        if (!Drawn(i)) continue;
        atTop += Overlap(barTop, Covers(i));
        atBottom += Overlap(barBottom, Covers(i));
    }
    static bool low = false;
    const bool pressed = ImGui::IsMouseDown(ImGuiMouseButton_Left);  // nothing moves out from under a held slider
    if (!pressed) low = atTop > atBottom;
    ImGui::SetNextWindowPos({d.x * 0.5f, low ? d.y - edge : edge}, ImGuiCond_Always, {0.5f, low ? 1.f : 0.f});
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1);  // so an empty checkbox can be seen
    ImGui::PushStyleColor(ImGuiCol_Border, t.hairline);
    ImGui::Begin("##hud_editor", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoFocusOnAppearing);
    ImGui::AlignTextToFramePadding();  // on the buttons' line
    ImGui::PushFont(Font().menuStrong);
    ImGui::TextUnformatted(ICON_LAYOUT_TEMPLATE "  Edit HUD layout");
    ImGui::PopFont();
    ImGui::SameLine(0, 24);
    if (ImGui::Checkbox("Snap", &Cfg().snapHuds)) SaveConfig();
    ImGui::SameLine();
    ImGui::SetNextItemWidth(160 * Font().uiScale);
    if (ImGui::BeginCombo("##profile", "Apply a profile")) {
        for (const auto& name : ProfileNames())
            if (ImGui::Selectable(name.c_str())) ApplyProfile(name);
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (const std::string undo = UndoText(); !undo.empty()) {
        if (ImGui::Button(ICON_ROTATE_CCW "  Undo")) Undo();
        ImGui::SetItemTooltip("%s", undo.c_str());
        ImGui::SameLine();
    }
    if (ImGui::Button("Done")) SetEditing(false);
    ImGui::PushFont(Font().menuSmall);
    ImGui::TextColored(t.textDim, "Drag a HUD to move it. It snaps to edges, the centre and other HUDs; hold Alt to place it freely.");
    // Every HUD, to show or hide it.
    for (int i = 0; i < Count; ++i) {
        if (i) ImGui::SameLine(0, 16 * scale);  // further from the last label than from its own
        bool& on = Visible((Id)i);
        const bool useless = i == Quests && !Cfg().sessionHud;  // they come with Session Stats' requests
        ImGui::BeginDisabled(useless);
        if (ImGui::Checkbox(kSpecs[i].name, &on)) SaveConfig();
        ImGui::EndDisabled();
        if (useless) ImGui::SetItemTooltip("Needs Session stats");
    }
    ImGui::PopFont();
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();

    // Settings for the selected HUD, beside it. Out of the way while it's being moved.
    if (g_selected < 0 || g_moving) return;
    const Id id = (Id)g_selected;
    if (!Drawn(id)) return;  // hidden
    std::vector<ImRect> others = {low ? barBottom : barTop};
    for (int i = 0; i < Count; ++i)
        if (i != id && Drawn(i)) others.push_back(Covers(i));
    static ImVec2 at;
    static int atFrame = -10;
    if (!pressed || atFrame < ImGui::GetFrameCount() - 1) at = PlaceBeside(Covers(id), WindowSize("##hud_selected", {300 * scale, 150 * scale}), others);
    atFrame = ImGui::GetFrameCount();
    ImGui::SetNextWindowPos(at);
    ImGui::Begin("##hud_selected", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoFocusOnAppearing);
    HudLayout& l = Layout(id);
    ImGui::PushFont(Font().menuStrong);
    ImGui::TextUnformatted(kSpecs[id].name);
    ImGui::PopFont();
    bool changed = false;
    auto slider = [&](const char* label, float* v, float min, float max, const char* format) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(label);
        ImGui::SameLine(ImGui::GetStyle().WindowPadding.x + 56 * scale);
        return controls::ValueSlider(label, v, min, max, format, 160 * scale);
    };
    changed |= slider("Size", &l.scale, 0.6f, 1.6f, "%.2fx");
    float pct = l.opacity * 100;
    if (slider("Opacity", &pct, kMinHudOpacity * 100, 100, "%.0f%%")) {
        l.opacity = pct / 100;
        changed = true;
    }
    if (ImGui::Button(ICON_SETTINGS "  Settings")) {
        SetEditing(false);  // back to the menu, on the page with this HUD's own
        ShowMenuPage(MenuPage(id));
    }
    ImGui::SameLine();
    if (ImGui::Button(ICON_ROTATE_CCW "  Reset position")) {
        const HudLayout def = kSpecs[id].layout;
        l.anchor = def.anchor;
        l.x = def.x;
        l.y = def.y;
        changed = true;
    }
    ImGui::SameLine();
    if (ImGui::Button(ICON_EYE_OFF "  Hide")) {
        Visible(id) = false;
        g_selected = -1;
        changed = true;
    }
    if (changed) g_dirty = true;
    ImGui::End();
}

std::vector<std::string> ProfileNames() {
    std::vector<std::string> out(std::begin(kBuiltIns), std::end(kBuiltIns));
    for (const auto& p : Cfg().layoutProfiles)
        if (!IsBuiltInProfile(p.name)) out.push_back(p.name);
    return out;
}

bool IsBuiltInProfile(const std::string& name) {
    return std::any_of(std::begin(kBuiltIns), std::end(kBuiltIns), [&](const char* b) { return name == b; });
}

void ApplyProfile(const std::string& name) {
    Remember("Applied " + name);
    LayoutProfile p = BuiltIn(name);
    for (const auto& own : Cfg().layoutProfiles)
        if (own.name == name) p = own;
    for (int i = 0; i < Count; ++i) {
        const char* key = kSpecs[i].key;
        if (auto it = p.layouts.find(key); it != p.layouts.end()) Cfg().hudLayouts[key] = it->second;
        if (auto it = p.visible.find(key); it != p.visible.end()) Visible((Id)i) = it->second;
    }
    SaveConfig();
}

void SaveProfile(const std::string& name) {
    if (name.empty() || IsBuiltInProfile(name)) return;
    LayoutProfile p;
    p.name = name;
    for (int i = 0; i < Count; ++i) {
        p.layouts[kSpecs[i].key] = Layout((Id)i);
        p.visible[kSpecs[i].key] = Visible((Id)i);
    }
    auto& list = Cfg().layoutProfiles;
    if (std::any_of(list.begin(), list.end(), [&](const LayoutProfile& o) { return o.name == name; })) Remember("Replaced " + name);
    else if (g_before && g_before->what.rfind("Applied ", 0) != 0) g_before.reset();  // undoing that would take this one away
    std::erase_if(list, [&](const LayoutProfile& o) { return o.name == name; });
    list.push_back(std::move(p));
    SaveConfig();
}

void DeleteProfile(const std::string& name) {
    Remember("Deleted " + name);
    std::erase_if(Cfg().layoutProfiles, [&](const LayoutProfile& o) { return o.name == name; });
    SaveConfig();
}

std::string UndoText() { return g_before ? g_before->what : std::string(); }

void Undo() {
    if (!g_before) return;
    // A deleted or replaced profile comes back without moving anything; an applied one is taken off again.
    if (g_before->what.rfind("Applied ", 0) == 0) {
        for (int i = 0; i < Count; ++i) {
            Layout((Id)i) = g_before->layouts[kSpecs[i].key];
            Visible((Id)i) = g_before->visible[i];
        }
    } else {
        Cfg().layoutProfiles = g_before->profiles;
    }
    g_before.reset();
    SaveConfig();
}

float MaxScale() {
    float m = 1;
    for (const auto& [key, l] : Cfg().hudLayouts) m = (std::max)(m, l.scale);
    return m;
}

}  // namespace goose::ui::hud
