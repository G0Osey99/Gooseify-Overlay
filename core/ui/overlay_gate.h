#pragma once

// Whether the overlay shows right now, from its key and the auto-hide setting. (The overlay's own
// switch and the menu are the caller's business.) No clock of its own, so the unit tests can run it.
namespace goose::ui {

struct OverlayRules {
    bool hasKey = false;
    bool hold = false;      // show only while the key is held, instead of toggling
    bool autoHide = false;  // hide hideAfterMs into a game
    unsigned long long hideAfterMs = 0;
};

class OverlayGate {
public:
    bool Update(const OverlayRules& rules, bool keyDown, bool inGame, unsigned long long now) {
        if (inGame && !wasInGame_) {
            gameSince_ = now;
            if (choice_ == Choice::Shown) choice_ = Choice::None;  // a new game shows it, then hides it again
        }
        wasInGame_ = inGame;
        const bool pressed = keyDown && !wasDown_;
        wasDown_ = keyDown;

        const bool early = inGame && rules.autoHide && now - gameSince_ < rules.hideAfterMs;
        if (rules.hasKey && rules.hold) {
            choice_ = Choice::None;
            return keyDown || early;
        }
        if (!rules.hasKey) choice_ = Choice::None;
        const bool byItself = !inGame || !rules.autoHide || early;
        const bool shown = choice_ == Choice::None ? byItself : choice_ == Choice::Shown;
        if (!pressed || !rules.hasKey) return shown;
        choice_ = shown ? Choice::Hidden : Choice::Shown;
        return !shown;
    }

private:
    enum class Choice { None, Shown, Hidden };  // what the key last asked for
    Choice choice_ = Choice::None;
    bool wasDown_ = false, wasInGame_ = false;
    unsigned long long gameSince_ = 0;
};

}  // namespace goose::ui
