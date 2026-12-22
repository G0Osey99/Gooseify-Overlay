#include "ui/controls.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <utility>

#include "config.h"
#include "imgui_internal.h"
#include "ui/icons.h"
#include "ui/search.h"
#include "ui/theme.h"

namespace goose::ui::controls {

namespace {
bool g_touched = false;                    // see Touched()
std::string g_search;                      // empty: not searching
const char* g_pageIcon = nullptr;
const char* g_pageTitle = nullptr;
bool g_pagePending = false;                // while searching: the page label isn't drawn yet
const char* g_sectionTitle = nullptr;
bool g_sectionPending = false;
bool g_cardOpen = false;
int g_rowsInCard = 0;
int* g_capture = nullptr;                  // KeyBind waiting for a key
int g_captured = -1;
int g_captureFrame = 0;                    // when it was last on screen
int g_shown = 0;                           // rows shown since SetSearch
std::string g_bindError;                   // why the last key pressed for a KeyBind was refused
const int* g_bindErrorFor = nullptr;       // which KeyBind that was

// Keys Minecraft (and Bed Wars) needs: binding the menu to one would take it from the game.
bool IsGameKey(int vk) {
    if (vk >= '1' && vk <= '9') return true;
    switch (vk) {
        case 'W': case 'A': case 'S': case 'D': case 'E': case 'Q': case 'T': case 'F':
        case 0x20:  // Space: jump
        case 0xA0:  // Left Shift: sneak
        case 0xA2:  // Left Ctrl: sprint
        case 0x09:  // Tab: player list
        case 0x0D:  // Enter: send chat
        case 0xBF:  // /: commands
        case 0x70: case 0x71: case 0x72: case 0x74: case 0x7A:  // F1, F2, F3, F5, F11
            return true;
        default: return false;
    }
}

struct Row {
    ImVec2 start;
    float bottom = 0;  // of the text or the control, whichever is taller
    float width = 0;   // of the card's content
} g_row;

ImVec4 Mix(const ImVec4& a, const ImVec4& b, float t) {
    return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t};
}

void CloseCard() {
    if (!g_cardOpen) return;
    ImGui::EndChild();
    g_cardOpen = false;
    ImGui::Dummy({0, Px(12)});
}

// Draws the page label and section title that are waiting for their first visible row.
void Flush() {
    if (g_pagePending) {
        g_pagePending = false;
        ImGui::PushFont(Font().menuSmall);
        ImGui::TextColored(T().textDim, "%s  %s", g_pageIcon ? g_pageIcon : "", g_pageTitle);
        ImGui::PopFont();
    }
    if (g_sectionPending) {
        g_sectionPending = false;
        if (g_sectionTitle) {
            ImGui::PushFont(Font().menuStrong);
            ImGui::TextColored(T().textSoft, "%s", g_sectionTitle);
            ImGui::PopFont();
        }
        ImGui::PushStyleColor(ImGuiCol_ChildBg, T().card);
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, T().rounding * Font().uiScale);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {Px(16), Px(12)});
        ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 1);
        ImGui::PushStyleColor(ImGuiCol_Border, T().hairline);
        // By page too: a search shows every page's cards at once, and several have the same title or none.
        ImGui::BeginChild(ImHashStr(g_sectionTitle ? g_sectionTitle : "card", 0, ImGui::GetID(g_pageTitle)), {0, 0},
                          ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_Borders |
                              ImGuiChildFlags_NavFlattened);
        ImGui::PopStyleVar(3);
        ImGui::PopStyleColor(2);
        g_cardOpen = true;
        g_rowsInCard = 0;
    }
}

// Space and a hairline between rows in a card.
void Separate() {
    if (g_rowsInCard++ == 0) return;
    const float gap = Px(10);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::Dummy({0, gap - ImGui::GetStyle().ItemSpacing.y});
    const float y = p.y + gap * 0.5f - ImGui::GetStyle().ItemSpacing.y * 0.5f;
    ImGui::GetWindowDrawList()->AddLine({p.x, y}, {p.x + ImGui::GetContentRegionAvail().x, y},
                                        ImGui::GetColorU32(T().hairline));
}

void Description(const char* desc) {
    if (!desc || !*desc) return;
    ImGui::PushFont(Font().menuSmall);
    ImGui::PushStyleColor(ImGuiCol_Text, T().textDim);
    ImGui::TextWrapped("%s", desc);
    ImGui::PopStyleColor();
    ImGui::PopFont();
}
}  // namespace

