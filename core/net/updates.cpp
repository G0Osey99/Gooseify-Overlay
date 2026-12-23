#include "net/updates.h"

#include <windows.h>

#include <atomic>
#include <mutex>
#include <thread>

#include "net/http.h"
#include "util/crash.h"
#include "util/log.h"
#include "util/threads.h"
#include "version.h"

namespace goose::updates {

namespace {
std::thread g_thread;
std::mutex g_mu;
std::string g_found;
std::atomic<ULONGLONG> g_nextCheck{0};  // 0: one is running, or none ever was
}  // namespace

std::string Fetch(bool* ok) {
    const auto r = http::Get("https://api.github.com/repos/G0Osey99/Gooseify-Overlay/releases?per_page=20", {{L"Accept", L"application/vnd.github+json"}});
    if (ok) *ok = r.status == 200;
    if (r.status != 200) {
        GLOG("updates: GitHub didn't answer (status %d)", r.status);
        return {};
    }
    return Newer(GOOSE_VERSION, r.body);
}

void Start() {
    if (g_thread.joinable()) return;
    g_thread = std::thread([] {
        crash::InstallTerminateHandler();
        crash::Guard("update check", [] {
            bool ok = false;
            const std::string tag = Fetch(&ok);
            g_nextCheck = GetTickCount64() + (ok ? 24 * 60 : 5) * 60'000ull;
            if (!ok) return;  // what was found before still stands
            if (!tag.empty()) GLOG("updates: %s is out", tag.c_str());
            std::lock_guard lock(g_mu);
            g_found = tag;
        });
    });
    threads::Track(&g_thread);
}

void KeepChecking() {
    const ULONGLONG next = g_nextCheck;
    if (!next || GetTickCount64() < next) return;
    Stop();  // finished, or about to
    g_nextCheck = 0;
    Start();
}

void Stop() {
    if (g_thread.joinable()) g_thread.join();
}

std::string Found() {
    std::lock_guard lock(g_mu);
    return g_found;
}

}  // namespace goose::updates
