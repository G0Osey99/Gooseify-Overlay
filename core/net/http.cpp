#include "net/http.h"

#include <windows.h>
#include <winhttp.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <mutex>

#include "util/paths.h"
#include "version.h"

namespace goose::http {

namespace {
struct Handle {
    HINTERNET h = nullptr;
    ~Handle() { if (h) WinHttpCloseHandle(h); }
};

std::mutex g_mu;  // guards what follows, and what the callback writes in a Request
std::condition_variable g_cv;
bool g_cancelled = false;
HINTERNET g_session = nullptr;

// A request in WinHTTP's asynchronous mode, waited for here. Only that mode can be cut short safely: a
// request that a thread is blocked in mustn't be closed from another, so each thread closes its own.
struct Request {
    HINTERNET h = nullptr;
    std::string buffer;  // read into; WinHTTP may write to it until the handle is closed
    DWORD bytes = 0;     // ready, or read
    DWORD error = 0;

    explicit Request(HINTERNET request) : h(request) {
        if (!h) return;
        DWORD_PTR self = reinterpret_cast<DWORD_PTR>(this);
        const bool listening = WinHttpSetOption(h, WINHTTP_OPTION_CONTEXT_VALUE, &self, sizeof self) &&
                     WinHttpSetStatusCallback(h, Told, WINHTTP_CALLBACK_FLAG_ALL_COMPLETIONS | WINHTTP_CALLBACK_FLAG_HANDLES, 0) !=
                         WINHTTP_INVALID_STATUS_CALLBACK;
        if (listening) return;
        WinHttpCloseHandle(h);
        h = nullptr;
    }
    ~Request() {
        if (!h) return;
        WinHttpCloseHandle(h);
        std::unique_lock lock(g_mu);
        g_cv.wait(lock, [&] { return closed_; });  // the last WinHTTP says about it
    }
    Request(const Request&) = delete;
    Request& operator=(const Request&) = delete;

    // Starts one step and waits for it. False if it failed, or Gooseify is unloading.
    template <class F>
    bool Do(F start) {
        {
            std::lock_guard lock(g_mu);
            if (g_cancelled) return Fail(ERROR_CANCELLED);
            done_ = false;
            error = 0;
        }
        if (!start()) return Fail(GetLastError());  // without g_mu: the callback may run in here
        std::unique_lock lock(g_mu);
        // WinHTTP's own timeouts come well before this one.
        if (!g_cv.wait_for(lock, std::chrono::seconds(60), [&] { return done_ || g_cancelled; })) return Fail(ERROR_TIMEOUT);
        if (!done_) return Fail(ERROR_CANCELLED);
        return error == 0;
    }

private:
    bool done_ = false, closed_ = false;

    bool Fail(DWORD why) {
        error = why;
        return false;
    }
    static void CALLBACK Told(HINTERNET, DWORD_PTR context, DWORD status, LPVOID info, DWORD length) {
        auto* r = reinterpret_cast<Request*>(context);
        if (!r) return;
        std::lock_guard lock(g_mu);
        switch (status) {
        case WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE:
        case WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE: break;
        case WINHTTP_CALLBACK_STATUS_DATA_AVAILABLE: r->bytes = *static_cast<DWORD*>(info); break;
        case WINHTTP_CALLBACK_STATUS_READ_COMPLETE: r->bytes = length; break;
        case WINHTTP_CALLBACK_STATUS_REQUEST_ERROR: r->error = static_cast<WINHTTP_ASYNC_RESULT*>(info)->dwError; break;
        case WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING: r->closed_ = true; break;
        default: return;
        }
        r->done_ = true;
        g_cv.notify_all();
    }
};

HINTERNET Session() {
    std::lock_guard lock(g_mu);
    if (!g_session && !g_cancelled) g_session = WinHttpOpen(paths::Widen("Gooseify/" GOOSE_VERSION " (Hypixel Bed Wars overlay)").c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                           WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, WINHTTP_FLAG_ASYNC);
    return g_session;
}

Response Send(const wchar_t* method, const std::string& url, const std::string& body, const Headers& headers);
}  // namespace

std::string Response::Header(const std::string& name) const {
    auto lower = [](std::string s) {
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)std::tolower(c); });
        return s;
    };
    const std::string want = lower(name);
    for (const auto& [k, v] : headers)
        if (lower(k) == want) return v;
    return {};
}

Response Get(const std::string& url, const Headers& headers) { return Send(L"GET", url, "", headers); }

Response Post(const std::string& url, const std::string& json, const Headers& headers) {
    Headers all = headers;
    all.emplace_back(L"Content-Type", L"application/json");
    return Send(L"POST", url, json, all);
}

void Cancel() {
    std::lock_guard lock(g_mu);
    g_cancelled = true;
    g_cv.notify_all();
}

void Close() {
    Sleep(100);  // a WinHTTP thread may still be on its way out of our callback
    std::lock_guard lock(g_mu);
    if (g_session) WinHttpCloseHandle(g_session);
    g_session = nullptr;
}