float Px(float px) { return std::round(px * Font().uiScale); }

void SetSearch(const std::string& query) {
    g_shown = 0;
    g_search = query.find_first_not_of(" \t") == std::string::npos ? std::string() : query;
}
bool Searching() { return !g_search.empty(); }

void BeginPage(const char* icon, const char* title, const char* about) {
    g_pageIcon = icon;
    g_pageTitle = title;
    g_sectionTitle = nullptr;
    g_sectionPending = false;
    if (Searching()) {
        g_pagePending = true;
        return;
    }
    g_pagePending = false;
    ImGui::PushFont(Font().menuTitle);
    ImGui::TextColored(T().text, "%s", title);
    ImGui::PopFont();
    if (about) {
        ImGui::PushStyleColor(ImGuiCol_Text, T().textSoft);
        ImGui::TextWrapped("%s", about);
        ImGui::PopStyleColor();
    }
    ImGui::Dummy({0, Px(8)});
}

void EndPage() {
    CloseCard();
    if (Searching() && !g_pagePending) ImGui::Dummy({0, Px(4)});
    g_pagePending = false;
}

void Section(const char* title) {
    CloseCard();
    g_sectionTitle = title;
    g_sectionPending = true;
}

int Shown() { return g_shown; }

bool Visible(const char* label, const char* desc, const char* words) {
    if (Searching()) {
        std::string text;
        for (const char* s : {g_pageTitle, g_sectionTitle, label, desc, words})
            if (s) text += std::string(s) + "\n";
        if (!search::Matches(g_search, text)) return false;
    }
    ++g_shown;
    Flush();
    return true;
}

void RowStart(const char* label, const char* desc, float controlWidth) {
    Separate();
    g_row.start = ImGui::GetCursorScreenPos();
    g_row.width = ImGui::GetContentRegionAvail().x;
    const float textWidth = (std::max)(Px(120), g_row.width - controlWidth - Px(24));
    const char* labelEnd = ImGui::FindRenderedTextEnd(label);  // "Label##id" shows "Label"
    float textH = ImGui::CalcTextSize(label, labelEnd, false, textWidth).y;
    if (desc && *desc) {
        ImGui::PushFont(Font().menuSmall);
        textH += ImGui::GetStyle().ItemSpacing.y + ImGui::CalcTextSize(desc, nullptr, false, textWidth).y;
        ImGui::PopFont();
    }
    // The text and the control are both centred in the row, whichever is taller.
    const float frameH = ImGui::GetFrameHeight(), rowH = (std::max)(textH, frameH);
    ImGui::SetCursorScreenPos({g_row.start.x, g_row.start.y + std::floor((rowH - textH) * 0.5f)});
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + textWidth);
    ImGui::TextUnformatted(label, labelEnd);
    Description(desc);
    ImGui::PopTextWrapPos();
    g_row.bottom = g_row.start.y + rowH;
    ImGui::SetCursorScreenPos({g_row.start.x + g_row.width - controlWidth, g_row.start.y + std::floor((rowH - frameH) * 0.5f)});
}

void RowEnd() {
    const float bottom = (std::max)(g_row.bottom, ImGui::GetItemRectMax().y);
    ImGui::SetCursorScreenPos({g_row.start.x, bottom});
    ImGui::Dummy({0, 0});
}

bool Block(const char* label, const char* desc, const char* words) {
    if (!Visible(label, desc, words)) return false;
    Separate();
    ImGui::TextUnformatted(label, ImGui::FindRenderedTextEnd(label));
    Description(desc);
    ImGui::Dummy({0, Px(2)});
    return true;
}
void BlockEnd() {}

void Note(const char* text) {
    if (!g_cardOpen) return;
    // Muted unless the caller pushed a colour (a status): then that colour.
    const ImVec4 pushed = ImGui::GetStyleColorVec4(ImGuiCol_Text);
    const bool coloured = pushed.x != T().text.x || pushed.y != T().text.y || pushed.z != T().text.z;
    ImGui::PushFont(Font().menuSmall);
    ImGui::PushStyleColor(ImGuiCol_Text, coloured ? pushed : T().textDim);
    ImGui::TextWrapped("%s", text);
    ImGui::PopStyleColor();
    ImGui::PopFont();
}

