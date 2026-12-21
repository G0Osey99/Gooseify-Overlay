#include "stats/notes.h"

#include <algorithm>
#include <cctype>
#include <ctime>
#include <fstream>
#include <mutex>
#include <nlohmann/json.hpp>

#include "util/log.h"
#include "util/paths.h"

namespace goose::notes {

namespace {
std::mutex g_mu;
std::vector<Note> g_notes;  // guarded by g_mu

std::string Lower(std::string s) {
    for (auto& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

std::filesystem::path File() { return paths::DataDir() / L"notes.json"; }

const char* Id(Mark m) { return m == Mark::Avoid ? "avoid" : m == Mark::Good ? "good" : ""; }

// g_mu held. Notes change rarely and there are few of them, so they're written straight away.
void Save() {
    nlohmann::json arr = nlohmann::json::array();
    for (const Note& n : g_notes)
        arr.push_back({{"name", n.name}, {"uuid", n.uuid}, {"mark", Id(n.mark)}, {"text", n.text}, {"at", n.at}});
    // Text that isn't valid UTF-8 is repaired rather than thrown about.
    if (!paths::WriteAtomic(File(), arr.dump(2, ' ', false, nlohmann::json::error_handler_t::replace)))
        GLOG("couldn't save notes.json");
}

std::vector<Note>::iterator Match(const std::string& name, const std::string& uuid) {  // g_mu held
    if (!uuid.empty()) {
        const auto it = std::find_if(g_notes.begin(), g_notes.end(), [&](const Note& n) { return n.uuid == uuid; });
        if (it != g_notes.end()) return it;
    }
    const std::string key = Lower(name);
    return std::find_if(g_notes.begin(), g_notes.end(), [&](const Note& n) {
        return (n.uuid.empty() || uuid.empty()) && Lower(n.name) == key;
    });
}
}  // namespace

void Load() {
    std::ifstream in(File());
    if (!in) return;
    const auto arr = nlohmann::json::parse(in, nullptr, false);
    in.close();
    if (!arr.is_array()) {
        // These were typed by hand, so the file is kept for the user to mend.
        const auto kept = paths::DataDir() / (L"notes.damaged-" + std::to_wstring(std::time(nullptr)) + L".json");
        std::error_code ec;
        std::filesystem::rename(File(), kept, ec);
        GLOG("notes.json is unreadable; %s", ec ? "couldn't set it aside" : "set aside as notes.damaged-*.json");
        return;
    }
    std::lock_guard lock(g_mu);
    g_notes.clear();
    for (const auto& j : arr) {
        if (!j.is_object()) continue;
        auto str = [&](const char* k) { return j.contains(k) && j[k].is_string() ? j[k].get<std::string>() : std::string(); };
        Note n{str("name"), str("uuid"), Mark::None, str("text"), 0};
        const std::string mark = str("mark");
        n.mark = mark == "avoid" ? Mark::Avoid : mark == "good" ? Mark::Good : Mark::None;
        if (j.contains("at") && j["at"].is_number()) n.at = j["at"].get<long long>();
        if (!n.name.empty() && (n.mark != Mark::None || !n.text.empty())) g_notes.push_back(std::move(n));
    }
    GLOG("notes: %zu players", g_notes.size());
}

std::optional<Note> Find(const std::string& name, const std::string& uuid) {
    std::lock_guard lock(g_mu);
    const auto it = Match(name, uuid);
    if (it == g_notes.end()) return std::nullopt;
    // Now looked up, or renamed since: remember which account this is.
    if (!uuid.empty() && (it->uuid != uuid || Lower(it->name) != Lower(name))) {
        it->uuid = uuid;
        it->name = name;
        Save();
    }
    return *it;
}

void Set(Note note) {
    if (note.name.empty()) return;
    if (note.mark == Mark::None && note.text.empty()) {
        Remove(note);
        return;
    }
    note.at = (long long)std::time(nullptr);
    std::lock_guard lock(g_mu);
    if (const auto it = Match(note.name, note.uuid); it != g_notes.end()) {
        if (note.uuid.empty()) note.uuid = it->uuid;
        g_notes.erase(it);
    }
    g_notes.push_back(std::move(note));
    Save();
}

void Remove(const Note& note) {
    std::lock_guard lock(g_mu);
    const auto it = Match(note.name, note.uuid);
    if (it == g_notes.end()) return;
    g_notes.erase(it);
    Save();
}

std::vector<Note> All(const std::string& filter) {
    const std::string f = Lower(filter);
    std::vector<Note> out;
    {
        std::lock_guard lock(g_mu);
        for (const Note& n : g_notes)
            if (f.empty() || Lower(n.name).find(f) != std::string::npos || Lower(n.text).find(f) != std::string::npos) out.push_back(n);
    }
    std::stable_sort(out.begin(), out.end(), [](const Note& a, const Note& b) { return a.at > b.at; });
    return out;
}

size_t Count() {
    std::lock_guard lock(g_mu);
    return g_notes.size();
}

stats::Tag AsTag(const Note& n) {
    stats::Tag t;
    t.source = kSource;
    t.shortText = n.mark == Mark::Avoid ? "Avoid" : n.mark == Mark::Good ? "Good" : "Note";
    t.label = n.mark == Mark::Avoid ? "Avoid" : n.mark == Mark::Good ? "Good teammate" : "Your note";
    t.reason = n.text;
    t.color = n.mark == Mark::Avoid ? 0xFF5555 : n.mark == Mark::Good ? 0x55FF55 : 0x55FFFF;
    t.info = n.mark != Mark::Avoid;
    return t;
}

void AddTag(stats::PlayerStats& s) {
    // A nick isn't an account: only its name can match.
    if (const auto n = Find(s.name, s.state == stats::State::Ok ? s.uuid : std::string())) s.tags.insert(s.tags.begin(), AsTag(*n));
}

const stats::Tag* OwnTag(const stats::PlayerStats& s) {
    return !s.tags.empty() && s.tags.front().source == kSource ? &s.tags.front() : nullptr;
}

}  // namespace goose::notes
