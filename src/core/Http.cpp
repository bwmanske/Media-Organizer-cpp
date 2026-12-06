#include "core/Http.h"

#include <winhttp.h>

namespace mo {

Url parseUrl(const std::wstring& url, bool allowHttp) {
    Url out;
    std::wstring rest;
    if (startsWith(url, L"https://")) {
        out.scheme = L"https";
        out.port = 443;
        rest = url.substr(8);
    } else if (allowHttp && startsWith(url, L"http://")) {
        out.scheme = L"http";
        out.port = 80;
        rest = url.substr(7);
    } else {
        return out;
    }
    const size_t slash = rest.find(L'/');
    std::wstring authority = slash == std::wstring::npos ? rest : rest.substr(0, slash);
    out.pathQuery = slash == std::wstring::npos ? L"/" : rest.substr(slash);
    const size_t colon = authority.find(L':');
    if (colon != std::wstring::npos) {
        out.host = authority.substr(0, colon);
        try { out.port = std::stoi(authority.substr(colon + 1)); }
        catch (...) { return out; }
    } else {
        out.host = authority;
    }
    out.valid = !out.host.empty();
    return out;
}

HttpClient::HttpClient(int timeoutSeconds)
    : timeoutMs_(std::max(1, timeoutSeconds) * 1000) {}

std::wstring HttpClient::urlEncode(const std::wstring& value) {
    std::wstring out;
    const std::string u8 = utf8FromWide(value);
    for (unsigned char ch : u8) {
        if (std::isalnum(ch) || ch == '-' || ch == '_' || ch == '.' || ch == '~')
            out += static_cast<wchar_t>(ch);
        else {
            wchar_t buf[4];
            std::swprintf(buf, 4, L"%%%02X", ch);
            out += buf;
        }
    }
    return out;
}

HttpResponse HttpClient::request(const wchar_t* verb, const std::wstring& url,
                                 const std::string* body,
                                 const std::map<std::wstring, std::wstring>& headers) {
    HttpResponse resp;
    const Url u = parseUrl(url, /*allowHttp=*/true);
    if (!u.valid) {
        resp.error = L"Invalid URL: " + url;
        return resp;
    }

    HINTERNET session = nullptr, connection = nullptr, request = nullptr;
    auto cleanup = [&] {
        if (request) WinHttpCloseHandle(request);
        if (connection) WinHttpCloseHandle(connection);
        if (session) WinHttpCloseHandle(session);
    };

    session = WinHttpOpen(L"MediaOrganizer/0.1", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                          WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) {
        resp.error = L"WinHttpOpen failed (" + std::to_wstring(GetLastError()) + L")";
        return resp;
    }
    WinHttpSetTimeouts(session, timeoutMs_, timeoutMs_, timeoutMs_, timeoutMs_);

    connection = WinHttpConnect(session, u.host.c_str(),
                                static_cast<INTERNET_PORT>(u.port), 0);
    if (!connection) {
        resp.error = L"WinHttpConnect failed (" + std::to_wstring(GetLastError()) + L")";
        cleanup();
        return resp;
    }

    request = WinHttpOpenRequest(connection, verb, u.pathQuery.c_str(), nullptr,
                                 WINHTTP_NO_REFERER,
                                 WINHTTP_DEFAULT_ACCEPT_TYPES,
                                 u.scheme == L"https" ? WINHTTP_FLAG_SECURE : 0);
    if (!request) {
        resp.error = L"WinHttpOpenRequest failed (" + std::to_wstring(GetLastError()) + L")";
        cleanup();
        return resp;
    }

    std::vector<std::wstring> headerLines;
    for (const auto& [name, value] : headers)
        headerLines.push_back(name + L": " + value);
    for (const auto& line : headerLines) {
        if (!WinHttpAddRequestHeaders(request, line.c_str(),
                                      static_cast<DWORD>(-1),
                                      WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE)) {
            resp.error = L"WinHttpAddRequestHeaders failed (" +
                         std::to_wstring(GetLastError()) + L")";
            cleanup();
            return resp;
        }
    }

    const BOOL sent = WinHttpSendRequest(
        request, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
        body ? const_cast<char*>(body->data()) : WINHTTP_NO_REQUEST_DATA,
        body ? static_cast<DWORD>(body->size()) : 0,
        body ? static_cast<DWORD>(body->size()) : 0,
        0);
    if (!sent) {
        resp.error = L"WinHttpSendRequest failed (" + std::to_wstring(GetLastError()) + L")";
        cleanup();
        return resp;
    }
    if (!WinHttpReceiveResponse(request, nullptr)) {
        resp.error = L"WinHttpReceiveResponse failed (" + std::to_wstring(GetLastError()) + L")";
        cleanup();
        return resp;
    }

    // WinHttpQueryHeaders takes the buffer size BY VALUE on input: passing 0
    // makes the call fail, which used to leave status 0 on every successful
    // response and break TVDB login, TMDB lookups and LLM reachability.
    DWORD status = 0, statusSize = sizeof(status);
    if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize,
                             WINHTTP_NO_HEADER_INDEX)) {
        resp.error = L"WinHttpQueryHeaders failed (" +
                     std::to_wstring(GetLastError()) + L")";
        cleanup();
        return resp;
    }
    resp.status = static_cast<int>(status);

    for (;;) {
        DWORD available = 0;
        if (!WinHttpQueryDataAvailable(request, &available)) break;
        if (available == 0) break;
        std::string chunk(available, '\0');
        DWORD read = 0;
        if (!WinHttpReadData(request, chunk.data(), available, &read)) break;
        chunk.resize(read);
        resp.body += chunk;
    }

    cleanup();
    return resp;
}

HttpResponse HttpClient::get(const std::wstring& url,
                             const std::map<std::wstring, std::wstring>& headers) {
    return request(L"GET", url, nullptr, headers);
}

HttpResponse HttpClient::postJson(const std::wstring& url, const std::string& bodyUtf8,
                                  const std::map<std::wstring, std::wstring>& headers) {
    auto h = headers;
    h[L"Content-Type"] = L"application/json";
    return request(L"POST", url, &bodyUtf8, h);
}

} // namespace mo
