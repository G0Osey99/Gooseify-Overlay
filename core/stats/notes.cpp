#include "stats/notes.h"

#include <algorithm>
#include <cctype>
#include <ctime>
#include <mutex>
#include <nlohmann/json.hpp>

#include <windows.h>

#include "util/files.h"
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

struct Change {
    enum { Put, Remove, Learn, Restore } what = Put;  // Learn: which account, or that it's a nick. Restore: Put, unless there's a newer one
    std::string name, uuid;                           // whose note
    Note note;                                        // what it becomes
};
// Changes not saved yet, because the file couldn't be read or written. notes.json isn't touched until
// they can be added to what's in it.
std::vector<Change> g_unsaved;  // guarded by g_mu
ULONGLONG g_triedAt = 0;
unsigned g_saves = 0;   // times everything was saved at once
bool g_failed = false;  // the last try didn't work

std::vector<Note>::iterator Match(const std::string& name, const std::string& uuid, bool nicked = false) {  // g_mu held
    if (!uuid.empty()) {
        const auto it = std::find_if(g_notes.begin(), g_notes.end(), [&](const Note& n) { return n.uuid == uuid; });
        if (it != g_notes.end()) return it;
    }
    const std::string key = Lower(name);
    if (uuid.empty()) {  // the note without an account first: another of that name may be someone else's
        const auto it = std::find_if(g_notes.begin(), g_notes.end(), [&](const Note& n) { return n.uuid.empty() && n.nick == nicked && Lower(n.name) == key; });
        if (it != g_notes.end()) return it;
    }
    return std::find_if(g_notes.begin(), g_notes.end(), [&](const Note& n) {
        if (Lower(n.name) != key) return false;
        return !uuid.empty() ? n.uuid.empty() && !n.nick : nicked ? n.uuid.empty() : true;
    });
}

void Apply(const Change& c) {  // g_mu held
    const auto it = Match(c.name, c.uuid, c.note.nick);
    const bool found = it != g_notes.end();
    if (c.what == Change::Learn) {
        if (!found || it->uuid != c.uuid) return;
        it->name = c.note.name;
        it->uuid = c.note.uuid;
        it->nick = c.note.nick;
        return;
    }
    if (c.what == Change::Restore && found && it->at >= c.note.at) return;
    Note note = c.note;
    if (found) {
        if (note.uuid.empty()) note.uuid = it->uuid, note.nick |= it->nick;
        g_notes.erase(it);
    }
    if (c.what != Change::Remove) g_notes.push_back(std::move(note));
}

// notes.json's notes, or nothing if it isn't a list.
std::optional<std::vector<Note>> Parse(const std::string& text) {
    const auto arr = nlohmann::json::parse(text, nullptr, false);
    if (!arr.is_array()) return std::nullopt;
    std::vector<Note> out;
    for (const auto& j : arr) {
        if (!j.is_object()) continue;
        auto str = [&](const char* k) { return j.contains(k) && j[k].is_string() ? j[k].get<std::string>() : std::string(); };
        Note n{str("name"), str("uuid"), Mark::None, str("text"), 0};
        const std::string mark = str("mark");
        n.mark = mark == "avoid" ? Mark::Avoid : mark == "good" ? Mark::Good : Mark::None;
        if (j.contains("at") && j["at"].is_number()) n.at = j["at"].get<long long>();
        n.nick = j.contains("nick") && j["nick"].is_boolean() && j["nick"].get<bool>();
        if (!n.name.empty() && (n.mark != Mark::None || !n.text.empty())) out.push_back(std::move(n));
    }
    return out;
}

std::string ToText(const std::vector<Note>& notes) {
    nlohmann::json arr = nlohmann::json::array();
    for (const Note& n : notes) {
        arr.push_back({{"name", n.name}, {"uuid", n.uuid}, {"mark", Id(n.mark)}, {"text", n.text}, {"at", n.at}});
        if (n.nick) arr.back()["nick"] = true;
    }
    // Text that isn't valid UTF-8 is repaired rather than thrown about.
    return arr.dump(2, ' ', false, nlohmann::json::error_handler_t::replace);
}

// Adds the unsaved changes to what's in notes.json now, which another game may have changed. Notes
// change rarely and there are few of them, so this is done straight away. g_mu held.
void Save() {
    g_triedAt = GetTickCount64();
    g_failed = true;
    const files::Lock lock;
    std::string text;
    const auto read = files::ReadAll(File(), text);
    if (read == files::Read::Busy) return;
    if (read == files::Read::Ok) {
        if (auto saved = Parse(text)) {
            g_notes = std::move(*saved);
            for (const Change& c : g_unsaved) Apply(c);
        } else {
            files::SetAside(File());
        }
    }
    if (paths::WriteAtomic(File(), ToText(g_notes))) g_unsaved.clear(), g_failed = false, ++g_saves;
    else GLOG("couldn't save notes.json; trying again later");
}

