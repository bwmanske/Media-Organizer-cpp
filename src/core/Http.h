// src/core/Http.h - minimal HTTPS client (WinHTTP) for TVDB/TMDB/LLM calls
#pragma once

#include "core/common.h"

#include <map>
#include <string>

namespace mo {

struct HttpResponse {
    int status = 0;              // HTTP status; 0 = transport failure
    std::string body;            // UTF-8 response body
    std::wstring error;          // transport-level error text (if any)
    bool ok() const { return status >= 200 && status < 300; }
};

// Parses "https://host[:port]/path?query". https:// is mandatory by default.
struct Url {
    std::wstring scheme, host, pathQuery;
    int port = 443;
    bool valid = false;
};
Url parseUrl(const std::wstring& url, bool allowHttp = false);

class HttpClient {
public:
    // timeoutSeconds applies to connect + send + receive.
    explicit HttpClient(int timeoutSeconds = 15);

    HttpResponse get(const std::wstring& url,
                     const std::map<std::wstring, std::wstring>& headers = {});
    // body is UTF-8; Content-Type is application/json.
    HttpResponse postJson(const std::wstring& url, const std::string& bodyUtf8,
                          const std::map<std::wstring, std::wstring>& headers = {});

    static std::wstring urlEncode(const std::wstring& value);

private:
    HttpResponse request(const wchar_t* verb, const std::wstring& url,
                         const std::string* body,
                         const std::map<std::wstring, std::wstring>& headers);

    int timeoutMs_;
};

} // namespace mo
