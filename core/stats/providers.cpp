#include "stats/providers.h"
#include "stats/tag_parse.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <ctime>
#include <mutex>
#include <optional>
#include <nlohmann/json.hpp>
#include <regex>
#include <set>
#include <thread>

#include "config.h"
#include "net/http.h"
#include "stats/hypixel.h"
#include "util/crash.h"
#include "util/threads.h"
#include "util/log.h"
#include "util/paths.h"

namespace goose::stats::providers {

using parse::Field;
using parse::Str;

namespace {
using json = nlohmann::json;

struct Keys {
    std::string urchin, xadia, watcher, bordic;
    bool monthly = true, verifiedOnly = false, bordicOn = false;
};
std::mutex g_keyMu;
Keys g_keys;

Keys CurrentKeys() {
    std::lock_guard lock(g_keyMu);
    return g_keys;
}

struct Job {
    std::string name, uuid;
    bool lobby = false;  // asked for because they were in your lobby
    bool alone = false;  // not together with others: a batch with them was refused
};
using Batch = std::vector<Job>;

enum class Result { Ok, Skip, Retry, Fail, BadKey, Split };  // Split: ask again one by one

struct Outcome {
    Result result = Result::Ok;
    std::string err;
    int waitMs = 0;  // how long the service asked to be left alone
};

using ActiveFn = bool (*)(const Keys&);
using FetchFn = Outcome (*)(const Batch&, const Keys&);
using ClearFn = void (*)(PlayerStats&);

struct Provider {
    unsigned bit;  // in PlayerStats::tagsPending and tagsFailed
    const char* name;
    int intervalMs;  // between requests, for each player in them
    size_t most;     // players in one request
    ActiveFn active;
    FetchFn fetch;
    ClearFn clear;  // removes what this provider added, when it is turned off

    std::mutex mu;
    std::condition_variable cv;
    std::deque<Job> queue;
    std::thread thread;
    int ok = 0, failed = 0;
    std::string lastError;
    ULONGLONG refusedUntil = 0;  // the key was refused: ask nothing until then, or until keys are saved
    int applied = 0;             // times its key or options changed, or a refused key was saved again
    ULONGLONG answeredAt = 0;    // when it last worked with this key; 0: not yet

