#include "settings.h"

#include <algorithm>
#include <nlohmann/json.hpp>
#include <string>

#include "util/files.h"
#include "util/paths.h"

namespace launcher {

static std::filesystem::path File() { return goose::paths::DataDir() / L"launcher.json"; }

Settings LoadSettings() {
    Settings s;
    std::string text;
    if (goose::files::ReadAll(File(), text, 500) != goose::files::Read::Ok) return s;
    const auto j = nlohmann::json::parse(text, nullptr, false);
    if (!j.is_object()) return s;
    auto flag = [&](const char* key, bool& v) { if (j.contains(key) && j[key].is_boolean()) v = j[key].get<bool>(); };
    flag("autoInject", s.autoInject);
    flag("keepRunning", s.keepRunning);
    flag("updateCheck", s.updateCheck);
    if (j.contains("autoDelay") && j["autoDelay"].is_number()) s.autoDelay = std::clamp(j["autoDelay"].get<float>(), 0.f, 60.f);
    return s;
}

bool SaveSettings(const Settings& s) {
    return goose::paths::WriteAtomic(File(), nlohmann::json{{"autoInject", s.autoInject}, {"autoDelay", s.autoDelay}, {"keepRunning", s.keepRunning},
                                                            {"updateCheck", s.updateCheck}}.dump(2));
}

}  // namespace launcher