float EaseOut(float t) { return 1 - (1 - t) * (1 - t) * (1 - t); }

float Approach(ImGuiID id, float target, float seconds) {
    ImGuiStorage* st = ImGui::GetStateStorage();
    float* v = st->GetFloatRef(id, target);
    if (Cfg().reduceMotion || seconds <= 0) {
        *v = target;
    } else {
        const float step = ImGui::GetIO().DeltaTime / seconds;
        *v = *v < target ? (std::min)(target, *v + step) : (std::max)(target, *v - step);
    }
    return *v;
}

bool Switch(const char* label, const char* desc, bool* v) {
    if (!Visible(label, desc)) return false;
    const float h = Px(20), w = Px(36);
    RowStart(label, desc, w);
    ImGui::PushID(label);
    // Centre the switch on the frame line RowStart aimed for.
    ImGui::SetCursorScreenPos({ImGui::GetCursorScreenPos().x, ImGui::GetCursorScreenPos().y + (ImGui::GetFrameHeight() - h) * 0.5f});
    const bool clicked = ImGui::InvisibleButton("##switch", {w, h}, ImGuiButtonFlags_EnableNav);
    if (clicked) *v = !*v;
    ImGui::RenderNavCursor({ImGui::GetItemRectMin(), ImGui::GetItemRectMax()}, ImGui::GetItemID());
    const bool hovered = ImGui::IsItemHovered();
    const float t = EaseOut(Approach(ImGui::GetID("##anim"), *v ? 1.f : 0.f, 0.14f));
    const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec4 track = Mix(T().raised, T().accent, t);
    if (hovered && !*v) track = Mix(track, T().text, 0.06f);
    dl->AddRectFilled(a, b, ImGui::GetColorU32(track), h * 0.5f);
    if (t < 1) dl->AddRect(a, b, ImGui::GetColorU32(ImVec4{T().textDim.x, T().textDim.y, T().textDim.z, 1 - t}), h * 0.5f);  // an off switch has to show too
    const float r = h * 0.5f - Px(3);
    const float x = a.x + h * 0.5f + (w - h) * t;
    dl->AddCircleFilled({x, a.y + h * 0.5f}, r, ImGui::GetColorU32(Mix(T().textSoft, T().onAccent, t)));
    ImGui::PopID();
    RowEnd();
    return clicked;
}

bool Segmented(const char* label, const char* desc, int* v, std::initializer_list<const char*> options) {
    std::string words;
    for (const char* o : options) words += std::string(o) + "\n";
    if (!Visible(label, desc, words.c_str())) return false;
    const float pad = Px(12), inset = Px(2);
    float w = 0;
    for (const char* o : options) w = (std::max)(w, ImGui::CalcTextSize(o).x + pad * 2);
    const float total = w * options.size() + inset * 2;
    RowStart(label, desc, total);
    ImGui::PushID(label);
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float h = ImGui::GetFrameHeight();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(origin, {origin.x + total, origin.y + h}, ImGui::GetColorU32(T().sidebar), T().rounding * Font().uiScale);
    dl->AddRect(origin, {origin.x + total, origin.y + h}, ImGui::GetColorU32(T().hairline), T().rounding * Font().uiScale);
    // The selection slides to the chosen option.
    if (*v >= 0) {  // -1: nothing selected
        const float at = Approach(ImGui::GetID("##sel"), (float)*v, 0.16f);
        const float from = std::floor(at), frac = at - from;
        const float pos = from + EaseOut(frac);
        const ImVec2 sa{origin.x + inset + w * pos, origin.y + inset};
        dl->AddRectFilled(sa, {sa.x + w, origin.y + h - inset}, ImGui::GetColorU32(T().raised), (T().rounding - 2) * Font().uiScale);
    }
    bool changed = false;
    int i = 0;
    for (const char* o : options) {
        ImGui::SetCursorScreenPos({origin.x + inset + w * i, origin.y});
        ImGui::PushID(i);
        if (ImGui::InvisibleButton("##opt", {w, h}, ImGuiButtonFlags_EnableNav) && *v != i) {
            *v = i;
            changed = true;
        }
        ImGui::RenderNavCursor({ImGui::GetItemRectMin(), ImGui::GetItemRectMax()}, ImGui::GetItemID());
        const bool hovered = ImGui::IsItemHovered();
        ImGui::PopID();
        const ImVec2 ts = ImGui::CalcTextSize(o);
        const ImVec4 col = *v == i ? T().text : hovered ? T().textSoft : T().textDim;
        dl->AddText({origin.x + inset + w * i + (w - ts.x) * 0.5f, origin.y + (h - ts.y) * 0.5f}, ImGui::GetColorU32(col), o);
        ++i;
    }
    ImGui::SetCursorScreenPos(origin);
    ImGui::Dummy({total, h});
    ImGui::PopID();
    RowEnd();
    return changed;
}

