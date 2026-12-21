#pragma once
#include <string>

namespace goose {

struct Config {
    std::string hypixelApiKey;  // stored in plain text, same as Zeachify's key file
    int menuKey = 0xA1;         // VK_RSHIFT
    bool overlayVisible = true;
    int tabMode = 2;         // 0: the game's own tab list, 1: the game's with stars and FKDR, 2: Gooseify's
    float tabScale = 1.0f;   // size of Gooseify's tab list
    bool sessionHud = true;  // Session Stats window
    bool chatTags = true;    // [FKDR] in front of player chat lines
    std::string logPathOverride;  // empty = auto-detect latest.log

    // Extra stats and blacklist services. Keys are personal: each comes from that service's Discord bot.
    std::string urchinKey;   // Urchin (Coral): tags and monthly stats
    std::string xadiaKey;    // Xadia: tags
    std::string watcherKey;  // Watcher: tags
    std::string bordicKey;   // Bordic (from Vega): its Cubelify tags. Ping and winstreak need no key.
    bool urchinMonthly = true;       // MFKDR from Urchin's monthly session
    bool xadiaVerifiedOnly = false;  // hide Xadia reports nobody has verified yet
    bool bordicWinstreak = true;     // Bordic: ping history, and its estimate when a player hides their winstreak (no key)
};

// Global config. Read and written on the render thread; workers copy what they need.
Config& Cfg();
void LoadConfig();
void SaveConfig();

}  // namespace goose
