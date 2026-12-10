#include "core/common.h"

#include <shlobj.h>   // SHGetFolderPathW, for the roaming application-data folder

#include <algorithm>
#include <chrono>
#include <cwchar>
#include <cctype>
#include <filesystem>

namespace mo {

std::wstring wideFromUtf8(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(),
                                      static_cast<int>(s.size()), nullptr, 0);
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()),
                        &out[0], n);
    return out;
}

std::string utf8FromWide(const std::wstring& s) {
    if (s.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, s.data(),
                                      static_cast<int>(s.size()),
                                      nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()),
                        &out[0], n, nullptr, nullptr);
    return out;
}

static wchar_t lowerCharAscii(wchar_t ch) {
    return (ch >= L'A' && ch <= L'Z') ? static_cast<wchar_t>(ch - L'A' + L'a') : ch;
}

std::wstring toLowerAscii(const std::wstring& s) {
    std::wstring out = s;
    for (auto& ch : out)
        ch = lowerCharAscii(ch);
    return out;
}

std::wstring trimWs(const std::wstring& s) {
    size_t b = 0, e = s.size();
    while (b < e && iswspace(s[b])) ++b;
    while (e > b && iswspace(s[e - 1])) --e;
    return s.substr(b, e - b);
}

std::vector<std::wstring> splitOn(const std::wstring& s, wchar_t delim) {
    std::vector<std::wstring> out;
    std::wstring cur;
    for (wchar_t ch : s) {
        if (ch == delim) { out.push_back(cur); cur.clear(); }
        else cur.push_back(ch);
    }
    out.push_back(cur);
    return out;
}

std::wstring joinWith(const std::vector<std::wstring>& parts, const std::wstring& sep) {
    std::wstring out;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i) out += sep;
        out += parts[i];
    }
    return out;
}

bool iequals(const std::wstring& a, const std::wstring& b) {
    return toLowerAscii(a) == toLowerAscii(b);
}

bool startsWith(const std::wstring& s, const std::wstring& prefix) {
    return s.size() >= prefix.size() && s.compare(0, prefix.size(), prefix) == 0;
}

bool containsCi(const std::wstring& hay, const std::wstring& needle) {
    return toLowerAscii(hay).find(toLowerAscii(needle)) != std::wstring::npos;
}

static bool isAlnumAscii(wchar_t ch) {
    return (ch >= L'a' && ch <= L'z') || (ch >= L'A' && ch <= L'Z') ||
           (ch >= L'0' && ch <= L'9');
}

bool wordContains(const std::wstring& textLower, const std::wstring& wordLower) {
    if (wordLower.empty()) return false;
    size_t pos = 0;
    while ((pos = textLower.find(wordLower, pos)) != std::wstring::npos) {
        const bool leftOk  = pos == 0 || !isAlnumAscii(textLower[pos - 1]);
        const size_t after = pos + wordLower.size();
        const bool rightOk = after >= textLower.size() || !isAlnumAscii(textLower[after]);
        if (leftOk && rightOk) return true;
        pos += 1;
    }
    return false;
}

int naturalCompare(const std::wstring& a, const std::wstring& b) {
    // Walk both strings side by side. Letters fold to ASCII lowercase and '\'
    // folds to '/' (the two spellings of the same path should not sort apart);
    // when both sides stand on a digit, the whole run is read as a number.
    size_t i = 0, j = 0;
    while (i < a.size() && j < b.size()) {
        wchar_t x = a[i], y = b[j];
        if (x == L'\\') x = L'/';
        if (y == L'\\') y = L'/';
        x = lowerCharAscii(x);
        y = lowerCharAscii(y);
        const bool digX = x >= L'0' && x <= L'9';
        const bool digY = y >= L'0' && y <= L'9';
        if (digX && digY) {
            size_t si = i, sj = j;
            while (si < a.size() && a[si] >= L'0' && a[si] <= L'9') ++si;
            while (sj < b.size() && b[sj] >= L'0' && b[sj] <= L'9') ++sj;
            // Compare the runs as numbers: drop the leading zeros, then the
            // digit count decides, then the digits themselves. No overflow.
            size_t zi = i, zj = j;
            while (zi + 1 < si && a[zi] == L'0') ++zi;
            while (zj + 1 < sj && b[zj] == L'0') ++zj;
            const size_t la = si - zi, lb = sj - zj;
            if (la != lb) return la < lb ? -1 : 1;
            const int d = a.compare(zi, la, b, zj, lb);
            if (d != 0) return d < 0 ? -1 : 1;
            i = si;
            j = sj;
            continue;
        }
        if (x != y) return x < y ? -1 : 1;
        ++i;
        ++j;
    }
    if (i < a.size()) return 1;
    if (j < b.size()) return -1;
    return 0;
}

