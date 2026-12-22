#include "stats/encounters.h"
#include "game/parse.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <ctime>
#include <mutex>
#include <nlohmann/json.hpp>
#include <optional>
#include <thread>
#include <unordered_map>

#include "util/crash.h"
#include "util/files.h"
#include "util/log.h"
#include "util/paths.h"
#include "util/threads.h"

namespace goose::encounters {

namespace {
// Someone met once goes after half a year, and there are never more than this many.
constexpr long long kForgetSec = 180LL * 24 * 3600;
constexpr size_t kMost = 10'000;
// Hypixel uses its servers' names again; games don't last this long.
constexpr long long kSameGameSec = 3 * 3600;

std::string Lower(std::string s) {
    for (auto& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

// One name for a server: chat says "mini12A" and "mega3B" where the sidebar says "m12A" and "M3B".
std::string ServerId(const std::string& s) { return chat::ShortServer(s); }

struct Kept : Entry {
    int added = 0;       // games counted since the last save
    int restored = 0;    // a backup's total, and the games counted since: there are at least this many. 0: none
    bool dirty = false;  // changed since the last save
};

// Adds one record of a player to another of the same one.
void Combine(Kept& into, const Kept& e) {
    if (into.restored || e.restored) into.restored = (into.restored ? into.restored : into.games) + (e.restored ? e.restored : e.games);
    into.games += e.games;
    into.added += e.added;
    into.dirty |= e.dirty;
    if (e.first && (!into.first || e.first < into.first)) into.first = e.first;
    if (e.last < into.last) return;
    into.last = e.last;
    into.lastServer = e.lastServer;
    into.mode = e.mode;
}

// Players by account, or by name where the account isn't known.
class Book {
public:
    std::unordered_map<std::string, Kept> byKey;

    Kept* Find(const std::string& name, const std::string& uuid) {
        auto it = byKey.end();
        if (!uuid.empty()) {
            it = byKey.find(uuid);
            if (it == byKey.end()) it = byKey.find("n:" + Lower(name));  // from before their account was known
        } else if (const auto k = keyOf_.find(Lower(name)); k != keyOf_.end()) {
            it = byKey.find(k->second);
        }
        return it == byKey.end() ? nullptr : &it->second;
    }

    // Finds or adds a player, and takes on this name and account.
    Kept& Get(const std::string& name, const std::string& uuid) {
        const std::string lower = Lower(name);
        std::string key = uuid;
        if (uuid.empty()) {
            const auto k = keyOf_.find(lower);
            key = k != keyOf_.end() ? k->second : "n:" + lower;
        } else if (const auto old = byKey.extract("n:" + lower)) {  // from before their account was known
            Kept& e = byKey[uuid];
            Combine(e, old.mapped());
            e.dirty = true;
        }
        Kept& e = byKey[key];
        if (Lower(e.name) != lower)
            if (const auto k = keyOf_.find(Lower(e.name)); k != keyOf_.end() && k->second == key) keyOf_.erase(k);
        e.name = name;
        if (!uuid.empty()) e.uuid = uuid;
        keyOf_[lower] = key;
        return e;
    }

    void Prune(long long now) {
        std::erase_if(byKey, [&](const auto& kv) { return kv.second.games <= 1 && now - kv.second.last > kForgetSec; });
        if (byKey.size() > kMost) {
            std::vector<long long> seen;
            for (const auto& [key, e] : byKey) seen.push_back(e.last);
            std::nth_element(seen.begin(), seen.end() - kMost, seen.end());
            const long long oldest = *(seen.end() - kMost);
            std::erase_if(byKey, [&](const auto& kv) { return kv.second.last < oldest; });
        }
        std::erase_if(keyOf_, [&](const auto& kv) { return !byKey.count(kv.second); });
    }

private:
    std::unordered_map<std::string, std::string> keyOf_;  // lower-case name (Minecraft names ignore case) -> byKey's key
};

std::mutex g_mu;
Book g_book;       // guarded by g_mu, like the next two
bool g_dirty = false;  // changed since the last save
int g_clears = 0;
bool g_cleared = false;  // since the last save: what's in the file goes

// Saving a long history takes a while, and games start on the game thread, so another thread does it.
std::condition_variable g_cv;
std::atomic<bool> g_running{false};
std::thread g_saver;

std::filesystem::path File() { return paths::DataDir() / L"encounters.json"; }

void MarkDirty() {  // g_mu held
    g_dirty = true;
    g_cv.notify_all();
}

// The history in encounters.json, or nothing if it isn't one.
std::optional<Book> Parse(const std::string& text) {
    const auto arr = nlohmann::json::parse(text, nullptr, false);
    if (!arr.is_array()) return std::nullopt;
    Book book;
    for (const auto& j : arr) {
        if (!j.is_object()) continue;
        auto str = [&](const char* k) { return j.contains(k) && j[k].is_string() ? j[k].get<std::string>() : std::string(); };
        auto num = [&](const char* k) { return j.contains(k) && j[k].is_number() ? j[k].get<long long>() : 0LL; };
        const std::string name = str("name");
        if (name.empty()) continue;
        Kept e;
        e.games = (int)num("games");
        e.first = num("first");
        e.last = num("last");
        e.lastServer = ServerId(str("server"));
        if (const auto mode = str("mode"); !mode.empty()) e.mode = stats::ModeFromId(mode);  // older entries are all Bed Wars
        Combine(book.Get(name, str("uuid")), e);
    }
    return book;
}

std::string ToText(const Book& book) {
    nlohmann::json arr = nlohmann::json::array();
    for (const auto& [key, e] : book.byKey)
        arr.push_back({{"name", e.name}, {"uuid", e.uuid}, {"games", e.games}, {"first", e.first}, {"last", e.last},
                       {"server", e.lastServer}, {"mode", stats::Id(e.mode)}});
    return arr.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
}

// Adds what changed here to a history that may have changed too.
void Merge(Book& into, const Kept& e) {
    const bool had = into.Find(e.name, e.uuid);
    Kept& m = into.Get(e.name, e.uuid);
    m.games = had ? m.games + e.added : e.added ? e.added : e.games;  // not there: new, or cleared by another game
    m.games = (std::max)(m.games, e.restored);  // not added: they may be the same games
    m.first = m.first && e.first ? (std::min)(m.first, e.first) : e.first ? e.first : m.first;
    if (e.last >= m.last) {
        m.last = e.last;
        m.lastServer = e.lastServer;
        m.mode = e.mode;
    }
}

void SaveIfDirty(int waitMs = 0) {
    std::vector<Kept> all;
    int clears;
    bool cleared;
    {
        std::lock_guard lock(g_mu);
        if (!g_dirty) return;
        g_dirty = false;
        clears = g_clears;
        cleared = g_cleared;
        all.reserve(g_book.byKey.size());
        for (const auto& [key, e] : g_book.byKey) all.push_back(e);
    }
    // Another game may have added players since: add this one's changes to what's there now.
    const files::Lock fileLock;
    std::string text;
    const auto read = files::ReadAll(File(), text, waitMs);
    std::optional<Book> book;
    if (read == files::Read::Ok && !cleared && !(book = Parse(text))) files::SetAside(File());
    const bool merging = book.has_value();
    if (!merging) book.emplace();
    bool saved = read != files::Read::Busy;
    if (saved) {
        for (const Kept& e : all)
            if (!merging) Combine(book->Get(e.name, e.uuid), e);
            else if (e.dirty) Merge(*book, e);
        book->Prune((long long)std::time(nullptr));
        saved = paths::WriteAtomic(File(), ToText(*book));
        if (!saved) GLOG("couldn't save encounters.json; trying again soon");
    }
    std::lock_guard lock(g_mu);
    if (!saved) {
        g_dirty = true;
        return;
    }
    if (g_clears != clears) return;  // cleared in the meantime: that is saved next
    g_cleared = false;
    // From here on: what was saved, and what has happened since.
    for (auto& [key, e] : book->byKey) e.added = e.restored = 0, e.dirty = false;
    std::unordered_map<std::string, const Kept*> before;
    for (const Kept& e : all) before[e.uuid.empty() ? "n:" + Lower(e.name) : e.uuid] = &e;
    for (auto& [key, now] : g_book.byKey) {
        const std::string byName = "n:" + Lower(now.name);
        const auto b = before.find(key), n = before.find(byName);
        Kept since = now;
        if (b != before.end()) {
            since.added -= b->second->added;
            if (!since.added && now.restored == b->second->restored && now.mode == b->second->mode && now.lastServer == b->second->lastServer) continue;
        }
        if (n != before.end() && key != byName && !g_book.byKey.count(byName)) since.added -= n->second->added;  // their account has become known
        Merge(*book, since);
        Kept& m = *book->Find(now.name, now.uuid);
        m.added = since.added;
        m.restored = since.restored;
        m.dirty = true;
    }
    g_book = std::move(*book);
}

void SaveLoop() {
    while (g_running) {
        {
            std::unique_lock lock(g_mu);
            g_cv.wait(lock, [] { return g_dirty || !g_running; });
            // The lobby fills in over a second or two: save it once.
            g_cv.wait_for(lock, std::chrono::seconds(2), [] { return !g_running.load(); });
        }
        SaveIfDirty();
    }
}

void Load() {
    std::string text;
    if (files::ReadAll(File(), text, 2000) != files::Read::Ok) return;  // busy: the first save adds to it
    auto book = Parse(text);
    if (!book) {
        files::SetAside(File());
        return;
    }
    book->Prune((long long)std::time(nullptr));
    std::lock_guard lock(g_mu);
    g_book = std::move(*book);
    GLOG("encounters: %zu players", g_book.byKey.size());
}

bool SameGame(const Entry& e, const std::string& server, long long now) {
    return !server.empty() && e.lastServer == server && now - e.last < kSameGameSec;
}
}  // namespace

void Start() {
    if (g_running.exchange(true)) return;
    crash::Guard("encounters", Load);
    g_saver = std::thread([] {
        crash::InstallTerminateHandler();
        while (g_running && !crash::Guard("encounters", SaveLoop)) std::this_thread::sleep_for(std::chrono::seconds(1));
    });
    threads::Track(&g_saver);
}

void Stop() {
    {
        std::lock_guard lock(g_mu);  // so the waiting thread can't miss the wake-up
        g_running = false;
    }
    g_cv.notify_all();
    if (g_saver.joinable()) g_saver.join();
    SaveIfDirty(1000);
}

void Record(const std::vector<stats::LobbyPlayer>& players, const std::string& on, const std::string& self, stats::GameMode mode) {
    if (on.empty()) return;  // callers only record players from games
    const std::string server = ServerId(on);
    const long long now = (long long)std::time(nullptr);
    std::lock_guard lock(g_mu);
    bool changed = false;
    for (const auto& p : players) {
        if (p.name.empty() || Lower(p.name) == Lower(self)) continue;
        Kept& e = g_book.Get(p.name, p.uuid);
        const bool counted = SameGame(e, server, now);
        if (!counted) {
            ++e.games;
            ++e.added;
            if (e.restored) ++e.restored;
            e.lastServer = server;
        }
        if (!e.first) e.first = now;
        e.last = now;
        if (!counted || e.mode != mode) {  // a /who can come before the sidebar says which mode this is
            e.mode = mode;
            changed = e.dirty = true;
        }
    }
    if (changed) MarkDirty();
}

int TimesBefore(const std::string& name, const std::string& uuid, const std::string& currentServer) {
    std::lock_guard lock(g_mu);
    const Kept* e = g_book.Find(name, uuid);
    if (!e) return 0;
    return e->games - (SameGame(*e, ServerId(currentServer), (long long)std::time(nullptr)) ? 1 : 0);
}

std::vector<Entry> Recent(const std::string& filter, size_t max) {
    const std::string f = Lower(filter);
    std::vector<Entry> out;
    {
        std::lock_guard lock(g_mu);
        for (const auto& [key, e] : g_book.byKey)
            if (f.empty() || Lower(e.name).find(f) != std::string::npos) out.push_back(e);
    }
    std::sort(out.begin(), out.end(), [](const Entry& a, const Entry& b) { return a.last > b.last; });
    if (out.size() > max) out.resize(max);
    return out;
}

size_t Count() {
    std::lock_guard lock(g_mu);
    return g_book.byKey.size();
}

std::string Export() {
    std::lock_guard lock(g_mu);
    return ToText(g_book);
}

int Import(const std::string& json) {
    const auto book = Parse(json);
    if (!book) return -1;
    std::lock_guard lock(g_mu);
    int taken = 0;
    for (const auto& [key, e] : book->byKey) {
        const Kept* had = g_book.Find(e.name, e.uuid);
        const bool newer = !had || e.last > had->last, longer = had && e.first && e.first < had->first;
        if (had && e.games <= had->games && !newer && !longer) continue;
        // An older name must not take over the one they have now.
        const std::string name = newer ? e.name : had->name, uuid = e.uuid.empty() && had ? had->uuid : e.uuid;  // copies: Get may move had
        Kept& now = g_book.Get(name, uuid);
        now.games = (std::max)(now.games, e.games);
        now.restored = (std::max)(now.restored, e.games);
        if (e.first && (!now.first || e.first < now.first)) now.first = e.first;
        if (e.last > now.last) {
            now.last = e.last;
            now.lastServer = e.lastServer;
            now.mode = e.mode;
        }
        now.dirty = true;
        ++taken;
    }
    if (taken) MarkDirty();
    return taken;
}

void Clear() {
    std::lock_guard lock(g_mu);
    g_book = {};
    ++g_clears;
    g_cleared = true;
    MarkDirty();
}

}  // namespace goose::encounters
