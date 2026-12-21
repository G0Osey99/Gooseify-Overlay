#pragma once
#include <string>
#include <utility>
#include <vector>

namespace goose {

struct Config {
    std::string hypixelApiKey;  // stored in plain text, same as Zeachify's key file
    int menuKey = 0xA1;         // VK_RSHIFT
    bool overlayVisible = true;
    int tabMode = 2;         // 0: the game's own tab list, 1: the game's with stars and FKDR, 2: Gooseify's
    float tabScale = 1.0f;   // size of Gooseify's tab list
    bool sessionHud = true;  // Session Stats window
    bool chatTags = true;    // [FKDR] in front of player chat lines
    float hudScale = 0.85f;  // size of the overlay, Session Stats, Game HUD and notifications
    bool gameHud = true;     // generator timers and your potion effects, in games
    bool questsHud = true;   // your Bed Wars quests, in lobbies (not in games)

    // Automation. All off until you turn them on.
    bool autoGG = false;             // say ggText at the end of each game
    std::string ggText = "gg";       // sent to all chat; starts with '/' to send a command instead
    bool autoGL = false;             // say glText when a game starts
    std::string glText = "glhf";
    bool autoRequeue = false;        // /play the same mode again
    bool requeueOnElimination = true;  // as soon as you're eliminated, not only when the game ends
    float requeueDelay = 3.0f;       // seconds, so you can cancel (opening the menu cancels)

    // Corner notifications. Kinds: see notify::Kind.
    bool notifications = true;
    int notifyCorner = 1;          // where they start before you move them: 0 top left, 1 top right, 2/3 bottom
    float notifyX = -1, notifyY = -1;  // where you dragged them: top-left as a fraction of the screen; -1 unset
    float notifySeconds = 5.0f;
    bool notifyKinds[5] = {true, true, true, true, true};
    // The player-list key's real code while Gooseify has it unbound; 0 when it isn't. If the game
    // ever saved the unbound key, the next load puts this back.
    int tabKeyUnboundFrom = 0;
    std::string logPathOverride;  // empty = auto-detect latest.log

    // Appearance (core/ui/theme.cpp).
    std::string theme = "dark";  // preset: "dark", "midnight", "hypixel"
    unsigned accent = 0;         // 0xRRGGBB to replace the preset's accent; 0 keeps it
    bool colorblind = false;     // stats and status colours that don't rely on telling red from green
    // Colours from an imported theme, as (token, "#rrggbbaa"), applied over the preset.
    std::vector<std::pair<std::string, std::string>> themeColors;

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
