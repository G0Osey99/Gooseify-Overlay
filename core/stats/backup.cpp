#include "stats/backup.h"

#include <algorithm>
#include <ctime>
#include <filesystem>
#include <nlohmann/json.hpp>

#include "core.h"
#include "stats/encounters.h"
#include "stats/notes.h"
#include "util/files.h"
#include "util/log.h"
#include "util/paths.h"

namespace goose::backup {

namespace fs = std::filesystem;
using nlohmann::json;

namespace {
constexpr size_t kMostShown = 10;
constexpr const char* kPrefix = "Gooseify-backup-";

fs::path Folder() {
    const fs::path dir = paths::DataDir() / L"backups";
    std::error_code ec;
    fs::create_directories(dir, ec);
    return dir;
}
}  // namespace

std::string Export() {
    const std::time_t now = std::time(nullptr);
    std::tm local{};
    localtime_s(&local, &now);
    char stamp[32];
    std::strftime(stamp, sizeof stamp, "%Y-%m-%d-%H%M%S", &local);
    const std::string name = kPrefix + std::string(stamp) + ".json";
    const json all = {{"gooseifyBackup", 1}, {"savedAt", (long long)now}, {"notes", json::parse(notes::Export())}, {"encounters", json::parse(encounters::Export())}};
    if (!paths::WriteAtomic(Folder() / name, all.dump(1, ' ', false, json::error_handler_t::replace))) return {};
    GLOG("backup: saved %s", name.c_str());
    return name;
}

std::vector<std::string> List() {
    std::vector<std::pair<fs::file_time_type, std::string>> found;
    std::error_code ec;
    for (const auto& f : fs::directory_iterator(Folder(), ec)) {
        if (f.path().extension() != ".json") continue;
        std::error_code timeError;
        const auto at = fs::last_write_time(f.path(), timeError);
        const auto name = f.path().filename().u8string();  // string() throws on names outside the code page
        if (!timeError) found.emplace_back(at, std::string(name.begin(), name.end()));
    }
    std::sort(found.rbegin(), found.rend());
    std::vector<std::string> out;
    for (const auto& [at, name] : found)
        if (out.size() < kMostShown) out.push_back(name);
    return out;
}

std::string Import(const std::string& file) {
    std::string text;
    if (files::ReadAll(Folder() / fs::path(std::u8string(file.begin(), file.end())), text, 500) != files::Read::Ok) return "Couldn't read " + file;
    const json all = json::parse(text, nullptr, false);
    if (!all.is_object() || !all.contains("gooseifyBackup") || !all.contains("notes") || !all.contains("encounters")) return file + " isn't a Gooseify backup";
    auto dump = [&](const char* key) { return all[key].dump(-1, ' ', false, json::error_handler_t::replace); };
    const int noted = notes::Import(dump("notes")), met = encounters::Import(dump("encounters"));
    if (noted < 0 || met < 0) return file + " is damaged. What could be read was added";
    GLOG("backup: added %d notes and %d encounters from %s", noted, met, file.c_str());
    if (!noted && !met) return "Nothing new in it";
    return "Added or updated " + std::to_string(noted) + (noted == 1 ? " note and " : " notes and ") + std::to_string(met) + (met == 1 ? " player" : " players");
}

void OpenFolder() { OpenPage(Folder().wstring().c_str()); }

}  // namespace goose::backup
