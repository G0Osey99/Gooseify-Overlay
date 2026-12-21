#include "net/http.h"

#include <windows.h>
#include <winhttp.h>

#include "util/paths.h"

namespace goose::http {

namespace {
struct Handle {
    HINTERNET h = nullptr;
    ~Handle() { if (h) WinHttpCloseHandle(h); }
};

HINTERNET Session() {
    static HINTERNET session = WinHttpOpen(L"Gooseify/0.5 (Hypixel Bed Wars overlay)", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                           WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    return session;
}
}  // namespace

Response Get(const std::string& url, const Headers& headers) {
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

    Handle conn{WinHttpConnect(Session(), host, parts.nPort, 0)};
    Handle req{conn.h ? WinHttpOpenRequest(conn.h, L"GET", target.c_str(), nullptr, WINHTTP_NO_REFERER,
                                           WINHTTP_DEFAULT_ACCEPT_TYPES,
                                           parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0)
                         : nullptr};
    if (!req.h) {
        res.error = "connect failed";
        return res;
    }
    WinHttpSetTimeouts(req.h, 5000, 5000, 10000, 10000);

    std::wstring headerBlock;
    for (const auto& [k, v] : headers) headerBlock += k + L": " + v + L"\r\n";

    if (!WinHttpSendRequest(req.h, headerBlock.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headerBlock.c_str(),
                            headerBlock.empty() ? 0 : (DWORD)-1L, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(req.h, nullptr)) {
        res.error = "request failed (" + std::to_string(GetLastError()) + ")";
        return res;
    }

    DWORD status = 0, size = sizeof(status);
    WinHttpQueryHeaders(req.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                        &status, &size, WINHTTP_NO_HEADER_INDEX);
    res.status = (int)status;

    for (;;) {
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(req.h, &avail) || avail == 0) break;
        std::string chunk(avail, '\0');
        DWORD read = 0;
        if (!WinHttpReadData(req.h, chunk.data(), avail, &read) || read == 0) break;
        res.body.append(chunk.data(), read);
    }
    return res;
}

}  // namespace goose::http
