#pragma once
#include <string>
#include <utility>
#include <vector>

namespace goose::http {

struct Response {
    int status = 0;  // 0 = network error
    std::string body;
    std::string error;
    std::vector<std::pair<std::string, std::string>> headers;  // as received
    // A response header's value, matched case-insensitively; "" if absent.
    std::string Header(const std::string& name) const;
};

using Headers = std::vector<std::pair<std::wstring, std::wstring>>;

// Blocking HTTPS GET. Call from worker threads only, never the render thread.
Response Get(const std::string& url, const Headers& headers = {});

}  // namespace goose::http
