#pragma once
#include <string>
#include <vector>

#include "auto_inject.h"
#include "settings.h"

// The launcher's window, drawn with the menu's own controls. It only draws and says what was clicked, so
// tools/preview can draw it on any OS.
namespace launcher {

inline constexpr int kWidth = 600, kHeight = 700;  // at 100% scaling

struct View {
    std::vector<Game> games;
    Settings settings;
    bool startWithWindows = false;
    bool dllMissing = false;
    std::string update;                 // the newer release's tag, or ""
    std::vector<std::string> activity;  // newest first
    bool reportCopied = false;
};

struct Clicked {
    unsigned long inject = 0, unload = 0;  // the game's pid
    bool settings = false;                 // view.settings changed
    bool startWithWindows = false;         // so did that
    bool restartAsAdmin = false, copyReport = false, openLogs = false, openReleases = false;
};

void InitFonts(float scale);  // 1 at 100%, 1.5 at 150%
Clicked Draw(View& v);

}  // namespace launcher
