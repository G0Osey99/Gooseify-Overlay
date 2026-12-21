// On-screen titles (trap alerts) and the Game HUD: generator timers and your potion effects.
#include "game/internal.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <map>
#include <string>
#include <vector>

#include <windows.h>

#include "game/chat.h"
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

// The server only sends a generator's floating text while you're near it, so each kind's last
// reading is kept and counted on from when you walk away. All generators of a kind share a timer.
struct GenMemory {
    int seconds = -1;   // last reading
    ULONGLONG at = 0;   // when
    int interval = 0;   // seconds between spawns, learned when the timer wraps; 0 = not seen yet
    std::string tier;
};
GenMemory g_memDiamond, g_memEmerald;

// Hypixel's spawn intervals by tier, used until a wrap has been seen.
int DefaultInterval(bool diamond, const std::string& tier) {
    const int t = tier == "III" ? 2 : tier == "II" ? 1 : 0;
    static const int kDiamond[] = {30, 23, 12}, kEmerald[] = {65, 50, 35};
    return diamond ? kDiamond[t] : kEmerald[t];
}

void RememberOrEstimate(Generator& g, GenMemory& m, bool diamond, ULONGLONG now) {
    if (g.count > 0 && g.seconds >= 0) {
        if (m.seconds >= 0 && now - m.at < 5000 && g.seconds > m.seconds + 2) {  // wrapped: a spawn just happened
            // Count the seconds since the last reading too, in case the wrap happened out of range.
            m.interval = g.seconds + (int)((now - m.at) / 1000) - m.seconds + 1;
            for (const char* t : {"I", "II", "III"})  // snap to a known interval if it's within a second or two
                if (std::abs(DefaultInterval(diamond, t) - m.interval) <= 2) m.interval = DefaultInterval(diamond, t);
        }
        if (!g.tier.empty() && g.tier != m.tier) {
            if (!m.tier.empty()) m.interval = 0;  // tier went up: relearn
            m.tier = g.tier;
        }
        m.seconds = g.seconds;
        m.at = now;
        return;
    }
    if (m.seconds < 0) return;  // never seen this game
    const int interval = m.interval > 0 ? m.interval : DefaultInterval(diamond, m.tier);
    long long left = m.seconds - (long long)((now - m.at) / 1000);
    if (left < 0) left = ((left % interval) + interval) % interval;
    g.seconds = (int)left;
    g.tier = m.tier;
    g.estimated = true;
}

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

// Warnings from your own effects: a buff about to run out, or Mining Fatigue from an enemy trap.
void WarnEffects(ULONGLONG now) {
    std::map<int, ULONGLONG> current;
    for (const auto& e : g_hud.effects) current[e.id] = e.endsAt;
    for (const auto& e : g_hud.effects) {
        auto it = g_effectsBefore.find(e.id);
        const bool isNew = it == g_effectsBefore.end();
        if (e.id == 4 && isNew && chat::CurrentMode() == stats::GameMode::Bedwars)
            notify::Push(notify::Kind::Trap, "Mining Fatigue", "You walked into a trap", 0xFFAA00);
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
    if (!inGame) {
        if (g_hud.inGame) {
            g_hud = {};
            g_effectsBefore.clear();  // the next game starts fresh, not diffed against this one
            g_memDiamond = {};
            g_memEmerald = {};
        }
        return;
    }
    if (!g_hud.inGame) {
        g_gameSince = GetTickCount64();
        g_loggedStands = false;
    }
    g_hud.inGame = true;
    const ULONGLONG now = GetTickCount64();
    if (now - g_lastHudRead < 500) return;
    g_lastHudRead = now;
    jobject world = env->GetObjectField(g_mc, g_fld[theWorld]);
    if (Failed(env) || !world) return;
    if (env->PushLocalFrame(32) != JNI_OK) {
        Failed(env);
        return;
    }
    if (chat::CurrentMode() == stats::GameMode::Bedwars) {
        ReadGenerators(env, world);
        RememberOrEstimate(g_hud.diamond, g_memDiamond, true, now);
        RememberOrEstimate(g_hud.emerald, g_memEmerald, false, now);
    }
    ReadEffects(env, now);
    env->PopLocalFrame(nullptr);
    WarnEffects(now);
}

}  // namespace goose::game::detail

namespace goose::game {
const GameHud& CurrentHud() { return detail::g_hud; }
}  // namespace goose::game
