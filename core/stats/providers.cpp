#include "stats/providers.h"
#include "stats/tag_parse.h"

#include <windows.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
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
};

enum class Result { Ok, Skip, Retry, Fail, BadKey };

using ActiveFn = bool (*)(const Keys&);
using FetchFn = Result (*)(const Job&, const Keys&, std::string& err);
using ClearFn = void (*)(BedwarsStats&);

struct Provider {
    unsigned bit;  // in BedwarsStats::tagsPending and tagsFailed
    const char* name;
    int intervalMs;
    ActiveFn active;
    FetchFn fetch;
    ClearFn clear;  // removes what this provider added, when it is turned off

    std::mutex mu;
    std::condition_variable cv;
    std::deque<Job> queue;
    std::thread thread;
    int ok = 0, failed = 0;
    std::string lastError;
    bool badKey = false;  // stop asking until the key changes

    Provider(unsigned b, const char* n, int ms, ActiveFn a, FetchFn f, ClearFn c)
        : bit(b), name(n), intervalMs(ms), active(a), fetch(f), clear(c) {}
};

std::atomic<bool> g_running{false};

constexpr unsigned kUrchin = 1, kXadia = 2, kWatcher = 4, kBordic = 8;

// ---------- helpers ----------

Result FromStatus(const http::Response& r, std::string& err) {
    if (r.status == 0) {
        err = "network: " + r.error;
        return Result::Retry;
    }
    if (r.status == 401 || r.status == 403) {
        err = "key refused (" + std::to_string(r.status) + ")";
        return Result::BadKey;
    }
    if (r.status == 429) {
        err = "rate limited";
        return Result::Retry;
    }
    err = "HTTP " + std::to_string(r.status);
    return Result::Fail;
}

void SetTags(const Job& job, const char* source, unsigned bit, std::vector<Tag> tags) {
    stats::Update(job.name, [&](BedwarsStats& s) {
        if (s.uuid != job.uuid) return;  // the cache moved on to someone else with this name
        std::erase_if(s.tags, [&](const Tag& t) { return t.source == source; });
        for (auto& t : tags) s.tags.push_back(std::move(t));
        s.tagsPending &= ~bit;  // this service has answered
        s.tagsFailed &= ~bit;
    });
}

// ---------- Urchin (Coral API) ----------

Result Urchin(const Job& job, const Keys& k, std::string& err) {
    const http::Headers h{{L"X-API-Key", paths::Widen(k.urchin)}};
    auto r = http::Get("https://api.urchin.gg/v3/player/tags?player=" + job.uuid, h);
    std::vector<Tag> tags;
    if (r.status == 200) {
        tags = parse::UrchinTags(json::parse(r.body, nullptr, false));
    } else if (r.status != 404) {
        return FromStatus(r, err);
    }
    SetTags(job, "Urchin", kUrchin, std::move(tags));

    if (!k.monthly) return Result::Ok;
    auto m = http::Get("https://api.urchin.gg/v3/player/sessions/monthly?player=" + job.uuid, h);
    if (m.status == 404) return Result::Ok;  // no stored snapshot for this player
    if (m.status != 200) return FromStatus(m, err);
    auto j = json::parse(m.body, nullptr, false);
    const json* delta = Field(j, "delta");
    if (!delta) {
        err = "monthly reply has no delta";
        return Result::Fail;
    }
    static std::atomic<bool> logged{false};
    if (!logged.exchange(true)) GLOG("urchin monthly: first delta %.300s", delta->dump().c_str());
    long long fk = 0, fd = 0;
    int a = parse::FindDelta(*delta, "final_kills_bedwars", fk);
    int b = parse::FindDelta(*delta, "final_deaths_bedwars", fd);
    if (a < 0 || b < 0) return Result::Ok;  // the month started before Urchin's first snapshot
    stats::Update(job.name, [&](BedwarsStats& s) {
        if (s.uuid != job.uuid) return;
        s.monthlyFinals = (int)fk;
        s.monthlyFinalDeaths = (int)fd;
    });
    return Result::Ok;
}