std::wstring formatProgressText(double frac, long long done, long long total,
                                const std::wstring& label) {
    // Two decimals: on a 67,000 file scan the whole-number percentage sits still
    // for a minute at a time, which reads as a stalled job.
    auto percent = [](double f) {
        if (f < 0.0) f = 0.0;
        if (f > 1.0) f = 1.0; // a count that walked past a total that changed
        wchar_t buf[32];
        std::swprintf(buf, sizeof(buf) / sizeof(buf[0]), L"%.2f%%", f * 100.0);
        return std::wstring(buf);
    };
    if (total > 0)
        return percent(static_cast<double>(done) / static_cast<double>(total)) +
               L"  -  " + std::to_wstring(done) + L" of " + std::to_wstring(total) +
               L" complete";
    if (frac >= 0.0) return percent(frac);
    return label;
}

std::wstring formatProgressTextWithLabel(double frac, long long done, long long total,
                                         const std::wstring& label) {
    if (total <= 0 || label.empty()) return formatProgressText(frac, done, total, label);
    // A job that counts several phases in a row - TV organize counts 481 series
    // lookups and then 2950 files - jumps from one "N of N complete" back to
    // "0 of M", and the phase name is what makes that read as two phases rather
    // than a job that finished and restarted.
    return label + L"  -  " + formatProgressText(frac, done, total, label);
}

// ---------------------------------------------------------------------------
// Time
// ---------------------------------------------------------------------------
struct NowParts {
    std::tm tm{};
    long micros = 0;
};

static NowParts nowParts() {
    NowParts p;
    const auto now = std::chrono::system_clock::now();
    const auto us = std::chrono::duration_cast<std::chrono::microseconds>(
        now.time_since_epoch()) % 1000000;
    const std::time_t t = std::chrono::system_clock::to_time_t(now);
    localtime_s(&p.tm, &t);
    p.micros = static_cast<long>(us.count());
    return p;
}

std::string nowIso() {
    const NowParts p = nowParts();
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02d",
                  p.tm.tm_year + 1900, p.tm.tm_mon + 1, p.tm.tm_mday,
                  p.tm.tm_hour, p.tm.tm_min, p.tm.tm_sec);
    return buf;
}

std::string nowLogStamp() {
    const NowParts p = nowParts();
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d:%02d",
                  p.tm.tm_year + 1900, p.tm.tm_mon + 1, p.tm.tm_mday,
                  p.tm.tm_hour, p.tm.tm_min, p.tm.tm_sec);
    return buf;
}

std::wstring nowFileStamp() {
    const NowParts p = nowParts();
    wchar_t buf[48];
    std::swprintf(buf, sizeof(buf), L"%04d-%02d-%02d_%02d-%02d-%02d-%06ld",
                  p.tm.tm_year + 1900, p.tm.tm_mon + 1, p.tm.tm_mday,
                  p.tm.tm_hour, p.tm.tm_min, p.tm.tm_sec, p.micros);
    return buf;
}

std::wstring nowReportStamp() {
    const NowParts p = nowParts();
    wchar_t buf[32];
    std::swprintf(buf, sizeof(buf), L"%04d-%02d-%02d_%02d-%02d-%02d",
                  p.tm.tm_year + 1900, p.tm.tm_mon + 1, p.tm.tm_mday,
                  p.tm.tm_hour, p.tm.tm_min, p.tm.tm_sec);
    return buf;
}

// ---------------------------------------------------------------------------
// Media types
// ---------------------------------------------------------------------------
const wchar_t* mediaTypeName(MediaType t) {
    switch (t) {
        case TV:      return L"TV";
        case MOVIE:   return L"MOVIE";
        default:      return L"UNKNOWN";
    }
}

MediaType mediaTypeFromName(const std::wstring& name) {
    if (iequals(name, L"TV")) return TV;
    if (iequals(name, L"MOVIE")) return MOVIE;
    return UNKNOWN;
}

// ---------------------------------------------------------------------------
// Process helpers
// ---------------------------------------------------------------------------
std::wstring exeDir() {
    wchar_t buf[32768];
    GetModuleFileNameW(nullptr, buf, 32768);
    return std::filesystem::path(buf).parent_path().wstring();
}

} // namespace mo
