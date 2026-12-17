#include "core/PathSafety.h"

#include <algorithm>
#include <cwctype>
#include <regex>
#include <system_error>

namespace mo {

namespace fs = std::filesystem;

// Win32 refuses a path longer than 260 characters unless it carries the \\?\
// prefix, and MSVC's <filesystem> does not add that prefix itself. So every
// helper in this file that touches the filesystem adds it, using the API's own
// trigger: the configured max_path_length is a policy about what the organizer
// may *create* (checkPathLengths, and FileOps passing it to toLongPath), while
// reading a library must work whatever the depth of the folder it found a file
// in. Without this, deep folders are invisible: the scan enumerated the file,
// reported "Cannot stat", and left it out of the inventory.
std::wstring apiPath(const std::wstring& path) {
    return toLongPath(path, 260);
}

bool pathExists(const std::wstring& path) {
    std::error_code ec;
    return fs::exists(fs::path(apiPath(path)), ec);
}

bool isDirectory(const std::wstring& path) {
    std::error_code ec;
    return fs::is_directory(fs::path(apiPath(path)), ec);
}

bool createDirectories(const std::wstring& path) {
    std::error_code ec;
    fs::create_directories(fs::path(apiPath(path)), ec);
    return !ec || isDirectory(path);
}

bool deleteFile(const std::wstring& path) {
    std::error_code ec;
    return fs::remove(fs::path(apiPath(path)), ec) && !ec;
}

std::optional<long long> fileSizeOf(const std::wstring& path) {
    std::error_code ec;
    const auto sz = fs::file_size(fs::path(apiPath(path)), ec);
    if (ec) return std::nullopt;
    return static_cast<long long>(sz);
}

std::optional<double> fileMtimeOf(const std::wstring& path) {
    std::error_code ec;
    const auto t = fs::last_write_time(fs::path(apiPath(path)), ec);
    if (ec) return std::nullopt;
    // Convert to a POSIX-like epoch seconds value (only used for change
    // detection, like the Python mtime comparison).
    const auto scount = t.time_since_epoch().count();
    constexpr double filetimeTicksPerSec = 10000000.0;
    // Difference between 1601-01-01 (FILETIME epoch) and 1970-01-01.
    constexpr double toUnixEpoch = 11644473600.0;
    return static_cast<double>(scount) / filetimeTicksPerSec - toUnixEpoch;
}

std::wstring dirNameOf(const std::wstring& path) {
    return fs::path(path).parent_path().wstring();
}

std::wstring baseNameOf(const std::wstring& path) {
    return fs::path(path).filename().wstring();
}

std::wstring extLowerOf(const std::wstring& path) {
    std::wstring ext = fs::path(path).extension().wstring();
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
    return ext;
}

std::wstring joinPath(const std::wstring& a, const std::wstring& b) {
    if (a.empty()) return b;
    if (!a.empty() && (a.back() == L'\\' || a.back() == L'/')) return a + b;
    return a + L"\\" + b;
}

std::wstring toLongPath(const std::wstring& path, int maxPathLength) {
    // The \\?\ prefix is a Win32 API requirement, and the trigger is one less
    // than the number everyone quotes: MAX_PATH is 260 *including the terminating
    // NUL*, so a path of exactly 260 characters is already refused. Measured with
    // this program's own exe (which, unlike Python, has no longPathAware manifest,
    // so the limit applies to it): a file at 259 characters stats fine, one at
    // 260 fails with "Cannot stat", one at 261 fails until the prefix is added.
    // The same rule holds for a share: four files on \\192.168.1.3\Plex-K were
    // skipped, each path exactly 260 characters.
    // checkPathLengths handles the policy side, which is a separate question.
    const int trigger = std::min(maxPathLength, 259);
    if (static_cast<int>(path.size()) <= trigger) return path;
    if (startsWith(path, L"\\\\?\\")) return path;
    // Lexical absolute normalization (no filesystem access, mirrors
    // os.path.abspath).
    fs::path ap = fs::absolute(fs::path(path)).lexically_normal();
    std::wstring s = ap.wstring();
    while (!s.empty() && (s.back() == L'\\' || s.back() == L'/')) s.pop_back();
    if (startsWith(s, L"\\\\"))
        return L"\\\\?\\UNC\\" + s.substr(2); // UNC share
    return L"\\\\?\\" + s;
}

std::vector<std::wstring> checkPathLengths(const std::wstring& path,
                                           int maxPathLength, int maxNameLength) {
    std::vector<std::wstring> violations;
    const std::wstring probe = startsWith(path, L"\\\\?\\")
                                   ? path.substr(4) : path;
    if (static_cast<int>(probe.size()) > maxPathLength) {
        violations.push_back(L"full path is " + std::to_wstring(probe.size()) +
                             L" chars (limit " + std::to_wstring(maxPathLength) + L")");
    }
    for (const auto& part : fs::path(probe)) {
        const std::wstring s = part.wstring();
        if (s == L"\\" || s == L"/") continue;
        if (static_cast<int>(s.size()) > maxNameLength) {
            const std::wstring shown =
                s.size() <= 60 ? s : (s.substr(0, 57) + L"...");
            violations.push_back(L"name component '" + shown + L"' is " +
                                 std::to_wstring(s.size()) + L" chars (limit " +
                                 std::to_wstring(maxNameLength) + L")");
        }
    }
    return violations;
}

std::wstring shortenName(const std::wstring& name, int maxLen, bool keepExtension) {
    if (static_cast<int>(name.size()) <= maxLen) return name;
    if (!keepExtension) return name.substr(0, static_cast<size_t>(std::max(0, maxLen)));
    const std::wstring ext = fs::path(name).extension().wstring();
    const std::wstring stem = name.substr(0, name.size() - ext.size());
    const int stemBudget = maxLen - static_cast<int>(ext.size());
    if (stemBudget <= 0) return name.substr(0, static_cast<size_t>(std::max(0, maxLen)));
    return stem.substr(0, static_cast<size_t>(stemBudget)) + ext;
}

std::wstring sanitizeWindowsName(const std::wstring& name) {
    static const wchar_t* illegal = L"<>:\"/\\|?*";
    std::wstring out;
    for (wchar_t ch : name)
        if (!wcschr(illegal, ch)) out += ch;
    out = trimWs(out);
    while (!out.empty() && out.back() == L'.') out.pop_back();
    return out;
}

std::optional<int> yearFromDirs(const std::wstring& path) {
    static const std::wregex re(LR"((\((\d{4})\)))");
    const fs::path parent = fs::path(path).parent_path();
    std::vector<std::wstring> parts;
    for (const auto& part : parent) {
        std::wstring s = part.wstring();
        if (!s.empty() && s != L"\\" && s != L"/") parts.push_back(s);
    }
    // outermost -> innermost
    for (const auto& part : parts) {
        std::wsmatch m;
        if (std::regex_search(part, m, re)) {
            const int y = std::stoi(m[2].str());
            if (y >= 1900 && y <= 2100) return y;
        }
    }
    return std::nullopt;
}

std::optional<SeasonDirName> parseSeasonDirName(const std::wstring& dirname) {
    // The season is a small number or the four digits of the year that season
    // first aired (0.19.1) - the same two spellings the name parser reads, so a
    // folder the template wrote ("Tom And Jerry (1950) S1950 E14") is recognized
    // when the job looks for the season directory it already made.
    static const std::wregex re(
        LR"(^(.+?)\s*\((\d{4})\)\s*S(\d{1,2}|(?:19|20)\d{2})\s*E(\d{1,4})$)");
    std::wsmatch m;
    if (!std::regex_match(dirname, m, re)) return std::nullopt;
    SeasonDirName out;
    out.show = m[1].str();
    out.year = std::stoi(m[2].str());
    out.season = std::stoi(m[3].str());
    out.eps = std::stoi(m[4].str());
    return out;
}

std::wstring formatTemplate(const std::wstring& tmpl,
                            const std::vector<std::pair<std::wstring, std::wstring>>& vars) {
    std::wstring out;
    size_t i = 0;
    while (i < tmpl.size()) {
        if (tmpl[i] == L'{') {
            const size_t close = tmpl.find(L'}', i);
            if (close == std::wstring::npos) { out += tmpl[i++]; continue; }
            std::wstring key = tmpl.substr(i + 1, close - i - 1);
            int padWidth = 0;
            const size_t colon = key.find(L':');
            if (colon != std::wstring::npos) {
                const std::wstring fmt = key.substr(colon + 1);
                if (!fmt.empty() && fmt[0] == L'0')
                    padWidth = std::max(1, std::stoi(fmt.substr(1)));
                key = key.substr(0, colon);
            }
            std::wstring value;
            bool found = false;
            for (const auto& [k, v] : vars) {
                if (k == key) { value = v; found = true; break; }
            }
            if (!found) {
                out += tmpl.substr(i, close - i + 1);
            } else if (padWidth > 0) {
                // Zero-pad a non-negative integer value.
                bool numeric = !value.empty();
                for (wchar_t ch : value)
                    if (ch < L'0' || ch > L'9') { numeric = false; break; }
                if (numeric && static_cast<int>(value.size()) < padWidth)
                    value = std::wstring(padWidth - value.size(), L'0') + value;
                out += value;
            } else {
                out += value;
            }
            i = close + 1;
        } else {
            out += tmpl[i++];
        }
    }
    return out;
}

} // namespace mo
