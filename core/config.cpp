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
        g_cfg.tabMode = j.contains("tabMode") ? j.value("tabMode", 2) : (j.value("tabStats", true) ? 2 : 0);
        g_cfg.tabScale = j.value("tabScale", g_cfg.tabScale);
        g_cfg.sessionHud = j.value("sessionHud", g_cfg.sessionHud);
        g_cfg.chatTags = j.value("chatTags", g_cfg.chatTags);
        g_cfg.logPathOverride = j.value("logPathOverride", "");
        g_cfg.urchinKey = j.value("urchinKey", "");
        g_cfg.xadiaKey = j.value("xadiaKey", "");
        g_cfg.watcherKey = j.value("watcherKey", "");
        g_cfg.bordicKey = j.value("bordicKey", "");
        g_cfg.urchinMonthly = j.value("urchinMonthly", g_cfg.urchinMonthly);
        g_cfg.xadiaVerifiedOnly = j.value("xadiaVerifiedOnly", g_cfg.xadiaVerifiedOnly);
        g_cfg.bordicWinstreak = j.value("bordicWinstreak", g_cfg.bordicWinstreak);
    } catch (const std::exception& e) {
        GLOG("config.json is invalid, using defaults: %s", e.what());
    }
}

void SaveConfig() {
    nlohmann::json j = {
        {"hypixelApiKey", g_cfg.hypixelApiKey},
        {"menuKey", g_cfg.menuKey},
        {"overlayVisible", g_cfg.overlayVisible},
        {"tabMode", g_cfg.tabMode},
        {"tabScale", g_cfg.tabScale},
        {"sessionHud", g_cfg.sessionHud},
        {"chatTags", g_cfg.chatTags},
        {"logPathOverride", g_cfg.logPathOverride},
        {"urchinKey", g_cfg.urchinKey},
        {"xadiaKey", g_cfg.xadiaKey},
        {"watcherKey", g_cfg.watcherKey},
        {"bordicKey", g_cfg.bordicKey},
        {"urchinMonthly", g_cfg.urchinMonthly},
        {"xadiaVerifiedOnly", g_cfg.xadiaVerifiedOnly},
        {"bordicWinstreak", g_cfg.bordicWinstreak},
    };
    std::ofstream(ConfigPath()) << j.dump(2);
}

}  // namespace goose
