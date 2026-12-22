#include "notify.h"

#include <windows.h>

#include <deque>
#include <mutex>

#include "config.h"
#include "util/log.h"

namespace goose::notify {

namespace {
std::mutex g_mu;
std::deque<Item> g_items;
unsigned long long g_seq = 0;
constexpr size_t kMaxItems = 6;
constexpr unsigned long long kRepeatMs = 4000;
}  // namespace

const char* Name(Kind k) {
    switch (k) {
        case Kind::Party: return "Parties joining your lobby";
        case Kind::Tagged: return "Tagged players in your lobby";
        case Kind::Bed: return "Your bed destroyed";
        case Kind::Trap: return "Traps (yours set off, or you walked into one)";
        case Kind::Potion: return "Your potions running out";
        case Kind::Invite: return "Party invites";
        case Kind::OtherBed: return "Other teams' beds destroyed";
        case Kind::Item: return "Low arrows and Magic Milk";
        case Kind::Count: break;
    }
    return "?";
}

namespace {
void Add(Kind kind, const std::string& title, const std::string& body, unsigned color) {
    const unsigned long long now = GetTickCount64();
    std::lock_guard lock(g_mu);
    for (const auto& it : g_items)
        if (it.title == title && it.body == body && now - it.at < kRepeatMs) return;
    if (Cfg().notifySound) MessageBeep(MB_ICONASTERISK);  // plays on its own
    g_items.push_back({kind, title, body, color, now, ++g_seq});
    while (g_items.size() > kMaxItems) g_items.pop_front();
    GLOG("notify: %s - %s", title.c_str(), body.c_str());
}
}  // namespace

void Push(Kind kind, const std::string& title, const std::string& body, unsigned color) {
    // Config is written on the render thread; a torn read of a bool here is harmless.
    const int i = (int)kind;
    if (!Cfg().notifications || i < 0 || i >= (int)Kind::Count || !Cfg().notifyKinds[i]) return;
    Add(kind, title, body, color);
}

void PushAlways(const std::string& title, const std::string& body, unsigned color) { Add(Kind::Party, title, body, color); }

std::vector<Item> Active(unsigned long long now, unsigned long long lifeMs) {
    std::lock_guard lock(g_mu);
    // An item pushed by another thread after the caller read `now` can be newer than it.
    while (!g_items.empty() && g_items.front().at <= now && now - g_items.front().at > lifeMs) g_items.pop_front();
    return {g_items.begin(), g_items.end()};
}

}  // namespace goose::notify