// ---------- Xadia ----------

Result Xadia(const Job& job, const Keys& k, std::string& err) {
    auto r = http::Get("https://xadia.club/v1/player/" + job.uuid + (k.verifiedOnly ? "?verified_only=true" : ""),
                       {{L"X-API-Key", paths::Widen(k.xadia)}});
    std::vector<Tag> tags;
    if (r.status == 200) {
        tags = parse::XadiaTags(json::parse(r.body, nullptr, false));
    } else if (r.status != 404) {
        return FromStatus(r, err);
    }
    SetTags(job, "Xadia", kXadia, std::move(tags));
    return Result::Ok;
}

// ---------- Watcher ----------

Result Watcher(const Job& job, const Keys& k, std::string& err) {
    auto r = http::Get("https://api.watchertag.com/api/v1/blacklist/name/" + job.name,
                       {{L"Authorization", L"Bearer " + paths::Widen(k.watcher)}});
    std::vector<Tag> tags;
    if (r.status == 200) {
        tags = parse::WatcherTags(json::parse(r.body, nullptr, false), job.uuid);
    } else if (r.status != 404) {
        return FromStatus(r, err);
    }
    SetTags(job, "Watcher", kWatcher, std::move(tags));
    return Result::Ok;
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

std::atomic<bool> g_bordicKeyRefused{false};  // stop sending the key until it changes

std::string Dashed(const std::string& u) {
    if (u.size() != 32) return u;
    return u.substr(0, 8) + "-" + u.substr(8, 4) + "-" + u.substr(12, 4) + "-" + u.substr(16, 4) + "-" + u.substr(20);
}

// Cubelify's custom anti-sniper format: {"score": {...}, "tags": [{icon, text, tooltip, color, textColor}]}.
Result BordicTags(const Job& job, const Keys& k, std::vector<Tag>& out, std::string& err) {
    auto r = http::Get("https://bordic.xyz/api/cubelify?id=" + Dashed(job.uuid) + "&key=" + k.bordic);
    if (r.status == 401 || r.status == 403) {
        g_bordicKeyRefused = true;
        err = "key refused (" + std::to_string(r.status) + ")";
        return Result::Fail;
    }
    if (r.status == 404) return Result::Ok;
    if (r.status != 200) return FromStatus(r, err);
    auto j = json::parse(r.body, nullptr, false);
    const json* arr = Field(j, "tags");
    if (!arr || !arr->is_array()) return Result::Ok;
    for (auto& tag : parse::BordicTags(*arr)) out.push_back(std::move(tag));
    static std::atomic<bool> logged{false};
    if (!arr->empty() && !logged.exchange(true)) GLOG("bordic tags: first reply %.400s", arr->dump().c_str());
    // Log each new kind of tooltip once, so new tag kinds can be classified.
    static std::mutex kindsMu;
    static std::set<std::string> kinds;
    for (const auto& t : *arr) {
        std::string tip = t.is_object() ? Str(t, "tooltip") : "";
        tip = tip.substr(0, tip.find_first_of("(:0123456789"));
        tip = tip.substr(0, tip.find(" by "));  // "Safelisted by <someone>"
        std::lock_guard lock(kindsMu);
        if (kinds.size() < 64 && kinds.insert(tip).second) GLOG("bordic tag kind: \"%s\" e.g. %.200s", tip.c_str(), t.dump().c_str());
    }
    return Result::Ok;
}

Result Bordic(const Job& job, const Keys& k, std::string& err) {
    int avg = -1, lo = -1, hi = -1, ws = -1;
    bool approx = true, known = false;
    std::string day;
    if (k.bordicOn) {
        auto r = http::Get("https://api.bordic.xyz/v3/player/profile?uuid=" + job.uuid);
        if (r.status != 200 && r.status != 404) return FromStatus(r, err);
        if (r.status == 200) {  // 404: Bordic has never seen this player
            auto j = json::parse(r.body, nullptr, false);
            const json* data = Field(j, "data");
            if (!data) {
                err = "profile reply has no data";
                return Result::Fail;
            }
            known = true;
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
        }
    }

    // With a key, Bordic's Cubelify endpoint adds tags (which ones depends on the key's settings in Vega).
    std::vector<Tag> tags;
    Result result = Result::Ok;
    const bool askTags = !k.bordic.empty() && !g_bordicKeyRefused;
    if (askTags) result = BordicTags(job, k, tags, err);
    else if (!known) return Result::Skip;

    stats::Update(job.name, [&](BedwarsStats& s) {
        if (s.uuid != job.uuid) return;
        if (askTags && result == Result::Ok) {
            std::erase_if(s.tags, [](const Tag& t) { return t.source == "Bordic"; });
            for (auto& t : tags) s.tags.push_back(std::move(t));
            s.tagsPending &= ~kBordic;
            s.tagsFailed &= ~kBordic;
        }
        if (!known) return;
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
    return result == Result::Retry ? Result::Fail : result;  // the profile part is done; don't redo it
}

// What Bordic's profile added, for when that's turned off.
void ClearBordicProfile(BedwarsStats& s) {
    s.pingAvg = s.pingMin = s.pingMax = -1;
    s.pingDay.clear();
    if (!s.winstreakFromBordic) return;
    s.winstreak = -1;
    s.winstreakFromBordic = s.winstreakApprox = false;
}

Provider g_urchin{kUrchin, "Urchin", 600, [](const Keys& k) { return !k.urchin.empty(); }, Urchin, [](BedwarsStats& s) {
                      std::erase_if(s.tags, [](const Tag& t) { return t.source == "Urchin"; });
                      s.monthlyFinals = s.monthlyFinalDeaths = -1;
                  }};
Provider g_xadia{kXadia, "Xadia", 550, [](const Keys& k) { return !k.xadia.empty(); }, Xadia,
                 [](BedwarsStats& s) { std::erase_if(s.tags, [](const Tag& t) { return t.source == "Xadia"; }); }};
Provider g_watcher{kWatcher, "Watcher", 1100, [](const Keys& k) { return !k.watcher.empty(); }, Watcher,
                   [](BedwarsStats& s) { std::erase_if(s.tags, [](const Tag& t) { return t.source == "Watcher"; }); }};
Provider g_bordic{kBordic, "Bordic", 400, [](const Keys& k) { return k.bordicOn || !k.bordic.empty(); }, Bordic, [](BedwarsStats& s) {
                      std::erase_if(s.tags, [](const Tag& t) { return t.source == "Bordic"; });
                      ClearBordicProfile(s);
                  }};
Provider* const g_all[] = {&g_urchin, &g_xadia, &g_watcher, &g_bordic};

// Whether this service gives tags with these keys. Bordic only does with a key.
bool GivesTags(const Provider& p, const Keys& k) { return p.active(k) && (p.bit != kBordic || !k.bordic.empty()); }

// A job is over (or will be retried): if the service never answered for its tags, say so.
void CloseJob(const Provider& p, const Job& job, Result r) {
    stats::Update(job.name, [&](BedwarsStats& s) {
        if (s.uuid != job.uuid || !(s.tagsPending & p.bit)) return;
        if (r != Result::Skip) s.tagsFailed |= p.bit;
        if (r != Result::Retry) s.tagsPending &= ~p.bit;
    });
}

// Sleeps, waking early on Stop.
void Nap(Provider& p, int ms) {
    std::unique_lock lock(p.mu);
    p.cv.wait_for(lock, std::chrono::milliseconds(ms), [] { return !g_running.load(); });
}

void Loop(Provider& p) {
    while (g_running) {
        Job job;
        {
            std::unique_lock lock(p.mu);
            p.cv.wait(lock, [&] { return !p.queue.empty() || !g_running; });
            if (!g_running) break;
            job = p.queue.front();
            p.queue.pop_front();
        }
        const Keys keys = CurrentKeys();
        if (!p.active(keys)) {
            CloseJob(p, job, Result::Skip);
            continue;
        }
        std::string err;
        Result r = Result::Fail;
        if (!crash::Guard(p.name, [&] { r = p.fetch(job, keys, err); })) err = "unexpected reply";
        CloseJob(p, job, r);
        std::deque<Job> dropped;
        {
            std::lock_guard lock(p.mu);
            switch (r) {
            case Result::Ok: p.ok++; break;
            case Result::Skip: break;
            case Result::Retry:
                p.lastError = err;
                p.queue.push_back(job);
                break;
            case Result::Fail:
                p.failed++;
                p.lastError = err;
                break;
            case Result::BadKey:
                p.failed++;
                p.lastError = err;
                p.badKey = true;
                dropped.swap(p.queue);
                break;
            }
        }
        for (const Job& j : dropped) CloseJob(p, j, Result::BadKey);
        if (r == Result::Fail) GLOG("%s %s: %s", p.name, job.name.c_str(), err.c_str());
        if (r == Result::BadKey) GLOG("%s: %s; paused until the key changes", p.name, err.c_str());
        if (r != Result::Skip) Nap(p, r == Result::Retry ? 10000 : p.intervalMs);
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

void Enqueue(const std::string& name, const std::string& uuid, unsigned services) {
    const Keys keys = CurrentKeys();
    for (Provider* p : g_all) {
        if (!(services & p->bit) || !p->active(keys)) continue;
        // Marked before it's queued, so the answer can't come first.
        if (GivesTags(*p, keys))
            stats::Update(name, [&](BedwarsStats& s) {
                if (s.uuid != uuid) return;
                s.tagsPending |= p->bit;
                s.tagsFailed &= ~p->bit;
            });
        bool refused;
        {
            std::lock_guard lock(p->mu);
            refused = p->badKey;
            bool queued = false;
            for (const Job& j : p->queue) queued |= j.uuid == uuid;
            if (!queued && !refused) p->queue.push_back({name, uuid});
            p->cv.notify_one();
        }
        if (refused) CloseJob(*p, {name, uuid}, Result::BadKey);
    }
}

std::string Names(unsigned services) {
    std::string out;
    for (const Provider* p : g_all)
        if (services & p->bit) out += (out.empty() ? "" : ", ") + std::string(p->name);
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
    const std::string prevKeys[] = {prev.urchin, prev.xadia, prev.watcher, prev.bordic};
    const std::string nextKeys[] = {next.urchin, next.xadia, next.watcher, next.bordic};
    if (prev.bordic != next.bordic) g_bordicKeyRefused = false;
    auto players = stats::Resolved();
    for (int i = 0; i < 4; ++i) {
        Provider& p = *g_all[i];
        {
            std::lock_guard lock(p.mu);
            if (prevKeys[i] != nextKeys[i]) {
                p.badKey = false;
                p.lastError.clear();
            }
            if (!p.active(next)) p.queue.clear();
        }
        if (!GivesTags(p, next) || (!next.monthly && i == 0))
            for (const auto& [name, uuid] : players)
                stats::Update(name, [&](BedwarsStats& s) {
                    if (!GivesTags(p, next)) {
                        s.tagsPending &= ~p.bit;
                        s.tagsFailed &= ~p.bit;
                    }
                    if (!p.active(next)) p.clear(s);
                    else if (!next.monthly && i == 0) s.monthlyFinals = s.monthlyFinalDeaths = -1;  // Urchin on, monthly off
                });
    }
    if (!next.bordicOn)
        for (const auto& [name, uuid] : players) stats::Update(name, ClearBordicProfile);
    for (const auto& [name, uuid] : players) Enqueue(name, uuid);
}

std::vector<Status> Statuses() {
    const Keys keys = CurrentKeys();
    std::vector<Status> out;
    for (Provider* p : g_all) {
        std::lock_guard lock(p->mu);
        out.push_back({p->name, p->active(keys) && !p->badKey, p->ok, p->failed, p->lastError});
    }
    return out;
}

}  // namespace goose::stats::providers
