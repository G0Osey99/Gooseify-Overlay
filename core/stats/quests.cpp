#include "stats/quests.h"

#include <algorithm>
#include <chrono>
#include <ctime>
#include <mutex>

#include <nlohmann/json.hpp>

#include "net/http.h"
#include "util/log.h"

namespace goose::quests {

namespace {
struct Def {
    std::string id, name, description;
    bool weekly = false;
    std::vector<std::pair<std::string, int>> objectives;  // (id, target)
};

std::mutex g_mu;
std::vector<Def> g_defs;
bool g_defsLoaded = false;
long long g_defsTriedAt = 0;
View g_view;

// "Daily Quest: First Win of the Day" -> "First Win of the Day"
std::string ShortName(const std::string& name) {
    const size_t colon = name.find(": ");
    return colon == std::string::npos ? name : name.substr(colon + 2);
}

bool LoadDefs() {
    auto r = http::Get("https://api.hypixel.net/v2/resources/quests");  // public: no key needed
    if (r.status != 200) {
        GLOG("quests: resources request failed (%d)", r.status);
        return false;
    }
    auto j = nlohmann::json::parse(r.body, nullptr, false);
    if (!j.is_object() || !j.contains("quests") || !j["quests"].contains("bedwars") || !j["quests"]["bedwars"].is_array())
        return false;
    std::vector<Def> defs;
    for (const auto& q : j["quests"]["bedwars"]) {
        if (!q.is_object()) continue;
        Def d;
        d.id = q.value("id", "");
        d.name = ShortName(q.value("name", d.id));
        d.description = q.value("description", "");
        if (q.contains("requirements") && q["requirements"].is_array())
            for (const auto& req : q["requirements"])
                if (req.is_object() && req.value("type", "") == "WeeklyResetQuestRequirement") d.weekly = true;
        if (q.contains("objectives") && q["objectives"].is_array())
            for (const auto& o : q["objectives"])
                if (o.is_object()) d.objectives.emplace_back(o.value("id", ""), o.value("integer", 1));
        if (!d.id.empty()) defs.push_back(std::move(d));
    }
    std::stable_partition(defs.begin(), defs.end(), [](const Def& d) { return !d.weekly; });
    std::lock_guard lock(g_mu);
    g_defs = std::move(defs);
    g_defsLoaded = true;
    GLOG("quests: %d Bed Wars quests loaded", (int)g_defs.size());
    return true;
}

// Hypixel resets quests at midnight Eastern time: dailies every day, weeklies on Thursday night
// (so at the start of Friday). Returns that moment in Unix milliseconds.
long long ResetStartMs(bool weekly) {
    using namespace std::chrono;
    const auto now = system_clock::now();
    const year y = year_month_day{floor<days>(now)}.year();
    // US daylight saving: second Sunday of March 07:00 UTC to first Sunday of November 06:00 UTC.
    const sys_days dstStart = sys_days{y / March / Sunday[2]};
    const sys_days dstEnd = sys_days{y / November / Sunday[1]};
    const bool dst = now >= dstStart + hours(7) && now < dstEnd + hours(6);
    const auto offset = hours(dst ? -4 : -5);
    const auto local = now + offset;
    sys_days day{floor<days>(local)};
    if (weekly)
        while (weekday{day} != Friday) day -= days(1);
    const auto resetUtc = time_point_cast<milliseconds>(sys_time<milliseconds>(day) - offset);
    return resetUtc.time_since_epoch().count();
}

long long Number(const nlohmann::json& j) {
    return j.is_number() ? j.get<long long>() : 0;
}
}  // namespace

void Update(const std::string& playerQuestsJson) {
    bool loaded;
    {
        std::lock_guard lock(g_mu);
        loaded = g_defsLoaded;
    }
    const long long now = (long long)std::time(nullptr);
    if (!loaded && now - g_defsTriedAt >= 300) {  // retry every 5 minutes if Hypixel didn't answer
        g_defsTriedAt = now;
        loaded = LoadDefs();
    }
    if (!loaded) {
        std::lock_guard lock(g_mu);
        g_view.status = "couldn't load Hypixel's quest list";
        return;
    }

    const auto player = playerQuestsJson.empty() ? nlohmann::json::object()
                                                 : nlohmann::json::parse(playerQuestsJson, nullptr, false);
    const long long dailyStart = ResetStartMs(false), weeklyStart = ResetStartMs(true);
    std::lock_guard lock(g_mu);
    View v;
    v.ready = true;
    for (const auto& d : g_defs) {
        Quest q;
        q.name = d.name;
        q.description = d.description;
        q.weekly = d.weekly;
        for (const auto& [id, target] : d.objectives) q.target += target;
        const auto it = player.is_object() ? player.find(d.id) : player.end();
        if (player.is_object() && it != player.end() && it->is_object()) {
            const auto& entry = *it;
            if (entry.contains("active") && entry["active"].is_object()) {
                q.status = Quest::Status::Active;
                const auto& active = entry["active"];
                if (active.contains("objectives") && active["objectives"].is_object())
                    for (const auto& [id, target] : d.objectives)
                        if (active["objectives"].contains(id))
                            q.progress += (int)std::min<long long>(Number(active["objectives"][id]), target);
            }
            if (entry.contains("completions") && entry["completions"].is_array()) {
                long long last = 0;
                for (const auto& c : entry["completions"])
                    if (c.is_object() && c.contains("time")) last = std::max(last, Number(c["time"]));
                if (last >= (d.weekly ? weeklyStart : dailyStart) && q.status != Quest::Status::Active) {
                    q.status = Quest::Status::Done;
                    q.progress = q.target;
                }
            }
        }
        v.quests.push_back(std::move(q));
    }
    g_view = std::move(v);
}

View Get() {
    std::lock_guard lock(g_mu);
    return g_view;
}

}  // namespace goose::quests
