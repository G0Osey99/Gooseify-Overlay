#include "config.h"

#include <fstream>
#include <nlohmann/json.hpp>

#include "util/log.h"
#include "util/paths.h"

namespace goose {

namespace {
Config g_cfg;
std::filesystem::path ConfigPath() { return paths::DataDir() / L"config.json"; }
}  // namespace

Config& Cfg() { return g_cfg; }

void LoadConfig() {
    std::ifstream in(ConfigPath());
    if (!in) return;
    try {
        auto j = nlohmann::json::parse(in);
        g_cfg.hypixelApiKey = j.value("hypixelApiKey", "");
        g_cfg.menuKey = j.value("menuKey", g_cfg.menuKey);
        g_cfg.overlayVisible = j.value("overlayVisible", g_cfg.overlayVisible);
        g_cfg.tabStats = j.value("tabStats", g_cfg.tabStats);
        g_cfg.sessionHud = j.value("sessionHud", g_cfg.sessionHud);
        g_cfg.chatTags = j.value("chatTags", g_cfg.chatTags);
        g_cfg.logPathOverride = j.value("logPathOverride", "");
    } catch (const std::exception& e) {
        GLOG("config.json is invalid, using defaults: %s", e.what());
    }
}

void SaveConfig() {
    nlohmann::json j = {
        {"hypixelApiKey", g_cfg.hypixelApiKey},
        {"menuKey", g_cfg.menuKey},
        {"overlayVisible", g_cfg.overlayVisible},
        {"tabStats", g_cfg.tabStats},
        {"sessionHud", g_cfg.sessionHud},
        {"chatTags", g_cfg.chatTags},
        {"logPathOverride", g_cfg.logPathOverride},
    };
    std::ofstream(ConfigPath()) << j.dump(2);
}

}  // namespace goose
