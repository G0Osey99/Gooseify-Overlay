#include "net/http.h"

#include <windows.h>
#include <winhttp.h>

#include <algorithm>
#include <cctype>

#include "util/paths.h"
#include "version.h"

namespace goose::http {

namespace {
struct Handle {
    HINTERNET h = nullptr;
    ~Handle() { if (h) WinHttpCloseHandle(h); }
};

HINTERNET Session() {
    static HINTERNET session = WinHttpOpen(paths::Widen("Gooseify/" GOOSE_VERSION " (Hypixel Bed Wars overlay)").c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                           WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    return session;
}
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

    // Replies come compressed and WinHTTP unpacks them (Windows 8.1 on; plain replies before that).
    DWORD decompress = WINHTTP_DECOMPRESSION_FLAG_ALL;
    WinHttpSetOption(req.h, WINHTTP_OPTION_DECOMPRESSION, &decompress, sizeof decompress);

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