namespace {
float ValueWidth() { return Px(52); }  // fits "1.00x", "120 s" and the gap to the slider
}

bool ValueSlider(const char* id, float* v, float min, float max, const char* format, float sliderWidth) {
    ImGui::PushID(id);
    char text[32];
    std::snprintf(text, sizeof text, format, *v);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const ImVec2 ts = ImGui::CalcTextSize(text);
    const float w = ValueWidth(), h = ImGui::GetFrameHeight();
    ImGui::GetWindowDrawList()->AddText({std::floor(p.x + w - Px(10) - ts.x), std::floor(p.y + (h - ts.y) * 0.5f)},
                                        ImGui::GetColorU32(T().textSoft), text);
    ImGui::Dummy({w, h});
    ImGui::SameLine(0, 0);
    ImGui::SetNextItemWidth(sliderWidth);
    // ImGui would draw the value again under the handle: only let it while a number is typed in (Ctrl+click).
    const bool typing = ImGui::TempInputIsActive(ImGui::GetID("##v"));
    if (!typing) ImGui::PushStyleColor(ImGuiCol_Text, T().none);
    const bool moved = ImGui::SliderFloat("##v", v, min, max, format, ImGuiSliderFlags_AlwaysClamp);
    if (!typing) ImGui::PopStyleColor();
    ImGui::PopID();
    if (moved) Touched();
    return moved;
}

void Touched() { g_touched = true; }
bool TakeTouched() { return std::exchange(g_touched, false); }

bool Slider(const char* label, const char* desc, float* v, float min, float max, const char* format) {
    if (!Visible(label, desc)) return false;
    const float w = Px(200);
    RowStart(label, desc, w + ValueWidth());
    ImGui::PushID(label);
    ValueSlider("##slider", v, min, max, format, w);
    const bool changed = ImGui::IsItemDeactivatedAfterEdit();
    if (changed) g_touched = false;  // the caller saves it
    ImGui::PopID();
    RowEnd();
    return changed;
}

bool Input(const char* label, const char* desc, char* buf, size_t size, const char* hint, bool secret, const char* button) {
    if (!Visible(label, desc)) return false;
    const float field = Px(button ? 220 : 240);
    const float bw = button ? ImGui::CalcTextSize(button).x + ImGui::GetStyle().FramePadding.x * 2 + Px(8) : 0;
    RowStart(label, desc, field + bw);
    ImGui::PushID(label);
    ImGui::SetNextItemWidth(field);
    bool changed = ImGui::InputTextWithHint("##v", hint ? hint : "", buf, size,
                                            (secret ? ImGuiInputTextFlags_Password : 0) | (button ? ImGuiInputTextFlags_EnterReturnsTrue : 0));
    if (button) {
        ImGui::SameLine(0, Px(8));
        changed |= ImGui::Button(button);
    }
    ImGui::PopID();
    RowEnd();
    return changed;
}

bool Button(const char* label, const char* desc, const char* button, bool danger) {
    if (!Visible(label, desc)) return false;
    const float bw = ImGui::CalcTextSize(button).x + ImGui::GetStyle().FramePadding.x * 2;
    RowStart(label, desc, bw);
    ImGui::PushID(label);
    if (danger) ImGui::PushStyleColor(ImGuiCol_Text, T().worse);
    const bool pressed = ImGui::Button(button);
    if (danger) ImGui::PopStyleColor();
    ImGui::PopID();
    RowEnd();
    return pressed;
}

