#include <regex>
#include <sstream>
#include <vector>

#include "util/report.h"

namespace goose::report {

namespace {
constexpr size_t kMostLines = 80;

std::vector<std::string> Lines(const std::string& text) {
    std::vector<std::string> out;
    std::istringstream in(text);
    for (std::string l; std::getline(in, l);) {
        if (!l.empty() && l.back() == '\r') l.pop_back();
        out.push_back(l);
    }
    return out;
}

bool Starts(const std::string& s, const char* with) { return s.rfind(with, 0) == 0; }

// The line without its "[12:34:56] ".
std::string Said(const std::string& line) {
    const bool stamped = line.size() >= 11 && line[0] == '[' && line[3] == ':' && line[6] == ':' && line[9] == ']' && line[10] == ' ';
    return stamped ? line.substr(11) : line;
}

bool Loaded(const std::string& said) { return Starts(said, "---- Gooseify ") && said.find(" loaded ----") != std::string::npos; }

bool Useful(const std::string& said) {
    for (const char* s : {"---- Gooseify", "FATAL:", "Native error", "error in ", "  (previous error", "couldn't ", "game layer:", "  missing ",
                          "jvm probe:", "no JavaVM", "render hook", "a frame is still", "ImGui ready", "the game made a new window", "config.json",
                          "can't open a game screen", "hypixel: key refused", "chat source:"})
        if (Starts(said, s)) return true;
    return false;
}

std::string Join(const std::vector<std::string>& lines) {
    std::string out;
    for (const auto& l : lines) out += l + "\n";
    return out;
}
}  // namespace

std::string FromLog(const std::string& log) {
    const auto lines = Lines(log);
    size_t from = 0, seen = 0;
    for (size_t i = lines.size(); i-- > 0;)
        if (Loaded(Said(lines[i])) && ++seen == 2) {
            from = i;
            break;
        }
    std::vector<std::string> out;
    bool stack = false;  // under a FATAL line, its frames
    for (size_t i = from; i < lines.size(); ++i) {
        const std::string said = Said(lines[i]);
        const bool frame = stack && Starts(lines[i], "    ");
        if (!frame) stack = Starts(said, "FATAL:");
        if (frame || Useful(said)) out.push_back(lines[i].substr(0, 600));
    }
    if (out.size() > kMostLines) out.erase(out.begin(), out.end() - kMostLines);
    return Join(out);
}

std::string FromJava(const std::string& hsErr) {
    std::vector<std::string> out;
    bool top = true, stack = false;
    for (const auto& l : Lines(hsErr)) {
        if (top && !Starts(l, "#")) top = false;
        if (Starts(l, "Native frames:")) stack = true;
        else if (stack && l.empty()) break;
        if ((top || stack) && l != "#") out.push_back(l.substr(0, 300));
        if (out.size() >= kMostLines) break;
    }
    return Join(out);
}

std::string Redact(const std::string& text) {
    static const std::regex user(R"(([A-Za-z]:[\\/]+(?:Users|Documents and Settings)[\\/]+)[^\\/\r\n"]+)", std::regex::icase);
    static const std::regex id(R"([0-9a-fA-F]{8}-(?:[0-9a-fA-F]{4}-){3}[0-9a-fA-F]{12}|\b[0-9a-fA-F]{32,}\b|\bdpapi:\S+)");
    return std::regex_replace(std::regex_replace(text, user, "$1..."), id, "(removed)");
}

std::string GameFolder(const std::string& log) {
    std::string found;
    for (const auto& l : Lines(log))
        if (const std::string said = Said(l); Starts(said, "game folder: ")) found = said.substr(13);
    return found;
}

std::string Build(const std::string& version, const std::string& log, const std::string& hsErr) {
    const std::string ours = FromLog(log), java = FromJava(hsErr);
    std::string out = "**What happened** (please fill in):\n\n**Gooseify** " + version + "\n\n";
    out += "**gooseify.log**\n```\n" + (ours.empty() ? "nothing in it\n" : ours) + "```\n";
    if (!java.empty()) out += "\n**Java's crash report**\n```\n" + java + "```\n";
    return Redact(out);
}

}  // namespace goose::report
