#pragma once
#include <initializer_list>
#include <string>

#include "imgui.h"

// The menu's building blocks: pages, sections (a title over a card), and setting rows (a label with
// a description under it and the control on the right). Every row is checked against the settings
// search; a section or page only draws its heading once one of its rows is shown, so searching
// across every page leaves no empty headings behind.
namespace goose::ui::controls {

float Px(float px);  // a size at 1080p, scaled for the window

void SetSearch(const std::string& query);  // empty: no search, pages draw normally
bool Searching();
int Shown();  // rows shown since SetSearch (for "nothing matches")

// A page: its title and a line about it (while searching, a small label above its first match).
void BeginPage(const char* icon, const char* title, const char* about);
void EndPage();
// A titled card of rows. Ends the previous section. Title may be null.
void Section(const char* title);

// A setting is being changed and isn't saved yet: a slider that's held, a text being typed. It's saved once
// nothing is held any more, or when the menu closes (ui.cpp).
void Touched();
bool TakeTouched();

// Whether a row with this label and description matches the search. Draws any pending headings
// when it does; use it before drawing a row by hand (with RowStart/RowEnd). words: more to search for
// that isn't shown in the row.
bool Visible(const char* label, const char* desc = nullptr, const char* words = nullptr);
void RowStart(const char* label, const char* desc, float controlWidth);  // label left, control right
void RowEnd();
// A row whose control goes below the label (lists, tables, column chips). Returns Visible().
bool Block(const char* label, const char* desc = nullptr, const char* words = nullptr);
void BlockEnd();

bool Switch(const char* label, const char* desc, bool* v);
bool Segmented(const char* label, const char* desc, int* v, std::initializer_list<const char*> options);
// The value, then a slider beside it (not under its handle), on the current line. The slider is the last
// item. True on every frame it moves.
bool ValueSlider(const char* id, float* v, float min, float max, const char* format, float sliderWidth);
// Moves *v as it's dragged; returns true once it's let go, which is when to save.
bool Slider(const char* label, const char* desc, float* v, float min, float max, const char* format);
// A text field. With a button label, edits only count when it or Enter is pressed (for keys, paths).
bool Input(const char* label, const char* desc, char* buf, size_t size, const char* hint = nullptr,
           bool secret = false, const char* button = nullptr);
bool Button(const char* label, const char* desc, const char* button, bool danger = false);
// A key: click, then press the new key (Esc cancels). The window procedure feeds keys in. optional:
// Backspace leaves it with no key (0).
bool KeyBind(const char* label, const char* desc, int* vk, bool optional = false);
// Colour swatches plus a custom picker. rgb is 0xRRGGBB; 0 means the theme's own (the first swatch).
bool Swatches(const char* label, const char* desc, unsigned* rgb, std::initializer_list<unsigned> colors,
              unsigned themeDefault);
void Note(const char* text);  // muted text under the last row

// A key's name ("Right Shift", "F6") and a keycap for it.
std::string KeyName(int vk);
void Keycap(const char* text);

// Key capture for KeyBind: while it's waiting, the window procedure hands it the next key down.
bool CapturingKey();
void KeyCaptured(int vk);

// Motion: an eased approach for animated values, instant with Reduce motion on.
float Approach(ImGuiID id, float target, float seconds);
float EaseOut(float t);

}  // namespace goose::ui::controls
