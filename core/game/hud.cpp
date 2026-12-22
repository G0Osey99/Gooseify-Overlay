// On-screen titles (trap alerts) and the Game HUD: generator timers and your potion effects.
#include "game/internal.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iterator>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include <windows.h>

#include "game/chat.h"
#include "game/generators.h"
#include "notify.h"
#include "util/log.h"

namespace goose::game::detail {
using namespace map;

namespace {
// ---- Titles: the big centred text (trap alerts) --------------------------------------------------
// The game keeps the current title and subtitle in GuiIngame until they fade; a new pair while the
// timer runs is a new title.
ULONGLONG g_lastTitleRead = 0;
std::string g_lastTitle;

}  // namespace

void WatchTitles(JNIEnv* env) {
    if (!g_fld[displayedTitle] || !g_fld[displayedSubTitle] || !g_fld[titlesTimer] || !g_fld[ingameGUI]) return;
    const ULONGLONG now = GetTickCount64();
    if (now - g_lastTitleRead < 200) return;
    g_lastTitleRead = now;
    jobject gui = env->GetObjectField(g_mc, g_fld[ingameGUI]);
    if (Failed(env) || !gui) return;
    const int timer = env->GetIntField(gui, g_fld[titlesTimer]);
    if (Failed(env)) return;
    if (timer <= 0) {
        g_lastTitle.clear();  // the same title shown again later counts as new
        return;
    }
    auto title = static_cast<jstring>(env->GetObjectField(gui, g_fld[displayedTitle]));
    if (Failed(env)) return;
    auto sub = static_cast<jstring>(env->GetObjectField(gui, g_fld[displayedSubTitle]));
    if (Failed(env)) return;
    const std::string t = JavaString(env, title), s = JavaString(env, sub);
    if (title) env->DeleteLocalRef(title);
    if (sub) env->DeleteLocalRef(sub);
    const std::string both = t + '\n' + s;
    if (both == g_lastTitle) return;
    g_lastTitle = both;
    if (!t.empty() || !s.empty()) chat::OnTitle(t, s);
}

namespace {

// ---- Game HUD: generator timers and your potion effects ----------------------------------------
// Generator timers come from the floating text above each generator, the same text you'd read
// in the world ("Diamond", "Tier II", "Spawns in 23 seconds!"), so only generators within the
// game's entity range are counted. Effects are your own player's.
GameHud g_hud;
ULONGLONG g_lastHudRead = 0;
std::map<int, ULONGLONG> g_effectsBefore;  // id -> endsAt at the previous read, for WarnEffects
ULONGLONG g_effectsReadAt = 0;             // when that read was
ULONGLONG g_gameSince = 0;                 // when this game's HUD reads started
bool g_loggedStands = false;               // logged this game's floating text names yet

GeneratorClock g_diamondClock{true}, g_emeraldClock{false};

const char* PotionName(int id) {
    static const char* const kNames[] = {"",           "Speed",         "Slowness",        "Haste",
                                         "Mining Fatigue", "Strength",   "Instant Health",  "Instant Damage",
                                         "Jump Boost", "Nausea",        "Regeneration",    "Resistance",
                                         "Fire Resistance", "Water Breathing", "Invisibility", "Blindness",
                                         "Night Vision", "Hunger",      "Weakness",        "Poison",
                                         "Wither",     "Health Boost",  "Absorption",      "Saturation"};
    return id > 0 && id < (int)std::size(kNames) ? kNames[id] : "Effect";
}

void ReadGenerators(JNIEnv* env, jobject world) {
    g_hud.diamond = {};
    g_hud.emerald = {};
    if (!g_fld[loadedEntityList] || !g_fld[posX] || !g_fld[posZ] || !Has(getCustomNameTag) ||
        !g_cls[EntityArmorStand])
        return;
    jobject list = env->GetObjectField(world, g_fld[loadedEntityList]);
    if (Failed(env) || !list) return;
    auto arr = static_cast<jobjectArray>(env->CallObjectMethod(list, g_collToArray));
    if (Failed(env) || !arr) return;
    const jsize n = (std::min)(env->GetArrayLength(arr), (jsize)5000);
    g_hud.entities = n;
    g_hud.stands = g_hud.named = 0;
    // Once per game, a few seconds in, log the floating text Gooseify can see (to check the match).
    const bool logNames = !g_loggedStands && GetTickCount64() - g_gameSince > 8000;
    std::vector<std::string> sample;

    struct Stand {
        double x, z;
        std::string text;
    };
    std::vector<Stand> kinds, tiers, timers;
    for (jsize i = 0; i < n; ++i) {
        if (env->PushLocalFrame(4) != JNI_OK) {
            Failed(env);
            break;
        }
        jobject e = env->GetObjectArrayElement(arr, i);
        if (e && env->IsInstanceOf(e, g_cls[EntityArmorStand])) {
            ++g_hud.stands;
            auto jname = static_cast<jstring>(env->CallObjectMethod(e, g_meth[getCustomNameTag]));
            if (!Failed(env) && jname) {
                std::string s = chat::StripColors(JavaString(env, jname));
                if (!s.empty()) ++g_hud.named;
                if (logNames && !s.empty() && sample.size() < 40 &&
                    std::find(sample.begin(), sample.end(), s) == sample.end())
                    sample.push_back(s);
                if (!s.empty() && s.size() < 40) {
                    Stand st{env->GetDoubleField(e, g_fld[posX]), env->GetDoubleField(e, g_fld[posZ]), s};
                    if (!Failed(env)) {
                        if (s.find("Spawns in") != std::string::npos) timers.push_back(std::move(st));
                        else if (s.find("Tier ") != std::string::npos) tiers.push_back(std::move(st));
                        else if (s.size() <= 20 && (s.find("Diamond") != std::string::npos ||
                                                    s.find("Emerald") != std::string::npos))
                            kinds.push_back(std::move(st));
                    }
                }
            }
        }
        env->PopLocalFrame(nullptr);
    }

    if (logNames) {
        g_loggedStands = true;
        std::string all;
        for (const auto& s : sample) all += (all.empty() ? "" : " | ") + s;
        GLOG("game hud: %d entities, %d armor stands, %d named; %zu type, %zu tier, %zu timer stands. Names: %s", n,
             g_hud.stands, g_hud.named, kinds.size(), tiers.size(), timers.size(), all.c_str());
    }
    auto sameSpot = [](const Stand& a, const Stand& b) { return std::abs(a.x - b.x) < 1.5 && std::abs(a.z - b.z) < 1.5; };
    for (const auto& t : timers) {
        const size_t digit = t.text.find_first_of("0123456789", t.text.find("Spawns in"));
        if (digit == std::string::npos) continue;
        const int secs = std::atoi(t.text.c_str() + digit);
        for (const auto& k : kinds) {
            if (!sameSpot(t, k)) continue;
            Generator& g = k.text.find("Diamond") != std::string::npos ? g_hud.diamond : g_hud.emerald;
            ++g.count;
            if (g.seconds < 0 || secs < g.seconds) g.seconds = secs;
            for (const auto& tr : tiers)
                if (sameSpot(t, tr)) g.tier = tr.text.substr(tr.text.find("Tier ") + 5);
            break;
        }
    }
}

void ReadEffects(JNIEnv* env, ULONGLONG now) {
    g_hud.effects.clear();
    if (!g_fld[thePlayer] || !Has(getActivePotionEffects) || !Has(getPotionID) || !Has(getDuration)) return;
    jobject player = env->GetObjectField(g_mc, g_fld[thePlayer]);
    if (Failed(env) || !player) return;
    jobject coll = env->CallObjectMethod(player, g_meth[getActivePotionEffects]);
    if (Failed(env) || !coll) return;
    auto arr = static_cast<jobjectArray>(env->CallObjectMethod(coll, g_collToArray));
    if (Failed(env) || !arr) return;
    const jsize n = (std::min)(env->GetArrayLength(arr), (jsize)32);
    for (jsize i = 0; i < n; ++i) {
        jobject p = env->GetObjectArrayElement(arr, i);
        if (!p) continue;
        Effect e;
        e.id = env->CallIntMethod(p, g_meth[getPotionID]);
        if (Failed(env)) {
            env->DeleteLocalRef(p);
            continue;
        }
        const int ticks = env->CallIntMethod(p, g_meth[getDuration]);
        if (Failed(env)) {
            env->DeleteLocalRef(p);
            continue;
        }
        int amp = Has(getAmplifier) ? env->CallIntMethod(p, g_meth[getAmplifier]) : 0;
        if (Failed(env)) amp = 0;
        env->DeleteLocalRef(p);
        if (ticks <= 0 || ticks > 20 * 60 * 20) continue;  // over 20 minutes: a lobby effect, not a potion
        e.name = PotionName(e.id);
        e.level = amp + 1;
        e.endsAt = now + (ULONGLONG)ticks * 50;
        g_hud.effects.push_back(std::move(e));
    }
    std::sort(g_hud.effects.begin(), g_hud.effects.end(),
              [](const Effect& a, const Effect& b) { return a.endsAt < b.endsAt; });
}

// ---- Your inventory: arrows running low, and Magic Milk drunk ------------------------------------
constexpr int kBow = 261, kArrow = 262, kMilk = 335;
constexpr ULONGLONG kMilkMs = 30'000;
int g_arrows = -1, g_milk = -1;  // at the last read; -1: none yet
bool g_drinking = false;         // an item was being used then
ULONGLONG g_milkEnds = 0;
bool g_milkWarned = false;

void ReadInventory(JNIEnv* env, ULONGLONG now) {
    if (!g_fld[thePlayer] || !g_fld[playerInventory] || !g_fld[mainInventory] || !g_fld[stackSize] || !Has(getItem) || !Has(getIdFromItem) || !Has(isUsingItem)) return;
    jobject player = env->GetObjectField(g_mc, g_fld[thePlayer]);
    if (Failed(env) || !player) return;
    jobject inventory = env->GetObjectField(player, g_fld[playerInventory]);
    if (Failed(env) || !inventory) return;
    auto slots = static_cast<jobjectArray>(env->GetObjectField(inventory, g_fld[mainInventory]));
    if (Failed(env) || !slots) return;
    int arrows = 0, milk = 0;
    bool bow = false;
    const jsize n = (std::min)(env->GetArrayLength(slots), (jsize)64);
    for (jsize i = 0; i < n; ++i) {
        jobject stack = env->GetObjectArrayElement(slots, i);
        if (Failed(env)) return;
        if (!stack) continue;
        jobject item = env->CallObjectMethod(stack, g_meth[getItem]);
        if (Failed(env)) return;
        const int id = item ? env->CallStaticIntMethod(g_cls[Item], g_meth[getIdFromItem], item) : 0;
        if (Failed(env)) return;
        const int count = env->GetIntField(stack, g_fld[stackSize]);
        if (Failed(env)) return;
        bow |= id == kBow;
        if (id == kArrow) arrows += count;
        if (id == kMilk) milk += count;
        if (item) env->DeleteLocalRef(item);
        env->DeleteLocalRef(stack);
    }
    const bool drinking = env->CallBooleanMethod(player, g_meth[isUsingItem]);
    if (Failed(env)) return;
    // Without a bow the arrows were only being carried, and dying takes the bow too. With a screen open they
    // may be going into a chest.
    if (bow && !ScreenOpen())
        for (const int low : {0, 5})
            if (g_arrows > low && arrows <= low) {
                notify::Push(notify::Kind::Item, arrows ? "Low on arrows" : "Out of arrows", arrows ? std::to_string(arrows) + " left" : "", 0xFFAA00);
                break;
            }
    // Drunk, rather than dropped or lost: it was being used a moment ago.
    if (g_milk > 0 && milk == g_milk - 1 && g_drinking) {
        g_milkEnds = now + kMilkMs;
        g_milkWarned = false;
    }
    g_arrows = arrows;
    g_milk = milk;
    g_drinking = drinking;
}

void WatchMilk(ULONGLONG now) {
    if (chat::TakeMilkWoreOff() || now >= g_milkEnds) g_milkEnds = 0;
    if (!g_milkEnds) return;
    Effect e;
    e.id = -kMilk;  // not a potion's
    e.name = "Magic Milk";
    e.level = 0;
    e.endsAt = g_milkEnds;
    g_hud.effects.insert(std::upper_bound(g_hud.effects.begin(), g_hud.effects.end(), e, [](const Effect& a, const Effect& b) { return a.endsAt < b.endsAt; }), e);
    if (now + 5000 >= g_milkEnds && !std::exchange(g_milkWarned, true))
        notify::Push(notify::Kind::Item, "Magic Milk ending", "Traps see you again in 5 seconds", 0x55FFFF);
}

void ForgetInventory() {
    g_arrows = g_milk = -1;
    g_drinking = false;
    g_milkEnds = 0;
}

// Warnings from your own effects: a buff about to run out, or what an enemy trap does to you.
void WarnEffects(ULONGLONG now) {
    std::map<int, ULONGLONG> current;
    for (const auto& e : g_hud.effects) current[e.id] = e.endsAt;
    for (const auto& e : g_hud.effects) {
        auto it = g_effectsBefore.find(e.id);
        const bool isNew = it == g_effectsBefore.end();
        if (e.id == 4 && isNew && chat::CurrentMode() == stats::GameMode::Bedwars)
            notify::Push(notify::Kind::Trap, "Mining Fatigue", "You walked into a trap", 0xFFAA00);
        if (e.id == 15 && isNew && chat::CurrentMode() == stats::GameMode::Bedwars)
            notify::Push(notify::Kind::Trap, "Blindness", "You walked into a trap", 0xFFAA00);
        const bool watched = e.id == 1 || e.id == 5 || e.id == 8 || e.id == 14;  // speed, strength, jump, invisibility
        // Over 5 s left at the previous read, 5 s or less now.
        if (watched && !isNew && it->second > g_effectsReadAt + 5000 && e.endsAt <= now + 5000)
            notify::Push(notify::Kind::Potion, e.name + " " + std::to_string(e.level) + " ending",
                         "Runs out in 5 seconds", 0x55FFFF);
    }
    g_effectsBefore = std::move(current);
    g_effectsReadAt = now;
}

}  // namespace

void UpdateGameHud(JNIEnv* env) {
    const bool inGame = chat::CurrentPlace() == chat::Place::Game;
    static ULONGLONG unknownSince = 0;  // no sidebar for a moment: the game is still on
    if (chat::CurrentPlace() != chat::Place::Unknown) unknownSince = 0;
    else if (g_hud.inGame) {
        if (!unknownSince) unknownSince = GetTickCount64();
        if (GetTickCount64() - unknownSince < 5000) return;
    }
    if (!inGame) {
        if (g_hud.inGame) {
            g_hud = {};
            g_effectsBefore.clear();  // the next game starts fresh, not diffed against this one
            ForgetInventory();
            g_diamondClock.Reset();
            g_emeraldClock.Reset();
        }
        return;
    }
    if (!g_hud.inGame) {
        g_gameSince = GetTickCount64();
        g_loggedStands = false;
    }
    g_hud.inGame = true;
    const ULONGLONG now = GetTickCount64();
    if (!TakeTurn(now, g_lastHudRead, 500)) return;
    g_lastHudRead = now;
    jobject world = env->GetObjectField(g_mc, g_fld[theWorld]);
    if (Failed(env) || !world) return;
    if (env->PushLocalFrame(32) != JNI_OK) {
        Failed(env);
        return;
    }
    if (chat::CurrentMode() == stats::GameMode::Bedwars) {
        ReadGenerators(env, world);
        const chat::Sidebar& sidebar = LastSidebar();
        g_diamondClock.Update(g_hud.diamond, sidebar.diamondTier, sidebar.teams <= 4, now);
        g_emeraldClock.Update(g_hud.emerald, sidebar.emeraldTier, sidebar.teams <= 4, now);
        g_hud.event = sidebar.event;
        g_hud.eventIn = sidebar.eventIn;
        g_hud.gameTime = sidebar.gameTime;
        g_hud.teams.clear();
        for (const auto& t : sidebar.beds) g_hud.teams.push_back({t.letter, t.bed, t.left});
        const auto tally = chat::Tally();
        g_hud.counted = ChatReadable();
        g_hud.kills = tally.kills;
        g_hud.finals = tally.finals;
        g_hud.beds = tally.beds;
        ReadInventory(env, now);
    }
    ReadEffects(env, now);
    env->PopLocalFrame(nullptr);
    WarnEffects(now);
    WatchMilk(now);
}

}  // namespace goose::game::detail

namespace goose::game {
const GameHud& CurrentHud() { return detail::g_hud; }
}  // namespace goose::game