    Provider(unsigned b, const char* n, int ms, size_t batch, ActiveFn a, FetchFn f, ClearFn c)
        : bit(b), name(n), intervalMs(ms), most(batch), active(a), fetch(f), clear(c) {}
};

std::atomic<bool> g_running{false};

constexpr unsigned kUrchin = 1, kXadia = 2, kWatcher = 4, kBordic = 8, kMonthly = 16, kProfile = 32;
constexpr unsigned kExtras = kMonthly | kProfile;  // figures rather than tags: Urchin's for the month, Bordic's profile
constexpr ULONGLONG kRefusedMs = 10 * 60'000;  // in case the service was wrong

// ---------- helpers ----------

Outcome Failed(const http::Response& r) {
    if (r.status == 0) return {Result::Retry, "network: " + r.error};
    if (r.status == 401 || r.status == 403) return {Result::BadKey, "key refused (" + std::to_string(r.status) + ")"};
    if (r.status == 429) {
        const int wait = std::atoi(r.Header("Retry-After").c_str());
        return {Result::Retry, "rate limited", std::clamp(wait, 0, 300) * 1000};
    }
    return {Result::Fail, "HTTP " + std::to_string(r.status)};
}

Outcome Unreadable() { return {Result::Fail, "unreadable reply"}; }

void SetTags(const Job& job, const char* source, unsigned bit, std::vector<Tag> tags) {
    stats::Update(job.name, [&](PlayerStats& s) {
        if (s.uuid != job.uuid) return;  // the cache moved on to someone else with this name
        std::erase_if(s.tags, [&](const Tag& t) { return t.source == source; });
        for (auto& t : tags) s.tags.push_back(std::move(t));
        s.tagsPending &= ~bit;  // this service has answered
        s.tagsFailed &= ~bit;
    });
}

// ---------- Urchin (Coral API) ----------

// The tags of everyone asked about. A service that leaves someone out has nothing on them.
Outcome SetAll(const Batch& batch, const char* source, unsigned bit, std::optional<parse::ByUuid> found) {
    if (!found) return Unreadable();
    for (const Job& j : batch) SetTags(j, source, bit, std::move((*found)[parse::Undash(j.uuid)]));
    return {};
}

Outcome Urchin(const Batch& batch, const Keys& k) {
    json uuids = json::array();
    for (const Job& j : batch) uuids.push_back(j.uuid);
    const auto r = http::Post("https://api.urchin.gg/v3/players", json{{"uuids", uuids}}.dump(), {{L"X-API-Key", paths::Widen(k.urchin)}});
    if (r.status == 400 && batch.size() > 1) return {Result::Split, "batch refused"};  // for one player it doesn't like
    if (r.status != 200) return Failed(r);
    return SetAll(batch, "Urchin", kUrchin, parse::UrchinTags(json::parse(r.body, nullptr, false)));
}

Outcome UrchinMonthly(const Batch& batch, const Keys& k) {
    const Job& job = batch[0];
    auto m = http::Get("https://api.urchin.gg/v3/player/sessions/monthly?player=" + job.uuid, {{L"X-API-Key", paths::Widen(k.urchin)}});
    if (m.status == 404) return {};  // no stored snapshot for this player
    if (m.status != 200) return Failed(m);
    auto j = json::parse(m.body, nullptr, false);
    const json* delta = Field(j, "delta");
    if (!delta) return {Result::Fail, "monthly reply has no delta"};
    static std::atomic<bool> logged{false};
    if (!logged.exchange(true)) GLOG("urchin monthly: first delta %.300s", delta->dump(-1, ' ', false, json::error_handler_t::replace).c_str());
    long long fk = 0, fd = 0;
    int a = parse::FindDelta(*delta, "final_kills_bedwars", fk);
    int b = parse::FindDelta(*delta, "final_deaths_bedwars", fd);
    // Measured from Urchin's last look at them before the month began. If that was long before it, or
    // didn't have these figures, this isn't a month's.
    long long from = 0;
    if (const json* f = Field(j, "from"); f && f->is_number()) from = f->get<long long>();
    if (from > 100'000'000'000) from /= 1000;  // milliseconds
    const bool old = from && (long long)std::time(nullptr) - from > 45LL * 24 * 3600;
    if (a < 0 || b < 0 || old) return {};
    stats::Update(job.name, [&](PlayerStats& s) {
        if (s.uuid != job.uuid) return;
        s.monthlyFinals = (int)fk;
        s.monthlyFinalDeaths = (int)fd;
    });
    return {};
}

// ---------- Xadia ----------

Outcome Xadia(const Batch& batch, const Keys& k) {
    json players = json::array();
    for (const Job& j : batch) players.push_back(j.uuid);
    const auto r = http::Post("https://xadia.club/v1/players", json{{"players", players}, {"verified_only", k.verifiedOnly}}.dump(),
                              {{L"X-API-Key", paths::Widen(k.xadia)}});
    if (r.status != 200) return Failed(r);
    return SetAll(batch, "Xadia", kXadia, parse::XadiaTags(json::parse(r.body, nullptr, false)));
}

// ---------- Watcher ----------

std::string Dashed(const std::string& u) {
    if (u.size() != 32) return u;
    return u.substr(0, 8) + "-" + u.substr(8, 4) + "-" + u.substr(12, 4) + "-" + u.substr(16, 4) + "-" + u.substr(20);
}

// One at a time: its bulk lookup's reply isn't documented. By UUID, so a renamed player is still found.
Outcome Watcher(const Batch& batch, const Keys& k) {
    const Job& job = batch[0];
    // Which way of writing UUIDs it takes isn't documented either: 400 means the other one.
    static std::atomic<bool> dashes{true};
    http::Response r;
    for (int attempt = 0; attempt < 2; ++attempt) {
        r = http::Get("https://api.watchertag.com/api/v1/blacklist/" + (dashes ? Dashed(job.uuid) : job.uuid),
                      {{L"Authorization", L"Bearer " + paths::Widen(k.watcher)}});
        if (r.status != 400) break;
        dashes = !dashes;
    }
    std::optional<std::vector<Tag>> tags;
    if (r.status == 404) tags.emplace();
    else if (r.status != 200) return Failed(r);
    else tags = parse::WatcherTags(json::parse(r.body, nullptr, false), job.uuid);
    if (!tags) return Unreadable();
    static std::atomic<bool> logged{false};
    if (!tags->empty() && !logged.exchange(true)) GLOG("watcher: first entry %.400s", r.body.c_str());
    SetTags(job, "Watcher", kWatcher, std::move(*tags));
    return {};
}

// ---------- Bordic ----------

// Bordic's player profile (no key): ping history recorded by its users' overlays, and a winstreak
// estimate. Sections Bordic has no data for come back as {"success": false}.
const json* Section(const json& data, const char* name) {
    const json* s = Field(data, name);
    const json* ok = s ? Field(*s, "success") : nullptr;
    if (!ok || !ok->is_boolean() || !ok->get<bool>()) return nullptr;
    return Field(*s, "data");
}

int Int(const json& o, const char* key) {
    const json* v = Field(o, key);
    return v && v->is_number() ? (int)v->get<double>() : -1;
}

// Cubelify's custom anti-sniper format: {"score": {...}, "tags": [{icon, text, tooltip, color, textColor}]}.
Outcome BordicTags(const Batch& batch, const Keys& k) {
    const Job& job = batch[0];
    auto r = http::Get("https://bordic.xyz/api/cubelify?id=" + Dashed(job.uuid) + "&key=" + k.bordic);
    if (r.status == 404) {
        SetTags(job, "Bordic", kBordic, {});
        return {};
    }
    if (r.status != 200) return Failed(r);
    auto j = json::parse(r.body, nullptr, false);
    auto tags = parse::BordicTags(j);
    if (!tags) return Unreadable();
    SetTags(job, "Bordic", kBordic, std::move(*tags));
    const json* arr = Field(j, "tags");
    static std::atomic<bool> logged{false};
    if (!arr->empty() && !logged.exchange(true)) GLOG("bordic tags: first reply %.400s", arr->dump(-1, ' ', false, json::error_handler_t::replace).c_str());
    // Log each new kind of tooltip once, so new tag kinds can be classified.
    static std::mutex kindsMu;
    static std::set<std::string> kinds;
    for (const auto& t : *arr) {
        std::string tip = t.is_object() ? Str(t, "tooltip") : "";
        tip = tip.substr(0, tip.find_first_of("(:0123456789"));
        tip = tip.substr(0, tip.find(" by "));  // "Safelisted by <someone>"
        std::lock_guard lock(kindsMu);
        if (kinds.size() < 64 && kinds.insert(tip).second) GLOG("bordic tag kind: \"%s\" e.g. %.200s", tip.c_str(),
                                                                       t.dump(-1, ' ', false, json::error_handler_t::replace).c_str());
    }
    return {};
}

Outcome BordicProfile(const Batch& batch, const Keys&) {
    const Job& job = batch[0];
    const auto r = http::Get("https://api.bordic.xyz/v3/player/profile?uuid=" + job.uuid);
    if (r.status == 404) return {};  // Bordic has never seen this player
    if (r.status != 200) return Failed(r);
    const auto j = json::parse(r.body, nullptr, false);
    const json* data = Field(j, "data");
    if (!data) return {Result::Fail, "profile reply has no data"};
    int avg = -1, lo = -1, hi = -1, ws = -1;
    bool approx = true;
    std::string day;
    if (const json* days = Section(*data, "ping"); days && days->is_array() && !days->empty()) {
        const json& newest = (*days)[0];  // newest day first
        avg = Int(newest, "avg");
        lo = Int(newest, "min");
        hi = Int(newest, "max");
        day = Str(newest, "day");
    }
    if (const json* w = Section(*data, "winstreak")) {
        ws = Int(*w, "winstreak");
        const json* est = Field(*w, "estimated");
        approx = !(est && est->is_boolean() && !est->get<bool>());
    }
    stats::Update(job.name, [&](PlayerStats& s) {
        if (s.uuid != job.uuid) return;
        s.pingAvg = avg;
        s.pingMin = lo;
        s.pingMax = hi;
        s.pingDay = day;
        if (ws >= 0 && (s.winstreak < 0 || s.winstreakFromBordic)) {  // only when Hypixel hides it
            s.winstreak = ws;
            s.winstreakFromBordic = true;
            s.winstreakApprox = approx;
        }
    });
    return {};
}

// What Bordic's profile added, for when that's turned off.
void ClearBordicProfile(PlayerStats& s) {
    s.pingAvg = s.pingMin = s.pingMax = -1;
    s.pingDay.clear();
    if (!s.winstreakFromBordic) return;
    s.winstreak = -1;
    s.winstreakFromBordic = s.winstreakApprox = false;
}

Provider g_urchin{kUrchin, "Urchin", 300, 100, [](const Keys& k) { return !k.urchin.empty(); }, Urchin, [](PlayerStats& s) {
                      std::erase_if(s.tags, [](const Tag& t) { return t.source == "Urchin"; });
                  }};
Provider g_monthly{kMonthly, "Urchin MFKDR", 600, 1, [](const Keys& k) { return !k.urchin.empty() && k.monthly; }, UrchinMonthly,
                   [](PlayerStats& s) { s.monthlyFinals = s.monthlyFinalDeaths = -1; }};
Provider g_xadia{kXadia, "Xadia", 550, 100, [](const Keys& k) { return !k.xadia.empty(); }, Xadia,
                 [](PlayerStats& s) { std::erase_if(s.tags, [](const Tag& t) { return t.source == "Xadia"; }); }};
Provider g_watcher{kWatcher, "Watcher", 1100, 1, [](const Keys& k) { return !k.watcher.empty(); }, Watcher,
                   [](PlayerStats& s) { std::erase_if(s.tags, [](const Tag& t) { return t.source == "Watcher"; }); }};
Provider g_bordic{kBordic, "Bordic", 400, 1, [](const Keys& k) { return !k.bordic.empty(); }, BordicTags,
                  [](PlayerStats& s) { std::erase_if(s.tags, [](const Tag& t) { return t.source == "Bordic"; }); }};
Provider g_profile{kProfile, "Bordic ping and winstreak", 400, 1, [](const Keys& k) { return k.bordicOn; }, BordicProfile, ClearBordicProfile};
Provider* const g_all[] = {&g_urchin, &g_xadia, &g_watcher, &g_bordic, &g_monthly, &g_profile};

// A job is over (or will be retried): if the service never answered, say so.
void CloseJob(const Provider& p, const Job& job, Result r) {
    stats::Update(job.name, [&](PlayerStats& s) {
        if (s.uuid != job.uuid) return;
        if (p.bit & kExtras) {
            if (r == Result::Ok || r == Result::Skip) s.extrasFailed &= ~p.bit;
            else if (r != Result::Retry) s.extrasFailed |= p.bit;
            return;
        }
        if (!(s.tagsPending & p.bit)) return;
        if (r != Result::Skip) s.tagsFailed |= p.bit;
        if (r != Result::Retry) s.tagsPending &= ~p.bit;
    });
}

// Sleeps, waking early on Stop.
void Nap(Provider& p, int ms) {
    std::unique_lock lock(p.mu);
    p.cv.wait_for(lock, std::chrono::milliseconds(ms), [] { return !g_running.load(); });
}

// The players to ask about next: your lobby first. People from a lobby you've left are dropped. p.mu held.
Batch Next(Provider& p, Batch& dropped) {
    std::vector<std::pair<Job, bool>> waiting;  // the bool: in your lobby now
    for (Job& j : p.queue) {
        const bool wanted = stats::Wanted(j.name);
        if (j.lobby && !wanted) dropped.push_back(std::move(j));
        else waiting.emplace_back(std::move(j), wanted);
    }
    std::stable_partition(waiting.begin(), waiting.end(), [](const auto& w) { return w.second; });
    p.queue.clear();
    Batch batch;
    for (auto& [job, wanted] : waiting) {
        const bool fits = batch.empty() || (batch.size() < p.most && !job.alone && !batch[0].alone);
        if (fits) batch.push_back(std::move(job));
        else p.queue.push_back(std::move(job));
    }
    return batch;
}

void Loop(Provider& p) {
    while (g_running) {
        Batch batch, dropped;
        int applied;
        {
            std::unique_lock lock(p.mu);
            p.cv.wait(lock, [&] { return !p.queue.empty() || !g_running; });
            // A service that takes everyone in one request: wait a moment for the rest of your lobby, or they'd
            // have to wait out the pause after a request with only the first of them.
            for (int i = 0; i < 12 && g_running && p.most > 1 && stats::LobbyBusy(); ++i) p.cv.wait_for(lock, std::chrono::milliseconds(50));
            if (!g_running) break;
            batch = Next(p, dropped);
            applied = p.applied;
        }
        for (const Job& j : dropped) stats::NotAsked(j.name, p.bit);
        dropped.clear();
        if (batch.empty()) continue;
        const Keys keys = CurrentKeys();
        if (!p.active(keys)) {
            for (const Job& j : batch) CloseJob(p, j, Result::Skip);
            continue;
        }
        const ULONGLONG started = GetTickCount64();
        Outcome o{Result::Fail};
        if (!crash::Guard(p.name, [&] { o = p.fetch(batch, keys); })) o = {Result::Fail, "unexpected reply"};
        const Result r = o.result;
        // Turned off meanwhile: what it said just now goes, like the rest.
        if (!p.active(CurrentKeys()))
            for (const Job& j : batch) stats::Update(j.name, [&](PlayerStats& s) { p.clear(s); });
        if (r == Result::BadKey) {
            std::lock_guard lock(p.mu);
            if (p.applied != applied) {  // that was the old key: ask with the new one
                p.queue.insert(p.queue.end(), batch.begin(), batch.end());
                continue;
            }
        }
        if (r != Result::Split)
            for (const Job& j : batch) CloseJob(p, j, r);
        {
            std::lock_guard lock(p.mu);
            const bool current = p.applied == applied;  // else this was an answer to the old key
            if (current && r != Result::Skip) p.lastError = o.err;  // "" if it worked
            switch (r) {
            case Result::Ok:
                p.ok += (int)batch.size();
                if (current) p.answeredAt = GetTickCount64();
                break;
            case Result::Skip: break;
            case Result::Split:
            case Result::Retry:
                for (Job& j : batch) {
                    j.alone |= r == Result::Split;
                    p.queue.push_back(j);
                }
                break;
            case Result::Fail:
                p.failed += (int)batch.size();
                break;
            case Result::BadKey:
                p.failed += (int)batch.size();
                p.refusedUntil = GetTickCount64() + kRefusedMs;
                dropped.assign(p.queue.begin(), p.queue.end());
                p.queue.clear();
                break;
            }
        }
        for (const Job& j : dropped) CloseJob(p, j, Result::BadKey);
        if (r == Result::Fail) GLOG("%s %s%s: %s", p.name, batch[0].name.c_str(), batch.size() > 1 ? " and others" : "", o.err.c_str());
        if (r == Result::BadKey) GLOG("%s: %s; paused for 10 minutes or until keys are saved", p.name, o.err.c_str());
        if (r == Result::Skip) continue;
        // The interval is from one request to the next, so the time this one took counts.
        const int pause = p.intervalMs * (int)(std::min)(batch.size(), (size_t)20);
        const int took = (int)(std::min)(GetTickCount64() - started, (ULONGLONG)pause);
        Nap(p, o.waitMs ? o.waitMs : r == Result::Retry ? 10000 : (std::max)(pause - took, 50));
    }
}
}  // namespace

void Start() {
    if (g_running.exchange(true)) return;
    for (Provider* p : g_all) {
        p->thread = std::thread([p] {
            crash::InstallTerminateHandler();
            while (g_running && !crash::Guard(p->name, [p] { Loop(*p); })) Sleep(1000);
        });
        threads::Track(&p->thread);
    }
}

void Stop() {
    g_running = false;
    for (Provider* p : g_all) {
        {
            std::lock_guard lock(p->mu);  // so a waiting thread can't miss the wake-up
        }
        p->cv.notify_all();
    }
    for (Provider* p : g_all)
        if (p->thread.joinable()) p->thread.join();
}

void Enqueue(const std::string& name, const std::string& uuid, unsigned services, bool lobby) {
    const Keys keys = CurrentKeys();
    for (Provider* p : g_all) {
        if (!(services & p->bit) || !p->active(keys)) continue;
        // Marked before it's queued, so the answer can't come first.
        if (!(p->bit & kExtras))
            stats::Update(name, [&](PlayerStats& s) {
                if (s.uuid != uuid) return;
                s.tagsPending |= p->bit;
                s.tagsFailed &= ~p->bit;
            });
        bool refused;
        {
            std::lock_guard lock(p->mu);
            refused = GetTickCount64() < p->refusedUntil;
            bool queued = false;
            for (Job& j : p->queue)
                if (j.uuid == uuid) queued = true, j.lobby |= lobby;
            if (!queued && !refused) p->queue.push_back({name, uuid, lobby});
            p->cv.notify_one();
        }
        if (refused) CloseJob(*p, {name, uuid}, Result::BadKey);
    }
}

std::string Names(unsigned services) {
    std::string out;
    for (const Provider* p : g_all)
        if (services & p->bit & ~kExtras) out += (out.empty() ? "" : ", ") + std::string(p->name);
    return out;
}

void ApplyConfig() {
    Keys next;
    next.urchin = Cfg().urchinKey;
    next.xadia = Cfg().xadiaKey;
    next.watcher = Cfg().watcherKey;
    next.monthly = Cfg().urchinMonthly;
    next.verifiedOnly = Cfg().xadiaVerifiedOnly;
    next.bordic = Cfg().bordicKey;
    next.bordicOn = Cfg().bordicWinstreak;
    Keys prev;
    {
        std::lock_guard lock(g_keyMu);
        prev = g_keys;
        g_keys = next;
    }
    // Which services are to be asked again: ones whose key or options changed, and ones that refused the key.
    // (The same key saved again is a way to say "try it once more".)
    unsigned again = 0;
    if (prev.urchin != next.urchin) again |= kUrchin | kMonthly;
    if (prev.monthly != next.monthly) again |= kMonthly;
    if (prev.xadia != next.xadia || prev.verifiedOnly != next.verifiedOnly) again |= kXadia;
    if (prev.watcher != next.watcher) again |= kWatcher;
    if (prev.bordic != next.bordic) again |= kBordic;
    if (prev.bordicOn != next.bordicOn) again |= kProfile;
    const auto players = stats::Resolved();
    for (Provider* each : g_all) {
        Provider& p = *each;
        {
            std::lock_guard lock(p.mu);
            if (p.refusedUntil) again |= p.bit;
            p.refusedUntil = 0;
            if (again & p.bit) ++p.applied, p.lastError.clear(), p.answeredAt = 0;
            if (!p.active(next)) p.queue.clear();
        }
        if (p.active(next)) continue;
        for (const auto& [name, uuid] : players)
            stats::Update(name, [&](PlayerStats& s) {
                s.tagsPending &= ~p.bit;
                s.tagsFailed &= ~p.bit;
                s.extrasFailed &= ~p.bit;
                p.clear(s);
            });
    }
    // Whoever is on screen is asked about again within a second; the rest if they turn up.
    if (again) stats::NotAsked("", again);
}

std::vector<Status> Statuses() {
    const Keys keys = CurrentKeys();
    std::vector<Status> out;
    for (Provider* p : g_all) {
        std::lock_guard lock(p->mu);
        const ULONGLONG now = GetTickCount64();
        const bool on = p->active(keys), refused = now < p->refusedUntil;
        Health h;
        if (on) {
            if (p->answeredAt) h.answeredAgo = (int)((now - p->answeredAt) / 1000);
            h.error = p->lastError;
            h.level = refused ? Health::Refused : !p->lastError.empty() ? Health::Trouble : p->answeredAt ? Health::Working : Health::Checking;
        }
        out.push_back({p->name, on && !refused, p->ok, p->failed, p->lastError, h});
    }
    return out;
}

}  // namespace goose::stats::providers
