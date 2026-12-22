// Tab mode 2: Gooseify's own tab list, and keeping the player-list key binding safe while the
// game's own list is hidden.
#include "game/internal.h"

#include <algorithm>
#include <atomic>
#include <string>
#include <vector>

#include <windows.h>

#include "config.h"
#include "game/chat.h"
#include "util/log.h"

namespace goose::game::detail {
using namespace map;

namespace {
// ---- Gooseify's own tab list -----------------------------------------------------------------
// While the tab key is held we read the player list and the UI draws it. The game's own list is
// hidden by clearing the key binding's "pressed" flag: the game only sets it on key events, and
// only draws its list while it reads as pressed. This works the same on any client.
TabList g_tabList;
ULONGLONG g_lastTabRead = 0;
// Every entry the game itself would list, NPCs included, for sizing the cover over its own list.
struct GameRow {
    std::string formatted;
    int health = -1;
};
std::vector<GameRow> g_gameRows;

// While Gooseify's list is in use and no screen is open, the player-list key is unbound, so neither
// the game nor a client that draws its own list (Lunar) ever sees it held; Gooseify watches the
// physical key itself. The game saves options.txt from screens, from F3 combos and possibly on
// exit, so the binding is put back while a screen is open, while F3 is held, once the game stops
// running or its window is closing, and on unload. As a last resort the real code is kept in
// Gooseify's config, and the next load repairs a binding that was saved unbound.
bool g_tabKeyUnbound = false;
std::atomic<bool> g_closing{false};  // window closing: the game may save options on its way out
int g_tabKeyCode = 0;  // the real binding while unbound

bool CanUnbindTabKey() { return Has(setKeyCode) && Has(resetKeyBindings) && g_cls[KeyBinding]; }

// True once the binding has the code (the key -> binding lookup is rebuilt too).
bool SetTabKey(JNIEnv* env, jobject bind, int code) {
    Failed(env);  // nothing may be pending before the call
    env->CallVoidMethod(bind, g_meth[setKeyCode], code);
    if (Failed(env)) return false;
    env->CallStaticVoidMethod(g_cls[KeyBinding], g_meth[resetKeyBindings]);
    Failed(env);  // the code is set either way; a stale lookup only affects key events
    return true;
}

// Only marked restored once it worked; otherwise it's tried again next frame.
void RestoreTabKey(JNIEnv* env, jobject bind) {
    if (!g_tabKeyUnbound) return;
    if (!SetTabKey(env, bind, g_tabKeyCode)) return;
    g_tabKeyUnbound = false;
    GLOG("tab key: binding restored (%d)", g_tabKeyCode);
}

// Remember the real code in Gooseify's config (written only when it changes).
void RememberTabKey(int code) {
    if (Cfg().tabKeyUnboundFrom == code) return;
    Cfg().tabKeyUnboundFrom = code;
    SaveConfig();
}

// Once per load: if a previous session's unbound key got saved (the binding reads 0 and the config
// remembers a real code), put the code back and save options.txt with it.
void RepairTabKey(JNIEnv* env, jobject bind) {
    static bool checked = false;
    if (checked) return;
    checked = true;
    const int remembered = Cfg().tabKeyUnboundFrom;
    if (remembered == 0) return;
    const int now = env->CallIntMethod(bind, g_meth[getKeyCode]);
    if (Failed(env)) return;
    if (now == 0 && SetTabKey(env, bind, remembered)) {
        GLOG("tab key: was saved unbound; restored to %d", remembered);
        if (Has(saveOptions) && g_fld[gameSettings]) {
            jobject settings = env->GetObjectField(g_mc, g_fld[gameSettings]);
            if (!Failed(env) && settings) {
                env->CallVoidMethod(settings, g_meth[saveOptions]);
                Failed(env);
            }
        }
    }
    RememberTabKey(0);
}

void RestoreTabKey(JNIEnv* env) {
    if (!g_tabKeyUnbound || !g_mc || !g_fld[gameSettings] || !g_fld[keyBindPlayerList]) return;
    jobject settings = env->GetObjectField(g_mc, g_fld[gameSettings]);
    jobject bind = !Failed(env) && settings ? env->GetObjectField(settings, g_fld[keyBindPlayerList]) : nullptr;
    if (!Failed(env) && bind) RestoreTabKey(env, bind);
}

bool CustomTabSupported() {
    return Has(getNetHandler) && Has(getPlayerInfoMap) && Has(getGameProfile) && Has(profileName) &&
           Has(getPlayerTeam) && Has(formatPlayerName) && Has(getKeyCode) && g_fld[gameSettings] &&
           g_fld[keyBindPlayerList] && g_fld[keyPressed] && g_fld[currentScreen] && g_fld[theWorld] && g_collToArray;
}

// LWJGL 2 key codes are DirectInput scan codes; mouse buttons are -100 and up.
int VirtualKey(int code) {
    if (code < 0) {
        switch (code + 100) {
            case 0: return VK_LBUTTON;
            case 1: return VK_RBUTTON;
            case 2: return VK_MBUTTON;
            case 3: return VK_XBUTTON1;
            case 4: return VK_XBUTTON2;
        }
        return 0;
    }
    if (code == 0) return 0;
    const UINT scan = (code & 0x80) ? (0xE000u | (code & 0x7F)) : (UINT)code;
    return (int)MapVirtualKeyW(scan, MAPVK_VSC_TO_VK_EX);
}

bool GameInFront() {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}

std::string Formatted(JNIEnv* env, jobject comp) {
    if (!comp || !Has(getFormattedText)) return {};
    auto s = static_cast<jstring>(env->CallObjectMethod(comp, g_meth[getFormattedText]));
    if (Failed(env) || !s) return {};
    return JavaString(env, s);
}

void ReadTabList(JNIEnv* env, jobject world) {
    jobject net = env->CallObjectMethod(g_mc, g_meth[getNetHandler]);
    if (Failed(env) || !net) return;
    jobject infos = env->CallObjectMethod(net, g_meth[getPlayerInfoMap]);
    if (Failed(env) || !infos) return;
    auto arr = static_cast<jobjectArray>(env->CallObjectMethod(infos, g_collToArray));
    if (Failed(env) || !arr) return;
    const jsize n = (std::min)(env->GetArrayLength(arr), (jsize)80);  // the game shows at most 80
    if (env->PushLocalFrame(n * 12 + 32) != JNI_OK) {
        Failed(env);
        return;
    }

    jobject board = Has(getScoreboard) ? env->CallObjectMethod(world, g_meth[getScoreboard]) : nullptr;
    if (Failed(env)) board = nullptr;
    jobject listObjective = board && Has(getObjectiveInDisplaySlot)
                                ? env->CallObjectMethod(board, g_meth[getObjectiveInDisplaySlot], 0)  // 0: tab list
                                : nullptr;
    if (Failed(env)) listObjective = nullptr;
    jobject textures = Has(getTextureManager) ? env->CallObjectMethod(g_mc, g_meth[getTextureManager]) : nullptr;
    if (Failed(env)) textures = nullptr;

    struct Row {
        TabPlayer p;
        std::string team;
    };
    std::vector<Row> rows;
    int hidden = 0;
    g_gameRows.clear();
    for (jsize i = 0; i < n; ++i) {
        jobject info = env->GetObjectArrayElement(arr, i);
        jobject profile = info ? env->CallObjectMethod(info, g_meth[getGameProfile]) : nullptr;
        if (Failed(env) || !profile) continue;
        auto jname = static_cast<jstring>(env->CallObjectMethod(profile, g_meth[profileName]));
        if (Failed(env) || !jname) continue;
        Row r;
        r.p.name = JavaString(env, jname);

        jobject team = env->CallObjectMethod(info, g_meth[getPlayerTeam]);
        if (Failed(env)) team = nullptr;
        if (team && Has(getRegisteredName)) {
            auto t = static_cast<jstring>(env->CallObjectMethod(team, g_meth[getRegisteredName]));
            if (!Failed(env) && t) r.team = JavaString(env, t);
        }
        // What the game would show: the server's display name if it set one, else the team-formatted name.
        jobject shown = Has(getDisplayName) ? env->CallObjectMethod(info, g_meth[getDisplayName]) : nullptr;
        if (Failed(env)) shown = nullptr;
        if (shown) r.p.formatted = Formatted(env, shown);
        if (r.p.formatted.empty()) {
            auto f = static_cast<jstring>(
                env->CallStaticObjectMethod(g_cls[ScorePlayerTeam], g_meth[formatPlayerName], team, jname));
            r.p.formatted = !Failed(env) && f ? JavaString(env, f) : r.p.name;
        }
        // Hypixel's NPCs: "[NPC] Name" (from their team), a version-2 UUID, or in a game no team. The
        // game still lists them, so they count towards the cover's size.
        if (chat::StripColors(r.p.formatted).rfind("[NPC]", 0) == 0 || IsNpcProfile(env, profile) ||
            !IsGamePlayer(r.p.name, r.p.formatted)) {
            ++hidden;
            g_gameRows.push_back({r.p.formatted, -1});
            continue;
        }
        if (Has(getResponseTime)) {
            r.p.ping = env->CallIntMethod(info, g_meth[getResponseTime]);
            if (Failed(env)) r.p.ping = 0;
        }
        if (listObjective && Has(getValueFromObjective) && Has(getScorePoints)) {
            jobject score = env->CallObjectMethod(board, g_meth[getValueFromObjective], jname, listObjective);
            if (!Failed(env) && score) {
                r.p.health = env->CallIntMethod(score, g_meth[getScorePoints]);
                if (Failed(env)) r.p.health = -1;
            }
        }
        // Asking for the skin also starts loading it; until then the game hands back the default skin.
        if (textures && Has(getLocationSkin) && Has(getTexture) && Has(getGlTextureId)) {
            jobject loc = env->CallObjectMethod(info, g_meth[getLocationSkin]);
            jobject tex = !Failed(env) && loc ? env->CallObjectMethod(textures, g_meth[getTexture], loc) : nullptr;
            if (!Failed(env) && tex) {
                const int id = env->CallIntMethod(tex, g_meth[getGlTextureId]);
                if (!Failed(env) && id > 0) r.p.skin = (unsigned)id;
            }
        }
        g_gameRows.push_back({r.p.formatted, r.p.health});
        rows.push_back(std::move(r));
    }
    static int lastHidden = -1;
    static ULONGLONG lastHiddenLog = 0;
    if (hidden != lastHidden && GetTickCount64() - lastHiddenLog > 60000) {  // at most once a minute
        lastHidden = hidden;
        lastHiddenLog = GetTickCount64();
        GLOG("tab list: %d NPCs hidden, %d players shown", hidden, (int)rows.size());
    }
    std::stable_sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) {
        return a.team != b.team ? a.team < b.team : a.p.name < b.p.name;  // the game's order
    });
    g_tabList.players.clear();
    for (auto& r : rows) g_tabList.players.push_back(std::move(r.p));

