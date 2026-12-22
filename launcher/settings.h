#pragma once

namespace launcher {

// Kept in %LOCALAPPDATA%\Gooseify\launcher.json. "Start with Windows" isn't here: Windows' own list is.
struct Settings {
    bool autoInject = false;
    float autoDelay = 3;       // seconds a game's window has to be open first
    bool keepRunning = false;  // closing the window leaves the launcher by the clock
    bool updateCheck = true;
};
Settings LoadSettings();
bool SaveSettings(const Settings& s);

}  // namespace launcher
