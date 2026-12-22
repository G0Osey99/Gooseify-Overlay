// Your notes on players: the small editor a right-click on an overlay row opens, and the menu's page.
#include "stats/notes.h"

#include <windows.h>

#include <algorithm>
#include <cmath>

#include "imgui.h"
#include "imgui_internal.h"
#include "ui/controls.h"
#include "ui/icons.h"
#include "ui/screens.h"
#include "ui/theme.h"
#include "ui/widgets.h"

namespace goose::ui {

namespace c = controls;

namespace {
bool g_open = false;
int g_openedAt = 0;    // frame
ImVec2 g_at;           // where it was asked for
notes::Note g_note;    // being edited
bool g_exists = false;  // there's a saved note to delete
char g_text[161] = "";

ImVec4 MarkColor(notes::Mark m) { return Rgb(notes::AsTag({"", "", m}).color); }

// One of the three kinds: outlined in its colour when chosen.
bool MarkButton(const char* label, notes::Mark m) {
    const bool on = g_note.mark == m;
    ImGui::PushStyleColor(ImGuiCol_Button, on ? T().raised : T().none);
    ImGui::PushStyleColor(ImGuiCol_Text, on ? MarkColor(m) : T().textSoft);
    ImGui::PushStyleColor(ImGuiCol_Border, on ? MarkColor(m) : T().hairline);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1);
    const bool pressed = ImGui::Button(label);
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(3);
    if (pressed) g_note.mark = m;
    return pressed;
}
}  // namespace

void OpenNoteEditor(const std::string& name, const std::string& uuid, bool nick) {
    const auto existing = notes::Find(name, uuid, nick);
    g_exists = existing.has_value();
    g_note = existing.value_or(notes::Note{name, uuid, notes::Mark::Avoid, "", 0, nick});
    strncpy_s(g_text, g_note.text.c_str(), _TRUNCATE);
    g_at = ImGui::GetIO().MousePos;
    g_openedAt = ImGui::GetFrameCount();
    g_open = true;
}

bool NoteEditorOpen() { return g_open; }
void CloseNoteEditor() { g_open = false; }

void DrawNoteEditor() {
    if (!g_open) return;
    const ImGuiIO& io = ImGui::GetIO();
    ImGui::PushFont(Font().menu);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {c::Px(16), c::Px(14)});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1);
    ImGui::PushStyleColor(ImGuiCol_Border, T().hairline);
    const bool fresh = ImGui::GetFrameCount() <= g_openedAt + 1;
    if (fresh) ImGui::SetNextWindowFocus();
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                   ImGuiWindowFlags_AlwaysAutoResize;
    if (ImGui::Begin("##gooseify_note", nullptr, flags)) {
        // Where it was asked for, kept wholly on screen.
        const ImVec2 size = ImGui::GetWindowSize();
        ImGui::SetWindowPos({std::floor(std::clamp(g_at.x, 0.f, (std::max)(0.f, io.DisplaySize.x - size.x))),
                             std::floor(std::clamp(g_at.y, 0.f, (std::max)(0.f, io.DisplaySize.y - size.y)))});
        ImGui::PushFont(Font().menuStrong);
        ImGui::TextColored(T().text, "%s", g_note.name.c_str());
        ImGui::PopFont();
        MarkButton("Avoid", notes::Mark::Avoid);
        ImGui::SameLine(0, c::Px(6));
        MarkButton("Good teammate", notes::Mark::Good);
        ImGui::SameLine(0, c::Px(6));
        MarkButton("Just a note", notes::Mark::None);
        ImGui::SetNextItemWidth(c::Px(300));
        if (fresh) ImGui::SetKeyboardFocusHere();
        // A field of its own each time: one still being typed in would write its text into the next player's.
        ImGui::PushID(g_openedAt);
        const bool enter = ImGui::InputTextWithHint("##text", "Why? (optional)", g_text, sizeof g_text, ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::PopID();
        const bool empty = g_note.mark == notes::Mark::None && !g_text[0];
        ImGui::BeginDisabled(empty);
        const bool save = ImGui::Button("Save");
        ImGui::EndDisabled();
        if ((save || enter) && !empty) {
            g_note.text = g_text;
            notes::Set(g_note);
            g_open = false;
        }
        if (g_exists) {
            ImGui::SameLine(0, c::Px(8));
            ImGui::PushStyleColor(ImGuiCol_Text, T().worse);
            if (ImGui::Button(ICON_TRASH_2 "  Delete")) {
                notes::Remove(g_note);
                g_open = false;
            }
            ImGui::PopStyleColor();
        }
        // A click anywhere else puts it away.
        if (!fresh && (ImGui::IsMouseClicked(0) || ImGui::IsMouseClicked(1)) && !ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem))
            g_open = false;
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
    ImGui::PopFont();
}

void DrawNotesPage() {
    c::BeginPage(ICON_USER, "Notes", "Your own tags on players, shown in the overlay, the tab list and chat. Kept on this computer only");
    c::Section(nullptr);
    static char name[17] = "";
    if (c::Input("Add a note", "Or right-click someone in the overlay while this menu is open", name, sizeof name, "Player's name", false, "Add")) {
        std::string clean;
        for (const char* p = name; *p; ++p)
            if (*p != ' ') clean += *p;
        if (!clean.empty()) OpenNoteEditor(clean, "");
        name[0] = 0;
    }
    if (c::Block("Your notes", nullptr)) {
        static char filter[32] = "";
        const auto list = notes::All(filter);
        if (notes::Count()) {
            ImGui::SetNextItemWidth(c::Px(220));
            ImGui::InputTextWithHint("##filter", ICON_SEARCH "  Find a name or note", filter, sizeof filter);
            ImGui::SameLine();
            ImGui::TextColored(T().textDim, "%zu %s", notes::Count(), notes::Count() == 1 ? "player" : "players");
        }
        if (list.empty()) ImGui::TextColored(T().textDim, "%s", filter[0] ? "No notes match" : "None yet");
        if (!list.empty() && ImGui::BeginTable("notes", 4,
                                               ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingStretchProp,
                                               {0, c::Px(280)})) {
            ImGui::TableSetupScrollFreeze(0, 1);
            for (const char* h : {"Player", "Tag", "Note"}) ImGui::TableSetupColumn(h);
            ImGui::TableSetupColumn("Changed", ImGuiTableColumnFlags_WidthFixed);
            HeadersRow();
            for (size_t i = 0; i < list.size(); ++i) {
                const auto& n = list[i];
                ImGui::PushID((int)i);
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                // The whole row opens the editor.
                if (ImGui::Selectable(n.name.c_str(), false, ImGuiSelectableFlags_SpanAllColumns)) OpenNoteEditor(n.name, n.uuid, n.nick);
                if (n.nick) {
                    ImGui::SameLine(0, c::Px(6));
                    ImGui::TextColored(T().textDim, "nick");
                }
                ImGui::TableNextColumn();
                ImGui::TextColored(MarkColor(n.mark), "%s", notes::AsTag(n).shortText.c_str());
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(n.text.c_str());
                ImGui::TableNextColumn();
                ImGui::TextColored(T().textDim, "%s", Ago(n.at).c_str());
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
    }
    c::EndPage();
}

}  // namespace goose::ui
