#include "net/updates.h"

#include <windows.h>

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
}  // namespace

std::string Fetch(bool* ok) {
    const auto r = http::Get("https://api.github.com/repos/G0Osey99/Gooseify/releases?per_page=20", {{L"Accept", L"application/vnd.github+json"}});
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
            const std::string tag = Fetch();
            if (!tag.empty()) GLOG("updates: %s is out", tag.c_str());
            std::lock_guard lock(g_mu);
            g_found = tag;
        });
    });
    threads::Track(&g_thread);
}

void Stop() {
    if (g_thread.joinable()) g_thread.join();
}

std::string Found() {
    std::lock_guard lock(g_mu);
    return g_found;
}

}  // namespace goose::updates
