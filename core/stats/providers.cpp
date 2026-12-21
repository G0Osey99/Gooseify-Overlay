#include "stats/providers.h"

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

namespace {
using json = nlohmann::json;

struct Keys {
    std::string urchin, xadia, watcher, bordic;
    bool monthly = true, verifiedOnly = false, bordicOn = true;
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

    Provider(const char* n, int ms, ActiveFn a, FetchFn f, ClearFn c)
        : name(n), intervalMs(ms), active(a), fetch(f), clear(c) {}
};

std::atomic<bool> g_running{false};

// ---------- helpers ----------

const json* Field(const json& o, const char* key) {
    if (!o.is_object()) return nullptr;
    auto it = o.find(key);
    return it == o.end() ? nullptr : &*it;
}

std::string Str(const json& o, const char* key) {
    const json* v = Field(o, key);
    return v && v->is_string() ? v->get<std::string>() : std::string();
}

// "blatant_cheater" -> "BC"
std::string Initials(const std::string& type) {
    std::string out;
    bool start = true;
    for (char c : type) {
        if (c == '_' || c == ' ' || c == '-') {
            start = true;
        } else if (start) {
            out += (char)toupper((unsigned char)c);
            start = false;
        }
    }
    return out.empty() ? "?" : out;
}

// "blatant_cheater" -> "Blatant cheater"
std::string Label(const std::string& type) {
    std::string out = type;
    for (char& c : out)
        if (c == '_') c = ' ';
    if (!out.empty()) out[0] = (char)toupper((unsigned char)out[0]);
    return out;
}

unsigned ColorFor(const std::string& type) {
    if (type.find("cheat") != std::string::npos || type.find("hack") != std::string::npos ||
        type.find("blatant") != std::string::npos || type.find("closet") != std::string::npos)
        return 0xFF5555;
    if (type.find("snip") != std::string::npos) return 0xFFAA00;
    if (type.find("caution") != std::string::npos || type.find("risk") != std::string::npos) return 0xFFFF55;
    return 0xAAAAAA;
}

unsigned ParseHex(const std::string& s, unsigned fallback) {
    if (s.size() != 7 || s[0] != '#') return fallback;
    char* end = nullptr;
    unsigned long v = strtoul(s.c_str() + 1, &end, 16);
    return end && *end == 0 ? (unsigned)v : fallback;
}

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

std::string Undash(std::string u) {
    std::erase(u, '-');
    for (char& c : u) c = (char)tolower((unsigned char)c);
    return u;
}

void SetTags(const Job& job, const char* source, std::vector<Tag> tags) {
    stats::Update(job.name, [&](BedwarsStats& s) {
        if (s.uuid != job.uuid) return;  // the cache moved on to someone else with this name
        std::erase_if(s.tags, [&](const Tag& t) { return t.source == source; });
        for (auto& t : tags) s.tags.push_back(std::move(t));
    });
}

// ---------- Urchin (Coral API) ----------

// Urchin's monthly session is a diff of the player's Hypixel data. A changed number is the bare
// difference; a field that appeared is {"old": null, "new": total}, which is not a monthly figure.
// 1: found, 0: not in the diff (unchanged), -1: present but unusable.
int FindDelta(const json& node, const std::string& key, long long& out) {
    if (!node.is_object()) return 0;
    for (auto it = node.begin(); it != node.end(); ++it) {
        if (it.key() == key) {
            const json& v = it.value();
            if (v.is_number()) {
                out = v.get<long long>();
                return 1;
            }
            const json* o = Field(v, "old");
            const json* n = Field(v, "new");
            if (o && n && o->is_number() && n->is_number()) {
                out = n->get<long long>() - o->get<long long>();
                return 1;
            }
            return -1;
        }
        if (int r = FindDelta(it.value(), key, out)) return r;
    }
    return 0;
}

Result Urchin(const Job& job, const Keys& k, std::string& err) {
    const http::Headers h{{L"X-API-Key", paths::Widen(k.urchin)}};
    auto r = http::Get("https://api.urchin.gg/v3/player/tags?player=" + job.uuid, h);
    std::vector<Tag> tags;
    if (r.status == 200) {
        auto j = json::parse(r.body, nullptr, false);
        const json* arr = Field(j, "tags");
        if (arr && arr->is_array()) {
            for (const auto& t : *arr) {
                std::string type = Str(t, "tag_type");
                if (type.empty()) continue;
                Tag tag;
                tag.source = "Urchin";
                tag.shortText = Initials(type);
                tag.label = Label(type);
                tag.reason = Str(t, "reason");
                tag.color = ColorFor(type);
                tags.push_back(std::move(tag));
            }
        }
    } else if (r.status != 404) {
        return FromStatus(r, err);
    }
    SetTags(job, "Urchin", std::move(tags));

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
    int a = FindDelta(*delta, "final_kills_bedwars", fk);
    int b = FindDelta(*delta, "final_deaths_bedwars", fd);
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
        auto j = json::parse(r.body, nullptr, false);
        const json* arr = Field(j, "tags");
        if (arr && arr->is_array()) {
            for (const auto& t : *arr) {
                std::string type = Str(t, "type");
                if (type.empty()) continue;
                Tag tag;
                tag.source = "Xadia";
                tag.shortText = type == "legit_sniper" ? "LS" : Initials(type);
                tag.label = Str(t, "label").empty() ? Label(type) : Str(t, "label");
                tag.reason = Str(t, "reason");
                tag.color = ParseHex(Str(t, "color"), ColorFor(type));
                const json* v = Field(t, "verified");
                tag.verified = !(v && v->is_boolean() && !v->get<bool>());  // null: type has no voting
                tags.push_back(std::move(tag));
            }
        }
    } else if (r.status != 404) {
        return FromStatus(r, err);
    }
    SetTags(job, "Xadia", std::move(tags));
    return Result::Ok;
}