    g_tabList.header.clear();
    g_tabList.footer.clear();
    jobject gui = env->GetObjectField(g_mc, g_fld[ingameGUI]);
    jobject overlay = !Failed(env) && gui && Has(getTabList) ? env->CallObjectMethod(gui, g_meth[getTabList]) : nullptr;
    if (!Failed(env) && overlay) {
        if (g_fld[tabHeader]) {
            jobject h = env->GetObjectField(overlay, g_fld[tabHeader]);
            if (!Failed(env)) g_tabList.header = Formatted(env, h);
        }
        if (g_fld[tabFooter]) {
            jobject f = env->GetObjectField(overlay, g_fld[tabFooter]);
            if (!Failed(env)) g_tabList.footer = Formatted(env, f);
        }
    }
    env->PopLocalFrame(nullptr);
}

// Works out where the game draws its own list, following GuiPlayerTabOverlay.renderPlayerlist:
// columns of up to 20 rows, each row head + name + score + 13, header and footer lines above and
// below, centred at the top. Widths come from the game's font; the GUI scale as ScaledResolution does.
void ComputeCover(JNIEnv* env, jobject settings) {
    TabList& t = g_tabList;
    t.coverLeft = t.coverTop = t.coverRight = t.coverBottom = 0;
    if (g_tabKeyUnbound) return;  // no client sees the key, so nothing to cover
    if (!Has(getStringWidth) || !g_fld[fontRendererObj] || !g_fld[guiScale] || !g_fld[displayWidth] ||
        !g_fld[displayHeight] || g_gameRows.empty())
        return;
    jobject font = env->GetObjectField(g_mc, g_fld[fontRendererObj]);
    if (Failed(env) || !font) return;
    const int dw = env->GetIntField(g_mc, g_fld[displayWidth]);
    const int dh = env->GetIntField(g_mc, g_fld[displayHeight]);
    int setting = env->GetIntField(settings, g_fld[guiScale]);
    if (Failed(env) || dw <= 0 || dh <= 0) return;
    if (setting == 0) setting = 1000;
    int scale = 1;
    while (scale < setting && dw / (scale + 1) >= 320 && dh / (scale + 1) >= 240) ++scale;
    const int width = dw / scale;

    auto textWidth = [&](const std::string& s) {
        jstring js = env->NewStringUTF(s.c_str());
        const int w = js ? env->CallIntMethod(font, g_meth[getStringWidth], js) : 0;
        if (js) env->DeleteLocalRef(js);
        return Failed(env) ? 0 : w;
    };
    int nameW = 0, scoreW = 0;
    for (const auto& p : g_gameRows) {
        nameW = (std::max)(nameW, textWidth(p.formatted));
        if (p.health >= 0) scoreW = (std::max)(scoreW, textWidth(" " + std::to_string(p.health)));
    }
    const int count = (int)g_gameRows.size();
    int columns = 1, rows = count;
    while (rows > 20) {
        ++columns;
        rows = (count + columns - 1) / columns;
    }
    // +12 for the badge some clients (Lunar) put in front of each name.
    const int colW = (std::min)(columns * (9 + nameW + scoreW + 13 + 12), width - 50) / columns;
    int boxW = colW * columns + (columns - 1) * 5;
    auto lines = [&](const std::string& text) {
        int n = 0;
        size_t start = 0;
        while (!text.empty() && start <= text.size()) {
            size_t end = text.find('\n', start);
            if (end == std::string::npos) end = text.size();
            boxW = (std::max)(boxW, textWidth(text.substr(start, end - start)));
            ++n;
            start = end + 1;
        }
        return n;
    };
    const int headerLines = lines(t.header), footerLines = lines(t.footer);
    int bottom = 10;
    if (headerLines) bottom += headerLines * 9 + 1;
    bottom += rows * 9;
    if (footerLines) bottom += 1 + footerLines * 9;
    t.coverLeft = (float)((width / 2 - boxW / 2 - 1) * scale);
    t.coverRight = (float)((width / 2 + boxW / 2 + 1) * scale);
    t.coverTop = (float)(9 * scale);
    t.coverBottom = (float)(bottom * scale);
}

}  // namespace

