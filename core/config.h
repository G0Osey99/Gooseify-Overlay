#pragma once
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace goose {

constexpr float kMinHudOpacity = 0.7f;  // any lower and white text can't be read over snow

// Where a HUD sits: its distance from the screen corner it's anchored to, in pixels at 1080p (so it
// keeps its place when the window size changes), plus its own size and opacity.
struct HudLayout {
    int anchor = 0;         // 0 top left, 1 top right, 2 bottom left, 3 bottom right
    float x = 12, y = 12;   // from that corner to the HUD's nearest corner
    float scale = 1;        // times the global HUD size
    float opacity = 1;      // of its panel, kMinHudOpacity to 1
};

// A saved arrangement: every HUD's layout and which HUDs are shown.
struct LayoutProfile {
    std::string name;
    std::map<std::string, HudLayout> layouts;
    std::map<std::string, bool> visible;
};

struct Config {
    std::string hypixelApiKey;  // like every key here, encrypted in config.json (util/secret.h)
    int menuKey = 0xA1;         // VK_RSHIFT
    bool overlayVisible = true;
    int overlayKey = 0;             // shows and hides the overlay in game; 0: none
    bool overlayHold = false;       // the overlay shows only while that key is held, instead of toggling
    bool overlayAutoHide = false;   // hide it overlayHideAfter seconds into a game
    float overlayHideAfter = 20;
    int tabMode = 2;         // 0: the game's own tab list, 1: the game's with stars and FKDR, 2: Gooseify's
    float tabScale = 1.0f;   // size of Gooseify's tab list
    bool sessionHud = true;  // Session Stats window, and the requests behind it
    bool chatTags = true;    // [FKDR] in front of player chat lines
    bool chatTagsInHubs = false;  // also look up everyone who talks in a hub
    float hudScale = 0.85f;  // size of the overlay, Session Stats, Game HUD and notifications
    float menuScale = 1.0f;  // size of Gooseify's menu, on top of the window size (not Minecraft's GUI scale)
    bool gameHud = true;     // generator timers, the next event and your potion effects, in games
    bool gameEvents = true;  // on it: the next event and the game's time
    bool gameCounts = true;  // on it: your kills, final kills and beds this game
    bool questsHud = true;   // your Bed Wars quests, in lobbies (not in games); needs sessionHud

    // Automation. All off until you turn them on.
    bool autoGG = false;             // say ggText at the end of each game
    std::string ggText = "gg";       // sent to all chat; starts with '/' to send a command instead
    bool autoGL = false;             // say glText when a game starts
    std::string glText = "glhf";
    bool autoRequeue = false;        // /play the same mode again
    bool requeueOnElimination = false;  // as soon as you're eliminated, not only when the game ends
    float requeueDelay = 3.0f;       // seconds, so you can cancel (opening the menu cancels)

    // Corner notifications. Kinds: see notify::Kind.
    bool notifications = true;
    float notifyX = -1, notifyY = -1;  // where you dragged them: top-left as a fraction of the screen; -1 unset
    float notifySeconds = 5.0f;
    bool notifyKinds[8] = {true, true, true, true, true, true, false, false};
    bool notifySound = false;  // Windows' own notification sound with each

    // Party invites: who they're from, looked up for you. Never answered for you.
    bool inviteStats = true;
    float inviteMinFkdr = 0, inviteMinStars = 0;  // under either: no notification
    bool mentionStats = false;  // the stats of whoever says your name in chat
    bool duelCard = false;      // your opponent's card in chat when a 1v1 starts
    // The player-list key's real code while Gooseify has it unbound; 0 when it isn't. If the game
    // ever saved the unbound key, the next load puts this back.
    int tabKeyUnboundFrom = 0;
    std::string logPathOverride;  // empty = auto-detect latest.log

    // Player tables (core/ui/columns.cpp). Columns are listed in order; a column not listed is hidden.
    std::vector<std::string> overlayColumns{"seen", "stars", "fkdr", "mfkdr", "wlr", "finals", "wins", "ws", "tags"};
    std::vector<std::string> tabColumns{"hp", "stars", "fkdr", "mfkdr", "wlr", "ws", "ping", "tags"};
    std::vector<std::string> skywarsColumns{"seen", "stars", "kdr", "wlr", "wins", "tags"};  // the overlay in SkyWars
    std::vector<std::string> skywarsTabColumns{"hp", "stars", "kdr", "wlr", "wins", "ping", "tags"};
    std::vector<std::string> duelsColumns{"seen", "title", "wins", "wlr", "best", "tags"};
    std::vector<std::string> duelsTabColumns{"hp", "title", "wins", "wlr", "best", "ping", "tags"};
    int overlaySort = 0;      // 0 by team, 1 by the mode's ratio, 2 by stars (wins in Duels), 3 tagged players first
    bool lobbySummary = true;  // the overlay's line of lobby averages, tagged and nicked players
    bool compactRows = false;  // tighter rows in the overlay and tab list
    bool overlayShort = false;  // only names with their tags, stars and the mode's ratio
    bool teamBeds = true;       // each team's bed, or how many are left, on the overlay's Teams line
    bool bedwarsModeStats = false;  // Bed Wars figures for the size being played (doubles...) instead of overall
    // Session Stats' rows in Bed Wars: any of "fkdr", "wlr", "bblr", "finals", "wins", "beds", "time".
    std::vector<std::string> sessionRows{"fkdr", "wlr", "bblr", "finals", "wins", "beds"};
    int sessionCompare = 0;  // what the session is held against: 0 overall, 1 this month (Urchin; only has FKDR)
    float fkdrSteps[4] = {1, 3, 5, 10};          // where FKDR's colour changes, low to high
    float kdrSteps[4] = {1, 2, 3, 5};            // SkyWars' KDR
    float wlrSteps[4] = {1, 2, 3, 5};            // Duels' WLR

    // HUD layout (core/ui/hud.cpp), keyed by HUD: "overlay", "session", "game", "quests", "notify".
    std::map<std::string, HudLayout> hudLayouts;
    std::vector<LayoutProfile> layoutProfiles;  // the user's own; built-in ones live in the code
    bool snapHuds = true;                       // snap to edges, the centre and other HUDs while dragging
    bool reduceMotion = false;                  // no slides or fades
    bool updateCheck = true;                    // ask GitHub once per game whether there's a newer Gooseify
    bool developer = false;                     // the menu's Debug page
    bool frameTest = false;                     // time frames before, with and after Gooseify (util/frame_test.h)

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
    bool bordicWinstreak = false;    // Bordic: ping history, and its estimate when a player hides their winstreak (no key).
                                     // Off until chosen: it sends Bordic every player's UUID
};

// Global config. Read and written on the render thread; workers copy what they need.
Config& Cfg();
void LoadConfig();
// False if it couldn't be written; what changed is saved with the next one that works.
bool SaveConfig();
bool SaveFailed();  // the last SaveConfig couldn't write

}  // namespace goose
