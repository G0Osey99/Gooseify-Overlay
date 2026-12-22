// Tests for http.cpp against a small server in this program: replies, headers, POST, a connection that drops
// halfway, and requests cut short for unloading. Windows only (WinHTTP), so it runs in CI. A few seconds.
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <atomic>
#include <cstdio>
#include <string>
#include <thread>

#include "net/http.h"

using namespace goose;

namespace {
int g_checks = 0, g_failed = 0;
#define CHECK(c) \
    do { \
        ++g_checks; \
        if (!(c)) ++g_failed, std::printf("%s:%d: failed: %s\n", __FILE__, __LINE__, #c); \
    } while (0)

std::atomic<int> g_waiting{0};  // requests for /slow and /stall that have come in

// Answers one request, by its path, and closes the connection.
void Answer(SOCKET s) {
    std::string in;
    char buf[2048];
    size_t head = std::string::npos, want = 0;
    while (head == std::string::npos || in.size() < head + 4 + want) {
        const int n = recv(s, buf, sizeof buf, 0);
        if (n <= 0) break;
        in.append(buf, (size_t)n);
        if (head == std::string::npos && (head = in.find("\r\n\r\n")) != std::string::npos)
            if (const size_t at = in.find("Content-Length: "); at < head) want = std::stoul(in.substr(at + 16));
    }
    const std::string path = in.substr(in.find(' ') + 1, in.find(' ', in.find(' ') + 1) - in.find(' ') - 1);
    auto reply = [&](const std::string& status, const std::string& headers, const std::string& body, size_t length) {
        const std::string out = "HTTP/1.1 " + status + "\r\n" + headers + "Content-Length: " + std::to_string(length) + "\r\nConnection: close\r\n\r\n" + body;
        send(s, out.data(), (int)out.size(), 0);
    };
    if (path == "/slow") {
        ++g_waiting;
        Sleep(6000);
    } else if (path == "/stall") {
        reply("200 OK", "", "{\"half\":", 500);
        ++g_waiting;
        Sleep(6000);
    } else if (path == "/half") {
        reply("200 OK", "", "{\"half\":", 500);
    } else if (path == "/packed") {  // "{}", which gzip makes longer
        const std::string gz("\x1f\x8b\x08\x00\x00\x00\x00\x00\x02\xff\xab\xae\x05\x00\x43\xbf\xa6\xa3\x02\x00\x00\x00", 22);
        reply("200 OK", "Content-Encoding: gzip\r\n", gz, gz.size());
    } else if (path == "/limited") {
        reply("429 Too Many Requests", "Retry-After:  7\r\nRateLimit-Remaining: 0\r\n", "wait", 4);
    } else {
        reply("200 OK", "", in, in.size());  // what was sent
    }
    shutdown(s, SD_SEND);
    closesocket(s);
}
}  // namespace

int main() {
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return 1;
    const SOCKET listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int size = sizeof addr;
    if (bind(listener, (sockaddr*)&addr, sizeof addr) != 0 || listen(listener, 8) != 0 || getsockname(listener, (sockaddr*)&addr, &size) != 0) {
        std::printf("couldn't start the test server (%d)\n", WSAGetLastError());
        return 1;
    }
    std::thread([listener] {
        for (SOCKET s; (s = accept(listener, nullptr, nullptr)) != INVALID_SOCKET;) std::thread(Answer, s).detach();
    }).detach();
    const std::string base = "http://127.0.0.1:" + std::to_string(ntohs(addr.sin_port));

    const auto got = http::Get(base + "/player?uuid=abc", {{L"API-Key", L"secret"}});
    CHECK(got.status == 200 && got.error.empty());
    CHECK(got.body.rfind("GET /player?uuid=abc HTTP/1.1\r\n", 0) == 0);
    CHECK(got.body.find("API-Key: secret\r\n") != std::string::npos);
    CHECK(got.body.find("User-Agent: Gooseify/") != std::string::npos);

    const auto posted = http::Post(base + "/players", "{\"uuids\":[]}");
    CHECK(posted.status == 200 && posted.body.rfind("POST /players", 0) == 0);
    CHECK(posted.body.find("Content-Type: application/json") != std::string::npos);
    CHECK(posted.body.size() > 12 && posted.body.substr(posted.body.size() - 12) == "{\"uuids\":[]}");

    const auto limited = http::Get(base + "/limited");
    CHECK(limited.status == 429 && limited.body == "wait");
    CHECK(limited.Header("retry-after") == "7" && limited.Header("RATELIMIT-REMAINING") == "0" && limited.Header("Other").empty());

    // Half a reply isn't one.
    const auto half = http::Get(base + "/half");
    CHECK(half.status == 0 && half.body.empty() && !half.error.empty());
    const auto packed = http::Get(base + "/packed");
    CHECK(packed.status == 200 && packed.body == "{}");
    CHECK(http::Get("not a url").status == 0);

    // Unloading: requests in progress end at once, before the reply and halfway through it, and none start after it.
    std::thread cancel([] {
        for (int i = 0; i < 150 && g_waiting < 2; ++i) Sleep(20);
        Sleep(100);
        http::Cancel();
    });
    const ULONGLONG before = GetTickCount64();
    http::Response stalled;
    std::thread other([&] { stalled = http::Get(base + "/stall"); });
    const auto cut = http::Get(base + "/slow");
    other.join();
    CHECK(g_waiting == 2 && stalled.status == 0 && !stalled.error.empty());
    CHECK(cut.status == 0 && !cut.error.empty());
    CHECK(GetTickCount64() - before < 4000);
    cancel.join();
    CHECK(http::Get(base + "/after").status == 0);
    http::Close();

    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    std::fflush(stdout);
    ExitProcess(g_failed ? 1 : 0);  // the server's threads are still waiting
}