namespace {
Response Send(const wchar_t* method, const std::string& url, const std::string& body, const Headers& headers) {
    Response res;
    std::wstring wurl = paths::Widen(url);

    URL_COMPONENTS parts{};
    parts.dwStructSize = sizeof(parts);
    wchar_t host[256]{}, path[2048]{};
    parts.lpszHostName = host;
    parts.dwHostNameLength = 256;
    parts.lpszUrlPath = path;
    parts.dwUrlPathLength = 2048;
    wchar_t extra[2048]{};
    parts.lpszExtraInfo = extra;
    parts.dwExtraInfoLength = 2048;
    if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &parts)) {
        res.error = "bad url";
        return res;
    }
    std::wstring target = std::wstring(path) + extra;

    std::wstring headerBlock;
    for (const auto& [k, v] : headers) headerBlock += k + L": " + v + L"\r\n";

    Handle conn{WinHttpConnect(Session(), host, parts.nPort, 0)};
    Request req{conn.h ? WinHttpOpenRequest(conn.h, method, target.c_str(), nullptr, WINHTTP_NO_REFERER,
                                           WINHTTP_DEFAULT_ACCEPT_TYPES,
                                           parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0)
                         : nullptr};
    if (!req.h) {
        res.error = "connect failed";
        return res;
    }
    // WinHTTP takes the headers along to wherever it's sent on to, and one of them may be a key.
    if (std::any_of(headers.begin(), headers.end(), [](const auto& h) { return h.first != L"Accept" && h.first != L"Content-Type"; })) {
        DWORD stay = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
        WinHttpSetOption(req.h, WINHTTP_OPTION_REDIRECT_POLICY, &stay, sizeof stay);
    }
    WinHttpSetTimeouts(req.h, 5000, 5000, 10000, 10000);

    // Replies come compressed and WinHTTP unpacks them (Windows 8.1 on; plain replies before that).
    DWORD decompress = WINHTTP_DECOMPRESSION_FLAG_ALL;
    WinHttpSetOption(req.h, WINHTTP_OPTION_DECOMPRESSION, &decompress, sizeof decompress);

    if (!req.Do([&] {
            return WinHttpSendRequest(req.h, headerBlock.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headerBlock.c_str(),
                                      headerBlock.empty() ? 0 : (DWORD)-1L,
                                      body.empty() ? WINHTTP_NO_REQUEST_DATA : (LPVOID)body.data(), (DWORD)body.size(), (DWORD)body.size(),
                                      reinterpret_cast<DWORD_PTR>(&req));
        }) ||
        !req.Do([&] { return WinHttpReceiveResponse(req.h, nullptr); })) {
        res.error = "request failed (" + std::to_string(req.error) + ")";
        return res;
    }

    DWORD status = 0, size = sizeof(status);
    WinHttpQueryHeaders(req.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                        &status, &size, WINHTTP_NO_HEADER_INDEX);
    res.status = (int)status;

    DWORD headerBytes = 0;
    WinHttpQueryHeaders(req.h, WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX, WINHTTP_NO_OUTPUT_BUFFER,
                        &headerBytes, WINHTTP_NO_HEADER_INDEX);
    if (headerBytes > 0) {
        std::wstring raw(headerBytes / sizeof(wchar_t), L'\0');
        if (WinHttpQueryHeaders(req.h, WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX, raw.data(),
                                &headerBytes, WINHTTP_NO_HEADER_INDEX)) {
            const std::string text = paths::Narrow(raw.c_str());
            size_t start = text.find("\r\n");  // skip the status line
            while (start != std::string::npos && start + 2 < text.size()) {
                start += 2;
                const size_t end = text.find("\r\n", start);
                const std::string line = text.substr(start, end == std::string::npos ? std::string::npos : end - start);
                if (const size_t colon = line.find(':'); colon != std::string::npos) {
                    size_t v = colon + 1;
                    while (v < line.size() && line[v] == ' ') ++v;
                    res.headers.emplace_back(line.substr(0, colon), line.substr(v));
                }
                start = end;
            }
        }
    }

    // The connection dropped: half a reply isn't one.
    auto cut = [&] {
        Response failed;
        failed.error = "connection lost (" + std::to_string(req.error) + ")";
        return failed;
    };
    for (;;) {
        if (!req.Do([&] { return WinHttpQueryDataAvailable(req.h, nullptr); })) return cut();
        if (req.bytes == 0) break;
        req.buffer.resize(req.bytes);
        if (!req.Do([&] { return WinHttpReadData(req.h, req.buffer.data(), (DWORD)req.buffer.size(), nullptr); })) return cut();
        if (req.bytes == 0) break;
        res.body.append(req.buffer.data(), req.bytes);
    }
    // To WinHTTP, a server that hangs up early has finished. (The length is that of the packed reply, if it was.)
    if (const auto length = res.Header("Content-Length"); !length.empty() && res.Header("Content-Encoding").empty() &&
                                                          res.body.size() < std::strtoull(length.c_str(), nullptr, 10))
        return cut();
    return res;
}
}  // namespace

}  // namespace goose::http
