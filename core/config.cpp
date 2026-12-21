#include "config.h"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <vector>
#include <nlohmann/json.hpp>

#include "util/log.h"
#include "util/paths.h"

namespace goose {

namespace {
Config g_cfg;

// Bump when a setting is renamed, moved or changes meaning, and add a step to Migrate.
constexpr int kConfigVersion = 1;

// Brings a config written by an older Gooseify up to kConfigVersion, one step at a time.
void Migrate(nlohmann::json& j) {
    const int from = j.value("version", 0);
    if (from > kConfigVersion) {
        GLOG("config.json is from a newer Gooseify (version %d); reading what this one knows", from);
        return;
    }
    if (from < 1) {
        // Before versioning: "tabStats" (on/off) became "tabMode" (0 game's own, 2 Gooseify's).
        if (!j.contains("tabMode") && j.contains("tabStats")) j["tabMode"] = j.value("tabStats", true) ? 2 : 0;
        j.erase("tabStats");
    }
    if (from != kConfigVersion) GLOG("config.json migrated from version %d to %d", from, kConfigVersion);
    j["version"] = kConfigVersion;
}
std::filesystem::path ConfigPath() { return paths::DataDir() / L"config.json"; }
}  // namespace

Config& Cfg() { return g_cfg; }

void LoadConfig() {
    std::ifstream in(ConfigPath());
    if (!in) return;
    try {
        auto j = nlohmann::json::parse(in);
        if (!j.is_object()) throw std::runtime_error("not an object");
        Migrate(j);
        g_cfg.hypixelApiKey = j.value("hypixelApiKey", "");
        g_cfg.menuKey = j.value("menuKey", g_cfg.menuKey);
        g_cfg.overlayVisible = j.value("overlayVisible", g_cfg.overlayVisible);
        g_cfg.tabMode = std::clamp(j.value("tabMode", g_cfg.tabMode), 0, 2);
        g_cfg.tabScale = std::clamp(j.value("tabScale", g_cfg.tabScale), 0.6f, 2.0f);
        g_cfg.sessionHud = j.value("sessionHud", g_cfg.sessionHud);
        g_cfg.chatTags = j.value("chatTags", g_cfg.chatTags);
        g_cfg.hudScale = std::clamp(j.value("hudScale", g_cfg.hudScale), 0.5f, 1.6f);
        g_cfg.gameHud = j.value("gameHud", g_cfg.gameHud);
        g_cfg.questsHud = j.value("questsHud", g_cfg.questsHud);
        g_cfg.autoGG = j.value("autoGG", g_cfg.autoGG);
        g_cfg.ggText = j.value("ggText", g_cfg.ggText).substr(0, 100);
        g_cfg.autoGL = j.value("autoGL", g_cfg.autoGL);
        g_cfg.glText = j.value("glText", g_cfg.glText).substr(0, 100);
        g_cfg.autoRequeue = j.value("autoRequeue", g_cfg.autoRequeue);
        g_cfg.requeueOnElimination = j.value("requeueOnElimination", g_cfg.requeueOnElimination);
        g_cfg.requeueDelay = std::clamp(j.value("requeueDelay", g_cfg.requeueDelay), 1.0f, 15.0f);
        g_cfg.notifications = j.value("notifications", g_cfg.notifications);
        g_cfg.notifyCorner = std::clamp(j.value("notifyCorner", g_cfg.notifyCorner), 0, 3);
        g_cfg.tabKeyUnboundFrom = j.value("tabKeyUnboundFrom", 0);
        g_cfg.notifyX = j.value("notifyX", -1.0f);
        g_cfg.notifyY = j.value("notifyY", -1.0f);
        if (g_cfg.notifyX < 0 || g_cfg.notifyX > 1 || g_cfg.notifyY < 0 || g_cfg.notifyY > 1) g_cfg.notifyX = g_cfg.notifyY = -1;
        g_cfg.notifySeconds = std::clamp(j.value("notifySeconds", g_cfg.notifySeconds), 1.0f, 30.0f);
        if (auto k = j.find("notifyKinds"); k != j.end() && k->is_array())
            for (size_t i = 0; i < k->size() && i < std::size(g_cfg.notifyKinds); ++i)
                if ((*k)[i].is_boolean()) g_cfg.notifyKinds[i] = (*k)[i].get<bool>();
        g_cfg.logPathOverride = j.value("logPathOverride", "");
        g_cfg.urchinKey = j.value("urchinKey", "");
        g_cfg.xadiaKey = j.value("xadiaKey", "");
        g_cfg.watcherKey = j.value("watcherKey", "");
        g_cfg.bordicKey = j.value("bordicKey", "");
        g_cfg.urchinMonthly = j.value("urchinMonthly", g_cfg.urchinMonthly);
        g_cfg.xadiaVerifiedOnly = j.value("xadiaVerifiedOnly", g_cfg.xadiaVerifiedOnly);
        g_cfg.bordicWinstreak = j.value("bordicWinstreak", g_cfg.bordicWinstreak);
        auto readList = [&](const char* key, std::vector<std::string>& out) {
            auto it = j.find(key);
            if (it == j.end() || !it->is_array()) return;
            out.clear();
            for (const auto& v : *it)
                if (v.is_string() && out.size() < 20) out.push_back(v.get<std::string>());
        };
        readList("overlayColumns", g_cfg.overlayColumns);
        readList("tabColumns", g_cfg.tabColumns);
        g_cfg.overlaySort = std::clamp(j.value("overlaySort", 0), 0, 3);
        g_cfg.compactRows = j.value("compactRows", false);
        auto readSteps = [&](const char* key, float (&out)[4]) {
            auto it = j.find(key);
            if (it == j.end() || !it->is_array() || it->size() != 4) return;
            for (int i = 0; i < 4; ++i)
                if ((*it)[i].is_number()) out[i] = std::clamp((*it)[i].get<float>(), 0.f, 100000.f);
            std::sort(std::begin(out), std::end(out));
        };
        readSteps("fkdrSteps", g_cfg.fkdrSteps);
        readSteps("starSteps", g_cfg.starSteps);
        g_cfg.snapHuds = j.value("snapHuds", true);
        g_cfg.developer = j.value("developer", false);
        g_cfg.menuScale = std::clamp(j.value("menuScale", 1.0f), 0.75f, 1.5f);
        g_cfg.reduceMotion = j.value("reduceMotion", false);
        auto readLayouts = [](const nlohmann::json& o) {
            std::map<std::string, HudLayout> out;
            if (!o.is_object()) return out;
            for (auto it = o.begin(); it != o.end(); ++it) {
                const auto& v = it.value();
                if (!v.is_object()) continue;
                HudLayout l;
                l.anchor = std::clamp(v.value("anchor", 0), 0, 3);
                l.x = std::clamp(v.value("x", 12.f), -4000.f, 4000.f);
                l.y = std::clamp(v.value("y", 12.f), -4000.f, 4000.f);
                l.scale = std::clamp(v.value("scale", 1.f), 0.5f, 2.f);
                l.opacity = std::clamp(v.value("opacity", 1.f), 0.2f, 1.f);
                out[it.key()] = l;
            }
            return out;
        };
        g_cfg.hudLayouts = readLayouts(j.value("hudLayouts", nlohmann::json::object()));
        g_cfg.layoutProfiles.clear();
        if (auto p = j.find("layoutProfiles"); p != j.end() && p->is_array())
            for (const auto& e : *p) {
                if (!e.is_object() || !e.contains("name")) continue;
                LayoutProfile lp;
                lp.name = e.value("name", "").substr(0, 40);
                lp.layouts = readLayouts(e.value("layouts", nlohmann::json::object()));
                if (auto vis = e.find("visible"); vis != e.end() && vis->is_object())
                    for (auto it = vis->begin(); it != vis->end(); ++it)
                        if (it.value().is_boolean()) lp.visible[it.key()] = it.value().get<bool>();
                if (!lp.name.empty()) g_cfg.layoutProfiles.push_back(std::move(lp));
            }
        g_cfg.theme = j.value("theme", g_cfg.theme);
        g_cfg.accent = j.value("accent", 0u) & 0xFFFFFF;
        g_cfg.colorblind = j.value("colorblind", false);
        g_cfg.themeColors.clear();
        if (auto c = j.find("themeColors"); c != j.end() && c->is_object())
            for (auto it = c->begin(); it != c->end(); ++it)
                if (it.value().is_string()) g_cfg.themeColors.emplace_back(it.key(), it.value().get<std::string>());
    } catch (const std::exception& e) {
        GLOG("config.json is invalid, using defaults: %s", e.what());
    }
}

void SaveConfig() {
    nlohmann::json j = {
        {"version", kConfigVersion},
        {"hypixelApiKey", g_cfg.hypixelApiKey},
        {"menuKey", g_cfg.menuKey},
        {"overlayVisible", g_cfg.overlayVisible},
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
        {"urchinKey", g_cfg.urchinKey},
        {"xadiaKey", g_cfg.xadiaKey},
        {"watcherKey", g_cfg.watcherKey},
        {"bordicKey", g_cfg.bordicKey},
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
    j["overlaySort"] = g_cfg.overlaySort;
    j["compactRows"] = g_cfg.compactRows;
    j["fkdrSteps"] = std::vector<float>(std::begin(g_cfg.fkdrSteps), std::end(g_cfg.fkdrSteps));
    j["starSteps"] = std::vector<float>(std::begin(g_cfg.starSteps), std::end(g_cfg.starSteps));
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