// The list is also read in the background about once a second, so it's ready the moment the key
// goes down (and skins have started loading); while the key is held it's refreshed 10 times a second.
void UpdateCustomTab(JNIEnv* env) {
    const bool wasVisible = g_tabList.visible;
    g_tabList.visible = false;
    if (!CustomTabSupported()) return;
    jobject settings = env->GetObjectField(g_mc, g_fld[gameSettings]);
    if (Failed(env) || !settings) return;
    jobject bind = env->GetObjectField(settings, g_fld[keyBindPlayerList]);
    if (Failed(env) || !bind) return;
    jobject world = env->GetObjectField(g_mc, g_fld[theWorld]);
    if (Failed(env)) world = nullptr;
    jobject screen = env->GetObjectField(g_mc, g_fld[currentScreen]);
    if (Failed(env)) screen = nullptr;

    if (CanUnbindTabKey()) RepairTabKey(env, bind);

    // Unbind while in a world with no screen open and Gooseify's list chosen; otherwise put it back.
    bool running = true;
    if (g_fld[mcRunning]) {
        running = env->GetBooleanField(g_mc, g_fld[mcRunning]) != JNI_FALSE;
        if (Failed(env)) running = true;
    }
    const bool f3 = (GetAsyncKeyState(VK_F3) & 0x8000) != 0;  // F3 combos can save options.txt
    const bool unbind = Cfg().tabMode == 2 && world && !screen && !f3 && running && !g_closing && CanUnbindTabKey();
    if (!unbind) {
        RestoreTabKey(env, bind);
    } else if (!g_tabKeyUnbound) {
        const int code = env->CallIntMethod(bind, g_meth[getKeyCode]);
        if (!Failed(env) && code == 0) RememberTabKey(0);  // the player chose no key: don't "repair" that later
        if (!Failed(env) && code != 0) {  // already unbound by the player: nothing to watch
            RememberTabKey(code);  // before the binding changes, so a crash can't lose it
            g_tabKeyCode = code;
            if (SetTabKey(env, bind, 0)) {
                g_tabKeyUnbound = true;
                // Its release would now map to nothing, so don't leave it marked as held.
                env->SetBooleanField(bind, g_fld[keyPressed], JNI_FALSE);
                Failed(env);
                GLOG("tab key: unbound while Gooseify's list is in use (was %d)", code);
            }
        }
    }

    if (Cfg().tabMode != 2) return;
    if (!world) {
        g_tabList.players.clear();  // no world: whatever we had belongs to the last one
        g_gameRows.clear();
        return;
    }
    const ULONGLONG now = GetTickCount64();
    auto read = [&] {
        g_lastTabRead = now;
        ReadTabList(env, world);
        ComputeCover(env, settings);
    };

    const int code = g_tabKeyUnbound ? g_tabKeyCode : env->CallIntMethod(bind, g_meth[getKeyCode]);
    if (Failed(env)) return;
    const int vk = VirtualKey(code);
    // The game doesn't show its list over a screen either.
    const bool held = vk && (GetAsyncKeyState(vk) & 0x8000) && GameInFront() && !screen;
    if (!held) {
        if (TakeTurn(now - g_lastTabRead >= 1000)) read();  // background read
        return;
    }

    if (env->GetBooleanField(bind, g_fld[keyPressed])) env->SetBooleanField(bind, g_fld[keyPressed], JNI_FALSE);
    if (Failed(env)) return;
    g_tabList.visible = true;
    // Just pressed with a recent background read: show that now, refresh on a later frame.
    if (!wasVisible && !g_tabList.players.empty() && now - g_lastTabRead < 1500) return;
    if (now - g_lastTabRead >= 100 || g_tabList.players.empty()) read();
}

void ShutdownTabList(JNIEnv* env) {
    env->ExceptionClear();
    if (env->PushLocalFrame(8) != JNI_OK) {
        Failed(env);
        return;
    }
    RestoreTabKey(env);
    env->PopLocalFrame(nullptr);
    if (!g_tabKeyUnbound) RememberTabKey(0);  // restored cleanly: nothing to repair next time
}

}  // namespace goose::game::detail

namespace goose::game {
const TabList& CurrentTab() { return detail::g_tabList; }
void WindowClosing() { detail::g_closing = true; }
}  // namespace goose::game