std::string KeyName(int vk) {
    if ((vk >= '0' && vk <= '9') || (vk >= 'A' && vk <= 'Z')) return std::string(1, (char)vk);
    if (vk >= 0x70 && vk <= 0x87) return "F" + std::to_string(vk - 0x6F);
    if (vk >= 0x60 && vk <= 0x69) return "Numpad " + std::to_string(vk - 0x60);
    switch (vk) {
        case 0: return "None";
        case 0xA0: return "Left Shift";
        case 0xA1: return "Right Shift";
        case 0xA2: return "Left Ctrl";
        case 0xA3: return "Right Ctrl";
        case 0xA4: return "Left Alt";
        case 0xA5: return "Right Alt";
        case 0x09: return "Tab";
        case 0x0D: return "Enter";
        case 0x14: return "Caps Lock";
        case 0x20: return "Space";
        case 0x2D: return "Insert";
        case 0x2E: return "Delete";
        case 0x24: return "Home";
        case 0x23: return "End";
        case 0x21: return "Page Up";
        case 0x22: return "Page Down";
        case 0x13: return "Pause";
        case 0x91: return "Scroll Lock";
        case 0xC0: return "`";
        case 0xDB: return "[";
        case 0xDD: return "]";
        case 0xDC: return "\\";
        case 0xBA: return ";";
        case 0xDE: return "'";
        case 0xBC: return ",";
        case 0xBE: return ".";
        case 0xBF: return "/";
        case 0xBD: return "-";
        case 0xBB: return "=";
        case 0x05: return "Mouse 4";
        case 0x06: return "Mouse 5";
        default: {
            char buf[16];
            std::snprintf(buf, sizeof buf, "Key %d", vk);
            return buf;
        }
    }
}

void Keycap(const char* text) {
    ImGui::PushFont(Font().menuSmall);
    const ImVec2 ts = ImGui::CalcTextSize(text);
    const float padX = Px(6), padY = Px(2);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const ImVec2 b{p.x + ts.x + padX * 2, p.y + ts.y + padY * 2};
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p, b, ImGui::GetColorU32(T().raised), T().smallRounding * Font().uiScale);
    dl->AddLine({p.x + 2, b.y}, {b.x - 2, b.y}, ImGui::GetColorU32(T().hairline), 1);  // the key's lower edge
    dl->AddText({p.x + padX, p.y + padY}, ImGui::GetColorU32(T().textSoft), text);
    ImGui::Dummy({b.x - p.x, b.y - p.y});
    ImGui::PopFont();
}

// Only while its row is being drawn: leaving the page or closing the menu gives the keyboard back.
bool CapturingKey() { return g_capture && ImGui::GetFrameCount() - g_captureFrame <= 1; }
void KeyCaptured(int vk) {
    g_captured = vk == 0x1B ? 0 : vk;  // Esc cancels
}

bool KeyBind(const char* label, const char* desc, int* vk, bool optional) {
    if (!Visible(label, desc)) return false;
    if (g_capture && !CapturingKey()) g_capture = nullptr;
    if (g_capture == vk) g_captureFrame = ImGui::GetFrameCount();
    const float w = Px(160);
    const bool refused = !g_bindError.empty() && g_bindErrorFor == vk && g_capture == nullptr;
    RowStart(label, refused ? nullptr : desc, w);  // the reason replaces the description, below
    ImGui::PushID(label);
    bool changed = false;
    const bool waiting = g_capture == vk;
    if (waiting && g_captured >= 0) {
        g_bindError.clear();
        g_bindErrorFor = vk;
        const bool taken = g_captured > 0 && ((vk != &Cfg().menuKey && g_captured == Cfg().menuKey) ||
                                              (vk != &Cfg().overlayKey && g_captured == Cfg().overlayKey));
        if (optional && g_captured == 0x08) {  // Backspace
            changed = *vk != 0;
            *vk = 0;
        } else if (taken) {
            g_bindError = KeyName(g_captured) + " is already one of Gooseify's keys. Pick another";
        } else if (g_captured > 0 && IsGameKey(g_captured)) {
            g_bindError = KeyName(g_captured) + " is one of the game's keys. Pick another";
        } else if (g_captured > 0 && g_captured != *vk) {
            *vk = g_captured;
            changed = true;
        }
        g_capture = nullptr;
        g_captured = -1;
    }
    const std::string text = g_capture == vk ? std::string("Press a key") : KeyName(*vk);
    ImGui::PushStyleColor(ImGuiCol_Text, g_capture == vk ? T().accent : T().text);
    if (ImGui::Button((std::string(ICON_KEYBOARD "  ") + text + "##bind").c_str(), {w, 0})) {
        g_capture = g_capture == vk ? nullptr : vk;
        g_captureFrame = ImGui::GetFrameCount();
        g_captured = -1;
        g_bindError.clear();
    }
    ImGui::PopStyleColor();
    ImGui::PopID();
    RowEnd();
    if (!g_bindError.empty() && g_bindErrorFor == vk) {
        ImGui::PushFont(Font().menuSmall);
        ImGui::TextColored(T().bad, "%s", g_bindError.c_str());
        ImGui::PopFont();
    }
    return changed;
}