// ---------- Watcher ----------

Result Watcher(const Job& job, const Keys& k, std::string& err) {
    auto r = http::Get("https://api.watchertag.com/api/v1/blacklist/name/" + job.name,
                       {{L"Authorization", L"Bearer " + paths::Widen(k.watcher)}});
    std::vector<Tag> tags;
    if (r.status == 200) {
        auto j = json::parse(r.body, nullptr, false);
        const json* listed = Field(j, "blacklisted");
        const json* entry = Field(j, "entry");
        if (listed && listed->is_boolean() && listed->get<bool>() && entry && entry->is_object() &&
            Undash(Str(*entry, "uuid")) == Undash(job.uuid)) {
            std::string type;
            const json* types = Field(*entry, "type");
            if (types && types->is_array() && !types->empty() && (*types)[0].is_string()) type = (*types)[0];
            bool evidenced = false;
            const json* status = Field(*entry, "status");
            if (status && status->is_array())
                for (const auto& s : *status) evidenced |= s.is_string() && s.get<std::string>() == "evidenced";
            Tag tag;
            tag.source = "Watcher";
            tag.shortText = type == "blatant" ? "BC" : type == "closet" ? "CC" : type.empty() ? "W" : Initials(type);
            tag.label = type == "blatant"  ? "Blatant cheater"
                        : type == "closet" ? "Closet cheater"
                        : type.empty()     ? "Blacklisted"
                                           : Label(type);
            tag.reason = Str(*entry, "detail");
            tag.color = type == "annoying" ? 0xFFFF55 : type == "sniper" ? 0xFFAA00 : 0xFF5555;
            tag.verified = evidenced;
            tags.push_back(std::move(tag));
        }
    } else if (r.status != 404) {
        return FromStatus(r, err);
    }
    SetTags(job, "Watcher", std::move(tags));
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
        err = "key refused (" + std::to_string(r.status) + "); ping and winstreak still work";
        return Result::Fail;
    }
    if (r.status == 404) return Result::Ok;
    if (r.status != 200) return FromStatus(r, err);
    auto j = json::parse(r.body, nullptr, false);
    const json* arr = Field(j, "tags");
    if (!arr || !arr->is_array()) return Result::Ok;
    for (const auto& t : *arr) {
        if (!t.is_object()) continue;
        Tag tag;
        tag.source = "Bordic";
        tag.shortText = Str(t, "text");
        if (tag.shortText.empty()) {
            // No text: use the icon, e.g. "mdi-alpha-s-circle" -> "S", "mdi-account-alert" -> "A".
            std::string icon = Str(t, "icon");
            if (icon.rfind("mdi-", 0) == 0) icon = icon.substr(4);
            if (icon.rfind("alpha-", 0) == 0 && icon.size() > 6) tag.shortText = std::string(1, (char)toupper((unsigned char)icon[6]));
            else if (!icon.empty()) tag.shortText = std::string(1, (char)toupper((unsigned char)icon[0]));
            else tag.shortText = "?";
        }
        tag.label = Str(t, "tooltip");
        if (tag.label.empty()) tag.label = tag.shortText;
        if (tag.shortText.size() > 12) tag.shortText = tag.shortText.substr(0, 12);

        // Each Bordic tag is one fact, told apart by its tooltip:
        //   "59ms"  "±7ms"                              ping: the PING column shows it, so dropped
        //   "19d"   "Playtime gap (ended 1mo8h ago)"    the account was away that long: shown, orange
        //   "EN"    "Alternative language: ENGLISH"     dropped (not wanted)
        //   "SL"    "Safelisted by System (8mo1w ago)"  shown, green
        // Anything else (blacklist marks) is a warning and can raise a notification.
        static const std::regex pingText(R"(^\d+ms$)");
        const std::string& tip = tag.label;
        if (std::regex_match(tag.shortText, pingText) || tip.rfind("\xC2\xB1", 0) == 0) continue;
        if (tip.rfind("Alternative language", 0) == 0) continue;
        const json* color = Field(t, "color");
        tag.color = color && color->is_number() ? (unsigned)color->get<double>() & 0xFFFFFF : 0xAAAAAA;
        if (tip.rfind("Safelisted", 0) == 0 || tag.shortText == "SL") {
            tag.color = 0x55FF55;
            tag.info = true;
            tag.legendText = "Safelisted";
        } else if (tip.rfind("Playtime gap", 0) == 0) {
            tag.color = 0xFFAA00;
            tag.info = true;
            tag.legendBadge = "19d";
            tag.legendText = "Playtime gap, how long the account was away";
        }
        out.push_back(std::move(tag));
    }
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
    auto r = http::Get("https://api.bordic.xyz/v3/player/profile?uuid=" + job.uuid);
    if (r.status == 404) return Result::Skip;  // Bordic has never seen this player
    if (r.status != 200) return FromStatus(r, err);
    auto j = json::parse(r.body, nullptr, false);
    const json* data = Field(j, "data");
    if (!data) {
        err = "profile reply has no data";
        return Result::Fail;
    }

    int avg = -1, lo = -1, hi = -1;
    std::string day;
    if (const json* days = Section(*data, "ping"); days && days->is_array() && !days->empty()) {
        const json& newest = (*days)[0];  // newest day first
        avg = Int(newest, "avg");
        lo = Int(newest, "min");
        hi = Int(newest, "max");
        day = Str(newest, "day");
    }
    int ws = -1;
    bool approx = true;
    if (const json* w = Section(*data, "winstreak")) {
        ws = Int(*w, "winstreak");
        const json* est = Field(*w, "estimated");
        approx = !(est && est->is_boolean() && !est->get<bool>());
    }

    // With a key, Bordic's Cubelify endpoint adds tags (which ones depends on the key's settings in Vega).
    std::vector<Tag> tags;
    Result result = Result::Ok;
    if (!k.bordic.empty() && !g_bordicKeyRefused) result = BordicTags(job, k, tags, err);

    stats::Update(job.name, [&](BedwarsStats& s) {
        if (s.uuid != job.uuid) return;
        if (result == Result::Ok) {
            std::erase_if(s.tags, [](const Tag& t) { return t.source == "Bordic"; });
            for (auto& t : tags) s.tags.push_back(std::move(t));
        }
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

Provider g_urchin{"Urchin", 600, [](const Keys& k) { return !k.urchin.empty(); }, Urchin, [](BedwarsStats& s) {
                      std::erase_if(s.tags, [](const Tag& t) { return t.source == "Urchin"; });
                      s.monthlyFinals = s.monthlyFinalDeaths = -1;
                  }};
Provider g_xadia{"Xadia", 550, [](const Keys& k) { return !k.xadia.empty(); }, Xadia,
                 [](BedwarsStats& s) { std::erase_if(s.tags, [](const Tag& t) { return t.source == "Xadia"; }); }};
Provider g_watcher{"Watcher", 1100, [](const Keys& k) { return !k.watcher.empty(); }, Watcher,
                   [](BedwarsStats& s) { std::erase_if(s.tags, [](const Tag& t) { return t.source == "Watcher"; }); }};
Provider g_bordic{"Bordic", 400, [](const Keys& k) { return k.bordicOn; }, Bordic, [](BedwarsStats& s) {
                      std::erase_if(s.tags, [](const Tag& t) { return t.source == "Bordic"; });
                      s.pingAvg = s.pingMin = s.pingMax = -1;
                      s.pingDay.clear();
                      if (!s.winstreakFromBordic) return;
                      s.winstreak = -1;
                      s.winstreakFromBordic = s.winstreakApprox = false;
                  }};
Provider* const g_all[] = {&g_urchin, &g_xadia, &g_watcher, &g_bordic};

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
        if (!p.active(keys)) continue;
        std::string err;
        const Result r = p.fetch(job, keys, err);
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
                p.queue.clear();
                break;
            }
        }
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

void Enqueue(const std::string& name, const std::string& uuid) {
    const Keys keys = CurrentKeys();
    for (Provider* p : g_all) {
        if (!p->active(keys)) continue;
        std::lock_guard lock(p->mu);
        if (p->badKey) continue;
        bool queued = false;
        for (const Job& j : p->queue) queued |= j.uuid == uuid;
        if (!queued) p->queue.push_back({name, uuid});
        p->cv.notify_one();
    }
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
        if (!p.active(next) || (!next.monthly && i == 0))
            for (const auto& [name, uuid] : players)
                stats::Update(name, [&](BedwarsStats& s) {
                    if (!p.active(next)) p.clear(s);
                    else s.monthlyFinals = s.monthlyFinalDeaths = -1;  // Urchin on, monthly off
                });
    }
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