void Do(Change c) {  // g_mu held
    Apply(c);
    g_unsaved.push_back(std::move(c));
    Save();
}
}  // namespace

void Load() {
    std::string text;
    if (files::ReadAll(File(), text, 2000) != files::Read::Ok) return;
    auto saved = Parse(text);
    if (!saved) {
        files::SetAside(File());  // typed by hand, so it's kept for the user to mend
        return;
    }
    std::lock_guard lock(g_mu);
    g_notes = std::move(*saved);
    GLOG("notes: %zu players", g_notes.size());
}

void SaveLearned() {
    auto due = [] { return !g_unsaved.empty() && (!g_failed || GetTickCount64() - g_triedAt > 5000); };
    {
        std::lock_guard lock(g_mu);
        if (!due()) return;
    }
    size_t changes = 0;
    unsigned saves = 0;
    bool written = false;
    {
        const files::Lock files;
        std::string text;
        const auto read = files::ReadAll(File(), text);
        {
            // The game's thread takes these two the other way round when you save a note: never wait for it here.
            std::unique_lock lock(g_mu, std::try_to_lock);
            if (!lock || !due()) return;
            g_triedAt = GetTickCount64();
            if (read == files::Read::Busy) {
                g_failed = true;
                return;
            }
            if (read == files::Read::Ok) {
                if (auto saved = Parse(text)) {
                    g_notes = std::move(*saved);
                    for (const Change& c : g_unsaved) Apply(c);
                } else {
                    files::SetAside(File());
                }
            }
            changes = g_unsaved.size();
            saves = g_saves;
            text = ToText(g_notes);
        }
        written = paths::WriteAtomic(File(), text);
    }
    std::lock_guard lock(g_mu);
    if (g_saves != saves) return;  // a note was saved since, and these with it
    g_failed = !written;
    if (written) g_unsaved.erase(g_unsaved.begin(), g_unsaved.begin() + (std::ptrdiff_t)changes);
    else GLOG("couldn't save notes.json; trying again later");
}

void Flush() {
    std::lock_guard lock(g_mu);
    if (!g_unsaved.empty()) Save();
}

std::optional<Note> Find(const std::string& name, const std::string& uuid, bool nicked) {
    std::lock_guard lock(g_mu);
    const auto it = Match(name, uuid, nicked);
    if (it == g_notes.end()) return std::nullopt;
    // Now looked up, or renamed since: remember which account this is, or that it isn't one.
    if (!uuid.empty() ? it->uuid != uuid || Lower(it->name) != Lower(name) : nicked && !it->nick) {
        Note now = *it;
        now.uuid = uuid;
        now.name = name;
        now.nick = nicked;
        const Change learned{Change::Learn, it->name, it->uuid, now};
        Apply(learned);
        g_unsaved.push_back(learned);  // for SaveLearned: this runs while a frame is drawn
        return now;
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
    Do({Change::Put, note.name, note.uuid, note});
}

void Remove(const Note& note) {
    std::lock_guard lock(g_mu);
    if (Match(note.name, note.uuid, note.nick) != g_notes.end()) Do({Change::Remove, note.name, note.uuid, note});
}

std::string Export() {
    std::lock_guard lock(g_mu);
    return ToText(g_notes);
}

int Import(const std::string& json) {
    const auto notes = Parse(json);
    if (!notes) return -1;
    std::lock_guard lock(g_mu);
    int taken = 0;
    for (const Note& n : *notes) {
        if (const auto it = Match(n.name, n.uuid, n.nick); it != g_notes.end() && it->at >= n.at) continue;
        const Change c{Change::Restore, n.name, n.uuid, n};  // compared again with what another game has saved
        Apply(c);
        g_unsaved.push_back(c);
        ++taken;
    }
    if (taken) Save();
    return taken;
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

bool Unsaved() {
    std::lock_guard lock(g_mu);
    return g_failed && !g_unsaved.empty();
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
    if (const auto n = Find(s.name, s.state == stats::State::Ok ? s.uuid : std::string(), s.state == stats::State::Nicked)) s.tags.insert(s.tags.begin(), AsTag(*n));
}

const stats::Tag* OwnTag(const stats::PlayerStats& s) {
    return !s.tags.empty() && s.tags.front().source == kSource ? &s.tags.front() : nullptr;
}

}  // namespace goose::notes
