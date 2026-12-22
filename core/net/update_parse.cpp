#include <array>
#include <climits>
#include <nlohmann/json.hpp>
#include <optional>
#include <regex>

#include "net/updates.h"

namespace goose::updates {

namespace {
// Major, minor, patch, beta number (a full release beats every beta of it), commits since.
using Version = std::array<int, 5>;

std::optional<Version> Parse(const std::string& s) {
    static const std::regex re(R"(v?(\d{1,6})\.(\d{1,6})\.(\d{1,6})(?:-beta\.(\d{1,6}))?(?:-(\d{1,6})-g[0-9a-f]+)?(?:-dirty)?)");
    std::smatch m;
    if (!std::regex_match(s, m, re)) return {};
    auto num = [&](int i, int none) { return m[i].matched ? std::stoi(m[i].str()) : none; };
    return Version{num(1, 0), num(2, 0), num(3, 0), num(4, INT_MAX), num(5, 0)};
}
}  // namespace

std::string Newer(const std::string& ours, const std::string& releasesJson) {
    const auto mine = Parse(ours);
    const auto j = nlohmann::json::parse(releasesJson, nullptr, false);
    if (!mine || !j.is_array()) return {};
    Version best = *mine;
    std::string tag;
    for (const auto& r : j) {
        if (!r.is_object() || !r.contains("tag_name") || !r["tag_name"].is_string()) continue;
        auto flag = [&](const char* key) { return r.contains(key) && r[key].is_boolean() && r[key].get<bool>(); };
        const auto theirs = Parse(r["tag_name"].get<std::string>());
        if (!theirs || flag("draft")) continue;
        const bool beta = flag("prerelease") || (*theirs)[3] != INT_MAX;
        if (beta && (*mine)[3] == INT_MAX) continue;
        if (*theirs > best) {
            best = *theirs;
            tag = r["tag_name"].get<std::string>();
        }
    }
    return tag;
}

}  // namespace goose::updates
