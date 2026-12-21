#pragma once
#include <string>

namespace goose {

struct Config {
    std::string hypixelApiKey;  // stored in plain text, same as Zeachify's key file
    int menuKey = 0xA1;         // VK_RSHIFT
    bool overlayVisible = true;
    bool tabStats = true;    // stars and FKDR next to names in the tab list
    bool sessionHud = true;  // Session Stats window
    bool chatTags = true;    // [FKDR] in front of player chat lines
    std::string logPathOverride;  // empty = auto-detect latest.log
};

// Global config. Read and written on the render thread; workers copy what they need.
Config& Cfg();
void LoadConfig();
void SaveConfig();

}  // namespace goose
