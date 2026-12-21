#include "ui/search.h"

#include <cctype>
#include <sstream>

namespace goose::ui::search {

namespace {
std::string Normal(const std::string& s) {
    std::string out;
    for (char c : s) out += (char)std::tolower((unsigned char)c);
    static const char* const kSpelling[][2] = {{"colour", "color"}, {"grey", "gray"}, {"centre", "center"}};
    for (const auto& [from, to] : kSpelling)
        for (size_t at; (at = out.find(from)) != std::string::npos;) out.replace(at, std::string(from).size(), to);
    return out;
}

// What someone might type, and the word the menu uses. Typing the start of one is enough.
const char* const kOther[][2] = {
    {"scale", "size"},       {"zoom", "size"},          {"transparency", "opacity"}, {"alpha", "opacity"},
    {"hotkey", "key"},       {"keybind", "key"},        {"shortcut", "key"},         {"tablist", "tab list"},
    {"toast", "notif"},      {"popup", "notif"},        {"blacklist", "tag"},        {"cheater", "tag"},
    {"sniper", "tag"},       {"skin", "theme"},         {"background", "opacity"},   {"animation", "motion"},
    {"position", "layout"},  {"move", "layout"},        {"timer", "generator"},      {"token", "key"},
    {"winstreak", "ws"},     {"lookup", "look"},        {"language", "english"},     {"friend", "note"},
    {"uninject", "unload"},  {"eject", "unload"},       {"version", "gooseify"},
};
}  // namespace

bool Matches(const std::string& query, const std::string& text) {
    const std::string in = Normal(text);
    std::istringstream words(Normal(query));
    for (std::string word; words >> word;) {
        bool found = in.find(word) != std::string::npos;
        for (const auto& [typed, used] : kOther)
            if (!found && word.size() >= 4 && std::string(typed).rfind(word, 0) == 0) found = in.find(used) != std::string::npos;
        if (!found) return false;
    }
    return true;
}

}  // namespace goose::ui::search
