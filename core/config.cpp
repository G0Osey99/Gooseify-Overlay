#include "config.h"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <vector>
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
    };
    std::ofstream(ConfigPath()) << j.dump(2);
}

}  // namespace goose
