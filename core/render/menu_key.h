#pragma once

namespace goose::render {

// Decides when the menu key opens or closes the menu. Its default, Right Shift, is also how capitals are
// typed, so what it does depends on where you are.
class MenuKey {
public:
    enum class Where {
        Playing,  // or in our menu, not in a text field: it acts the moment it's pressed
        Screen,   // another of the game's screens: only when pressed and let go by itself
        Typing,   // chat, or a text field of ours: the key belongs to the text
    };

    // A key went down (not a repeat). isMenuKey: it's the one. types: it puts a character in a text field.
    // True: toggle the menu.
    bool Down(bool isMenuKey, bool types, Where where, unsigned long long now) {
        armed_ = false;  // another key with it: it was Shift+something
        if (!isMenuKey || where == Where::Typing) return false;
        if (where == Where::Playing) return true;
        armed_ = !types;
        at_ = now;
        return false;
    }
    bool Up(bool isMenuKey, unsigned long long now) {
        if (!isMenuKey) return false;
        const bool tapped = armed_ && now - at_ < 500;
        armed_ = false;
        return tapped;
    }
    void Cancel() { armed_ = false; }  // a click: Shift+click

private:
    bool armed_ = false;
    unsigned long long at_ = 0;
};

}  // namespace goose::render
