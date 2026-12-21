#include "config.h"

#include <algorithm>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <vector>
#include <nlohmann/json.hpp>

#include "util/log.h"
#include "util/paths.h"
#include "util/secret.h"

namespace goose {

namespace {
Config g_cfg;

// Bump when a setting is renamed, moved or changes meaning, and add a step to Migrate.
constexpr int kConfigVersion = 2;

bool g_damaged = false;  // something in config.json couldn't be read, this load

// A setting's value, or the default if it's missing or the wrong type, so one bad setting doesn't
// cost the others.
template <class V>
V Value(const nlohmann::json& j, const char* key, V fallback) {
    try {
        return j.value(key, fallback);
    } catch (const nlohmann::json::exception& e) {
        GLOG("config.json: \"%s\" is unusable (%s)", key, e.what());
        g_damaged = true;
        return fallback;
    }
}
std::string Value(const nlohmann::json& j, const char* key, const char* fallback) {
    return Value(j, key, std::string(fallback));
}

// API keys are saved as this and the encrypted key. Without it, it's a plain one from before.
constexpr const char* kSecretPrefix = "dpapi:";
bool g_plainKeys = false;  // a key in config.json wasn't encrypted, this load

std::string ReadKey(const nlohmann::json& j, const char* key) {
    const std::string saved = Value(j, key, "");
    if (saved.rfind(kSecretPrefix, 0) != 0) {
        g_plainKeys |= !saved.empty();
        return saved;
    }
    if (auto plain = secret::Unprotect(saved.substr(std::strlen(kSecretPrefix)))) return *plain;
    GLOG("config.json: \"%s\" was saved on another PC or Windows account; enter it again", key);
    g_damaged = true;
    return {};
}

std::string SavedKey(const std::string& plain) {
    if (plain.empty()) return {};
    if (auto s = secret::Protect(plain)) return kSecretPrefix + *s;
    GLOG("couldn't encrypt an API key; saving it as it is");
    return plain;
}

// Brings a config written by an older Gooseify up to kConfigVersion, one step at a time.
void Migrate(nlohmann::json& j) {
    const int from = Value(j, "version", 0);
    if (from > kConfigVersion) {
        GLOG("config.json is from a newer Gooseify (version %d); reading what this one knows", from);
        return;
    }
    if (from < 1) {
        // Before versioning: "tabStats" (on/off) became "tabMode" (0 game's own, 2 Gooseify's).
        if (!j.contains("tabMode") && j.contains("tabStats")) j["tabMode"] = Value(j, "tabStats", true) ? 2 : 0;
        j.erase("tabStats");
    }
    if (from < 2) {
        // Requeue on elimination was on by default; only keep it for someone who uses requeue.
        if (!Value(j, "autoRequeue", false)) j.erase("requeueOnElimination");
    }
    if (from != kConfigVersion) GLOG("config.json migrated from version %d to %d", from, kConfigVersion);
    j["version"] = kConfigVersion;
}
std::filesystem::path ConfigPath() { return paths::DataDir() / L"config.json"; }

// Keeps the file as it was, keys and all, before a save writes over it.
bool KeepDamagedCopy() {
    const auto copy = paths::DataDir() / ("config.damaged-" + std::to_string((long long)std::time(nullptr)) + ".json");
    std::error_code ec;
    std::filesystem::copy_file(ConfigPath(), copy, std::filesystem::copy_options::overwrite_existing, ec);
    if (ec) GLOG("couldn't keep a copy of the damaged config.json: %s", ec.message().c_str());
    else GLOG("kept the damaged config.json as %s", copy.filename().string().c_str());
    return !ec;
}
}  // namespace

Config& Cfg() { return g_cfg; }

void LoadConfig() {
    std::ifstream in(ConfigPath());
    if (!in) return;
    g_damaged = g_plainKeys = false;
    try {
        auto j = nlohmann::json::parse(in);
        if (!j.is_object()) throw std::runtime_error("not an object");
        Migrate(j);
        g_cfg.hypixelApiKey = ReadKey(j, "hypixelApiKey");
        g_cfg.menuKey = Value(j, "menuKey", g_cfg.menuKey);
        g_cfg.overlayVisible = Value(j, "overlayVisible", g_cfg.overlayVisible);
        g_cfg.overlayKey = std::clamp(Value(j, "overlayKey", g_cfg.overlayKey), 0, 0xFE);
        g_cfg.overlayHold = Value(j, "overlayHold", g_cfg.overlayHold);
        g_cfg.overlayAutoHide = Value(j, "overlayAutoHide", g_cfg.overlayAutoHide);
        g_cfg.overlayHideAfter = std::clamp(Value(j, "overlayHideAfter", g_cfg.overlayHideAfter), 5.0f, 120.0f);
        g_cfg.tabMode = std::clamp(Value(j, "tabMode", g_cfg.tabMode), 0, 2);
        g_cfg.tabScale = std::clamp(Value(j, "tabScale", g_cfg.tabScale), 0.6f, 2.0f);
        g_cfg.sessionHud = Value(j, "sessionHud", g_cfg.sessionHud);
        g_cfg.chatTags = Value(j, "chatTags", g_cfg.chatTags);
        g_cfg.hudScale = std::clamp(Value(j, "hudScale", g_cfg.hudScale), 0.5f, 1.6f);
        g_cfg.gameHud = Value(j, "gameHud", g_cfg.gameHud);
        g_cfg.questsHud = Value(j, "questsHud", g_cfg.questsHud);
        g_cfg.autoGG = Value(j, "autoGG", g_cfg.autoGG);
        g_cfg.ggText = Value(j, "ggText", g_cfg.ggText).substr(0, 100);
        g_cfg.autoGL = Value(j, "autoGL", g_cfg.autoGL);
        g_cfg.glText = Value(j, "glText", g_cfg.glText).substr(0, 100);
        g_cfg.autoRequeue = Value(j, "autoRequeue", g_cfg.autoRequeue);
        g_cfg.requeueOnElimination = Value(j, "requeueOnElimination", g_cfg.requeueOnElimination);
        g_cfg.requeueDelay = std::clamp(Value(j, "requeueDelay", g_cfg.requeueDelay), 1.0f, 15.0f);
        g_cfg.notifications = Value(j, "notifications", g_cfg.notifications);
        g_cfg.notifyCorner = std::clamp(Value(j, "notifyCorner", g_cfg.notifyCorner), 0, 3);
        g_cfg.tabKeyUnboundFrom = Value(j, "tabKeyUnboundFrom", 0);
        g_cfg.notifyX = Value(j, "notifyX", -1.0f);
        g_cfg.notifyY = Value(j, "notifyY", -1.0f);
        if (g_cfg.notifyX < 0 || g_cfg.notifyX > 1 || g_cfg.notifyY < 0 || g_cfg.notifyY > 1) g_cfg.notifyX = g_cfg.notifyY = -1;
        g_cfg.notifySeconds = std::clamp(Value(j, "notifySeconds", g_cfg.notifySeconds), 1.0f, 30.0f);
        if (auto k = j.find("notifyKinds"); k != j.end() && k->is_array())
            for (size_t i = 0; i < k->size() && i < std::size(g_cfg.notifyKinds); ++i)
                if ((*k)[i].is_boolean()) g_cfg.notifyKinds[i] = (*k)[i].get<bool>();
        g_cfg.logPathOverride = Value(j, "logPathOverride", "");
        g_cfg.urchinKey = ReadKey(j, "urchinKey");
        g_cfg.xadiaKey = ReadKey(j, "xadiaKey");
        g_cfg.watcherKey = ReadKey(j, "watcherKey");
        g_cfg.bordicKey = ReadKey(j, "bordicKey");
        g_cfg.urchinMonthly = Value(j, "urchinMonthly", g_cfg.urchinMonthly);
        g_cfg.xadiaVerifiedOnly = Value(j, "xadiaVerifiedOnly", g_cfg.xadiaVerifiedOnly);
        g_cfg.bordicWinstreak = Value(j, "bordicWinstreak", g_cfg.bordicWinstreak);
        auto readList = [&](const char* key, std::vector<std::string>& out) {
            auto it = j.find(key);
            if (it == j.end() || !it->is_array()) return;
            out.clear();
            for (const auto& v : *it)
                if (v.is_string() && out.size() < 20) out.push_back(v.get<std::string>());
        };
        readList("overlayColumns", g_cfg.overlayColumns);
        readList("tabColumns", g_cfg.tabColumns);
        readList("skywarsColumns", g_cfg.skywarsColumns);
        readList("skywarsTabColumns", g_cfg.skywarsTabColumns);
        readList("duelsColumns", g_cfg.duelsColumns);
        readList("duelsTabColumns", g_cfg.duelsTabColumns);
        g_cfg.overlaySort = std::clamp(Value(j, "overlaySort", 0), 0, 3);
        g_cfg.compactRows = Value(j, "compactRows", false);
        g_cfg.lobbySummary = Value(j, "lobbySummary", true);
        g_cfg.inviteStats = Value(j, "inviteStats", true);
        g_cfg.inviteMinFkdr = Value(j, "inviteMinFkdr", 0.f);
        g_cfg.inviteMinStars = Value(j, "inviteMinStars", 0.f);
        auto readSteps = [&](const char* key, float (&out)[4]) {
            auto it = j.find(key);
            if (it == j.end() || !it->is_array() || it->size() != 4) return;
            for (int i = 0; i < 4; ++i)
                if ((*it)[i].is_number()) out[i] = std::clamp((*it)[i].get<float>(), 0.f, 100000.f);
            std::sort(std::begin(out), std::end(out));
        };
        readSteps("fkdrSteps", g_cfg.fkdrSteps);
        readSteps("starSteps", g_cfg.starSteps);
        readSteps("kdrSteps", g_cfg.kdrSteps);
        readSteps("skyStarSteps", g_cfg.skyStarSteps);
        readSteps("wlrSteps", g_cfg.wlrSteps);
        g_cfg.snapHuds = Value(j, "snapHuds", true);
        g_cfg.developer = Value(j, "developer", false);
        g_cfg.menuScale = std::clamp(Value(j, "menuScale", 1.0f), 0.75f, 1.5f);
        g_cfg.reduceMotion = Value(j, "reduceMotion", false);
        auto readLayouts = [](const nlohmann::json& o) {
            std::map<std::string, HudLayout> out;
            if (!o.is_object()) return out;
            for (auto it = o.begin(); it != o.end(); ++it) {
                const auto& v = it.value();
                if (!v.is_object()) continue;
                HudLayout l;
                l.anchor = std::clamp(Value(v, "anchor", 0), 0, 3);
                l.x = std::clamp(Value(v, "x", 12.f), -4000.f, 4000.f);
                l.y = std::clamp(Value(v, "y", 12.f), -4000.f, 4000.f);
                l.scale = std::clamp(Value(v, "scale", 1.f), 0.5f, 2.f);
                l.opacity = std::clamp(Value(v, "opacity", 1.f), 0.2f, 1.f);
                out[it.key()] = l;
            }
            return out;
        };
        g_cfg.hudLayouts = readLayouts(Value(j, "hudLayouts", nlohmann::json::object()));
        g_cfg.layoutProfiles.clear();
        if (auto p = j.find("layoutProfiles"); p != j.end() && p->is_array())
            for (const auto& e : *p) {
                if (!e.is_object() || !e.contains("name")) continue;
                LayoutProfile lp;
                lp.name = Value(e, "name", "").substr(0, 40);
                lp.layouts = readLayouts(Value(e, "layouts", nlohmann::json::object()));
                if (auto vis = e.find("visible"); vis != e.end() && vis->is_object())
                    for (auto it = vis->begin(); it != vis->end(); ++it)
                        if (it.value().is_boolean()) lp.visible[it.key()] = it.value().get<bool>();
                if (!lp.name.empty()) g_cfg.layoutProfiles.push_back(std::move(lp));
            }
        g_cfg.theme = Value(j, "theme", g_cfg.theme);
        g_cfg.accent = Value(j, "accent", 0u) & 0xFFFFFF;
        g_cfg.colorblind = Value(j, "colorblind", false);
        g_cfg.themeColors.clear();
        if (auto c = j.find("themeColors"); c != j.end() && c->is_object())
            for (auto it = c->begin(); it != c->end(); ++it)
                if (it.value().is_string()) g_cfg.themeColors.emplace_back(it.key(), it.value().get<std::string>());
    } catch (const std::exception& e) {
        GLOG("config.json can't be read (%s); what's missing gets its default", e.what());
        g_damaged = true;
    }
    in.close();
    // Saved at once, so there's one copy rather than one per start, and plain keys get encrypted.
    if (g_damaged ? KeepDamagedCopy() : g_plainKeys) SaveConfig();
}

void SaveConfig() {
    nlohmann::json j = {
        {"version", kConfigVersion},
        {"hypixelApiKey", SavedKey(g_cfg.hypixelApiKey)},
        {"menuKey", g_cfg.menuKey},
        {"overlayVisible", g_cfg.overlayVisible},
        {"overlayKey", g_cfg.overlayKey},
        {"overlayHold", g_cfg.overlayHold},
        {"overlayAutoHide", g_cfg.overlayAutoHide},
        {"overlayHideAfter", g_cfg.overlayHideAfter},
        {"tabMode", g_cfg.tabMode},
        {"tabScale", g_cfg.tabScale},
        {"sessionHud", g_cfg.sessionHud},
        {"chatTags", g_cfg.chatTags},
        {"hudScale", g_cfg.hudScale},
        {"gameHud", g_cfg.gameHud},
        {"questsHud", g_cfg.questsHud},
        {"autoGG", g_cfg.autoGG},
        {"ggText", g_cfg.ggText},
        {"autoGL", g_cfg.autoGL},
        {"glText", g_cfg.glText},
        {"autoRequeue", g_cfg.autoRequeue},
        {"requeueOnElimination", g_cfg.requeueOnElimination},
        {"requeueDelay", g_cfg.requeueDelay},
        {"notifications", g_cfg.notifications},
        {"notifyCorner", g_cfg.notifyCorner},
        {"notifySeconds", g_cfg.notifySeconds},
        {"tabKeyUnboundFrom", g_cfg.tabKeyUnboundFrom},
        {"notifyX", g_cfg.notifyX},
        {"notifyY", g_cfg.notifyY},
        {"notifyKinds", std::vector<bool>(std::begin(g_cfg.notifyKinds), std::end(g_cfg.notifyKinds))},
        {"logPathOverride", g_cfg.logPathOverride},
        {"urchinKey", SavedKey(g_cfg.urchinKey)},
        {"xadiaKey", SavedKey(g_cfg.xadiaKey)},
        {"watcherKey", SavedKey(g_cfg.watcherKey)},
        {"bordicKey", SavedKey(g_cfg.bordicKey)},
        {"urchinMonthly", g_cfg.urchinMonthly},
        {"xadiaVerifiedOnly", g_cfg.xadiaVerifiedOnly},
        {"bordicWinstreak", g_cfg.bordicWinstreak},
        {"theme", g_cfg.theme},
        {"accent", g_cfg.accent},
        {"colorblind", g_cfg.colorblind},
    };
    auto writeLayouts = [](const std::map<std::string, HudLayout>& m) {
        nlohmann::json o = nlohmann::json::object();
        for (const auto& [k, l] : m)
            o[k] = {{"anchor", l.anchor}, {"x", l.x}, {"y", l.y}, {"scale", l.scale}, {"opacity", l.opacity}};
        return o;
    };
    j["overlayColumns"] = g_cfg.overlayColumns;
    j["tabColumns"] = g_cfg.tabColumns;
    j["skywarsColumns"] = g_cfg.skywarsColumns;
    j["skywarsTabColumns"] = g_cfg.skywarsTabColumns;
    j["duelsColumns"] = g_cfg.duelsColumns;
    j["duelsTabColumns"] = g_cfg.duelsTabColumns;
    j["overlaySort"] = g_cfg.overlaySort;
    j["compactRows"] = g_cfg.compactRows;
    j["lobbySummary"] = g_cfg.lobbySummary;
    j["inviteStats"] = g_cfg.inviteStats;
    j["inviteMinFkdr"] = g_cfg.inviteMinFkdr;
    j["inviteMinStars"] = g_cfg.inviteMinStars;
    j["fkdrSteps"] = std::vector<float>(std::begin(g_cfg.fkdrSteps), std::end(g_cfg.fkdrSteps));
    j["starSteps"] = std::vector<float>(std::begin(g_cfg.starSteps), std::end(g_cfg.starSteps));
    j["kdrSteps"] = std::vector<float>(std::begin(g_cfg.kdrSteps), std::end(g_cfg.kdrSteps));
    j["skyStarSteps"] = std::vector<float>(std::begin(g_cfg.skyStarSteps), std::end(g_cfg.skyStarSteps));
    j["wlrSteps"] = std::vector<float>(std::begin(g_cfg.wlrSteps), std::end(g_cfg.wlrSteps));
    j["snapHuds"] = g_cfg.snapHuds;
    j["developer"] = g_cfg.developer;
    j["menuScale"] = g_cfg.menuScale;
    j["reduceMotion"] = g_cfg.reduceMotion;
    j["hudLayouts"] = writeLayouts(g_cfg.hudLayouts);
    nlohmann::json profiles = nlohmann::json::array();
    for (const auto& p : g_cfg.layoutProfiles)
        profiles.push_back({{"name", p.name}, {"layouts", writeLayouts(p.layouts)}, {"visible", p.visible}});
    j["layoutProfiles"] = profiles;
    nlohmann::json colors = nlohmann::json::object();
    for (const auto& [k, v] : g_cfg.themeColors) colors[k] = v;
    j["themeColors"] = colors;
    if (!paths::WriteAtomic(ConfigPath(), j.dump(2))) GLOG("couldn't save config.json");
}

}  // namespace goose