bool Swatches(const char* label, const char* desc, unsigned* rgb, std::initializer_list<unsigned> colors, unsigned themeDefault) {
    if (!Visible(label, desc)) return false;
    const float d = Px(22), gap = Px(8);
    const float w = (d + gap) * 7 + d;  // at most seven swatches and the picker
    RowStart(label, desc, w);
    ImGui::PushID(label);
    bool changed = false;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 origin{ImGui::GetCursorScreenPos().x, ImGui::GetCursorScreenPos().y + std::floor((ImGui::GetFrameHeight() - d) * 0.5f)};
    const unsigned current = *rgb ? *rgb : themeDefault;
    auto swatch = [&](unsigned c, int id) {
        ImGui::PushID(id);
        const ImVec2 at{origin.x + (d + gap) * id, origin.y};
        ImGui::SetCursorScreenPos(at);
        if (ImGui::InvisibleButton("##sw", {d, d}, ImGuiButtonFlags_EnableNav)) {
            *rgb = c == themeDefault ? 0 : c;
            changed = true;
        }
        ImGui::RenderNavCursor({ImGui::GetItemRectMin(), ImGui::GetItemRectMax()}, ImGui::GetItemID());
        const ImVec2 mid{at.x + d * 0.5f, at.y + d * 0.5f};
        const ImVec4 col{((c >> 16) & 0xFF) / 255.f, ((c >> 8) & 0xFF) / 255.f, (c & 0xFF) / 255.f, 1};
        if (c == current) dl->AddCircle(mid, d * 0.5f, ImGui::GetColorU32(T().text), 0, 1.5f);
        dl->AddCircleFilled(mid, d * 0.5f - (c == current ? Px(3) : 0), ImGui::GetColorU32(col));
        if (ImGui::IsItemHovered()) ImGui::SetTooltip(c == themeDefault ? "The theme's own" : "#%06X", c);
        ImGui::PopID();
    };
    // The theme's own first, then the others, minus any that look the same as it.
    auto near = [](unsigned a, unsigned b) {
        for (int s = 0; s < 24; s += 8)
            if (std::abs((int)((a >> s) & 0xFF) - (int)((b >> s) & 0xFF)) > 6) return false;
        return true;
    };
    int i = 0;
    swatch(themeDefault, i++);
    for (unsigned c : colors)
        if (!near(c, themeDefault) && i < 7) swatch(c, i++);
    // Any other colour: a picker.
    static bool picking = false;  // changed, not saved yet
    ImVec4 col{((current >> 16) & 0xFF) / 255.f, ((current >> 8) & 0xFF) / 255.f, (current & 0xFF) / 255.f, 1};
    ImGui::SetCursorScreenPos({origin.x + (d + gap) * 7, origin.y});
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {ImGui::GetStyle().FramePadding.x, (d - ImGui::GetFontSize()) * 0.5f});  // as tall as a swatch
    const bool edited = ImGui::ColorEdit3("##custom", &col.x, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel | ImGuiColorEditFlags_NoTooltip);
    ImGui::PopStyleVar();
    if (edited) {
        *rgb = (unsigned)std::lround(col.x * 255) << 16 | (unsigned)std::lround(col.y * 255) << 8 | (unsigned)std::lround(col.z * 255);
        ReloadTheme();  // shows at once; saved when the picker is let go
        picking = true;
        Touched();
    }
    if (picking && !ImGui::IsMouseDown(ImGuiMouseButton_Left) && !ImGui::IsAnyItemActive()) {
        picking = false;
        changed = true;
        g_touched = false;
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Any colour");
    ImGui::PopID();
    RowEnd();
    return changed;
}

}  // namespace goose::ui::controls
