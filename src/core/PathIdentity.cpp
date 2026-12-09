// src/core/PathIdentity.cpp - see PathIdentity.h for the rules and why they exist
#include <winsock2.h>   // before windows.h, which common.h pulls in
#include <ws2tcpip.h>
#include <iphlpapi.h>

#include "core/PathIdentity.h"

#include "core/Config.h"
#include "core/Database.h"
#include "core/Logger.h"

#include <algorithm>
#include <map>
#include <vector>

namespace mo {

namespace {

// Path segments, with empty and "." segments dropped and forward slashes
// accepted as separators. ".." is deliberately left alone: resolving it means
// asking the file system, and these paths are inventory keys, not paths being
// opened right now.
std::vector<std::wstring> cleanParts(const std::wstring& s) {
    std::vector<std::wstring> out;
    for (const auto& piece : splitOn(s, L'\\'))
        for (const auto& part : splitOn(piece, L'/'))
            if (!part.empty() && part != L".") out.push_back(part);
    return out;
}

bool endsWithCi(const std::wstring& s, const std::wstring& suffix) {
    return !suffix.empty() && s.size() > suffix.size() &&
           iequals(s.substr(s.size() - suffix.size()), suffix);
}

std::wstring stripSuffix(const std::wstring& host,
                         const std::vector<std::wstring>& suffixes) {
    for (const auto& sfx : suffixes)
        if (endsWithCi(host, L"." + sfx))
            return host.substr(0, host.size() - sfx.size() - 1);
    return host;
}

// How far along a row is in the lifecycle, so that when one file turns out to be
// spelled two ways the row that knows more is the one that survives.
int stateRank(const std::wstring& st) {
    if (st == status::MOVED || st == status::PLANNED) return 5;
    if (st == status::QUARANTINED || st == status::RESOLVED) return 4;
    if (st == status::PARSED) return 3;
    if (st == status::NEEDS_REVIEW) return 2;
    if (st == status::SCANNED) return 1;
    return 0;
}

// True when `path` is inside `root` (case-insensitive, on separator edges).
bool underRoot(const std::wstring& path, const std::wstring& root) {
    if (path.size() < root.size() || !iequals(path.substr(0, root.size()), root))
        return false;
    return path.size() == root.size() || path[root.size()] == L'\\';
}

} // namespace

bool numericHostName(const std::wstring& host) {
    if (host.find(L':') != std::wstring::npos) return true;      // IPv6 literal
    if (host.find(L'.') == std::wstring::npos) return false;
    return std::all_of(host.begin(), host.end(), [](wchar_t c) {
        return c == L'.' || (c >= L'0' && c <= L'9');
    });
}

std::wstring canonicalPath(const std::wstring& path, const PathIdentity& id) {
    if (!id.enabled || path.empty()) return path;
    std::wstring p = path;

    // The extended-length prefix the Win32 API needs past MAX_PATH is not part
    // of the name (see apiPath() in PathSafety.h).
    if (startsWith(p, L"\\\\?\\")) {
        if (startsWith(p, L"\\\\?\\UNC\\")) p = L"\\\\" + p.substr(8);
        else p = p.substr(4);
    }

    if (startsWith(p, L"\\\\")) {
        // \\<host>\<share>\<rest>: only the host is folded to lower case.
        const size_t endOfHost = p.find_first_of(L"\\/", 2);
        std::wstring host = toLowerAscii(endOfHost == std::wstring::npos
                                            ? p.substr(2) : p.substr(2, endOfHost - 2));
        const std::wstring tail = endOfHost == std::wstring::npos ? L"" : p.substr(endOfHost);
        host = stripSuffix(host, id.dnsSuffixes);
        if (numericHostName(host) && id.hostResolver) {
            const std::wstring name = toLowerAscii(id.hostResolver(host));
            if (!name.empty()) host = stripSuffix(name, id.dnsSuffixes);
        }
        std::wstring out = L"\\\\" + host;
        for (const auto& part : cleanParts(tail)) out += L"\\" + part;
        return out;
    }

    if (p.size() >= 2 && p[1] == L':') {
        // A volume on this machine: the letter is meaningless to another one, so
        // it stays and only the separators are tidied.
        const std::wstring drive = p.substr(0, 2);
        const auto parts = cleanParts(p.size() > 2 ? p.substr(2) : L"");
        return parts.empty() ? drive + L"\\" : drive + L"\\" + joinWith(parts, L"\\");
    }

    const auto parts = cleanParts(p);   // relative: tidy the separators only
    return parts.empty() ? p : joinWith(parts, L"\\");
}

std::wstring remoteRootAsUnc(const std::wstring& root) {
    if (root.size() < 2 || root[1] != L':') return L"";
    const std::wstring drive = root.substr(0, 2) + L"\\";
    if (GetDriveTypeW(drive.c_str()) != DRIVE_REMOTE) return L"";
    // WNetGetConnection wants the device name as "X:" - a trailing backslash is
    // not part of it.
    WCHAR share[4096];
    DWORD chars = ARRAYSIZE(share);
    const DWORD err = WNetGetConnectionW(root.substr(0, 2).c_str(), share, &chars);
    if (err != NO_ERROR || chars == 0) return L"";
    std::wstring out = share;
    for (const auto& part : cleanParts(root.size() > 3 ? root.substr(3) : L""))
        out += L"\\" + part;
    return out;
}

std::wstring resolveHostName(const std::wstring& host) {
    static const bool wsaReady = [] {
        WSADATA data;
        return WSAStartup(MAKEWORD(2, 2), &data) == 0;
    }();
    if (!wsaReady) return L"";

    const std::string narrow = utf8FromWide(host);
    sockaddr_in v4{};
    sockaddr_in6 v6{};
    sockaddr* sa = nullptr;
    int len = 0;
    if (host.find(L':') == std::wstring::npos) {
        v4.sin_family = AF_INET;
        if (inet_pton(AF_INET, narrow.c_str(), &v4.sin_addr) != 1) return L"";
        sa = reinterpret_cast<sockaddr*>(&v4);
        len = static_cast<int>(sizeof(v4));
    } else {
        v6.sin6_family = AF_INET6;
        if (inet_pton(AF_INET6, narrow.c_str(), &v6.sin6_addr) != 1) return L"";
        sa = reinterpret_cast<sockaddr*>(&v6);
        len = static_cast<int>(sizeof(v6));
    }
    // The project uses the explicit-W Win32 entry points everywhere else, and
    // this target does not define UNICODE, so getnameinfo is the ANSI form here.
    char node[NI_MAXHOST] = {};
    if (getnameinfo(sa, len, node, NI_MAXHOST, nullptr, 0, 0) != 0) return L"";
    return wideFromUtf8(node);
}

PathIdentity defaultPathIdentity() {
    PathIdentity id;
    // The suffix each of this machine's adapters was handed (a plain DHCP LAN has
    // one even with no domain), so the same server written with and without it is
    // recognized as one machine.
    ULONG bytes = 0;
    const ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST |
                        GAA_FLAG_SKIP_DNS_SERVER;
    if (GetAdaptersAddresses(AF_UNSPEC, flags, nullptr, nullptr, &bytes) == ERROR_BUFFER_OVERFLOW
        && bytes > 0) {
        std::vector<UCHAR> mem(bytes);
        auto* adapters = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(mem.data());
        if (GetAdaptersAddresses(AF_UNSPEC, flags, nullptr, adapters, &bytes) == NO_ERROR) {
            for (auto* a = adapters; a; a = a->Next) {
                const std::wstring suffix = toLowerAscii(a->DnsSuffix);
                if (!suffix.empty()
                    && std::find(id.dnsSuffixes.begin(), id.dnsSuffixes.end(), suffix)
                           == id.dnsSuffixes.end())
                    id.dnsSuffixes.push_back(suffix);
            }
        }
    }
    id.hostResolver = [](const std::wstring& host) {
        // One answer per numeric host per run: a config may name one server in
        // several roots, and a reverse lookup that misses costs seconds.
        static std::map<std::wstring, std::wstring> cache;
        const auto it = cache.find(host);
        if (it != cache.end()) return it->second;
        const std::wstring name = resolveHostName(host);
        cache.emplace(host, name);
        return name;
    };
    id.mappedRootResolver = [](const std::wstring& root) { return remoteRootAsUnc(root); };
    return id;
}

int canonicalizeRoots(Config& cfg, Logger& log, const PathIdentity& id) {
    if (!id.enabled) return 0;
    int changed = 0;

    auto fixList = [&](std::vector<std::wstring>& roots, const wchar_t* label) {
        std::vector<std::wstring> out;
        for (const auto& raw : roots) {
            std::wstring mapped;
            if (id.mappedRootResolver) mapped = id.mappedRootResolver(raw);
            std::wstring root = canonicalPath(mapped.empty() ? raw : mapped, id);
            bool duplicate = false;
            for (const auto& kept : out) {
                if (!iequals(kept, root)) continue;
                duplicate = true;
                log.warning(L"[PATH] A " + std::wstring(label) +
                            L" root names a folder that is already crawled, skipping it:"
                            L"\n         " + raw + L"\n         same as " + kept);
                break;
            }
            if (duplicate) { ++changed; continue; }
            if (root != raw) {
                log.info(L"[PATH] " + std::wstring(label) +
                         L" root written canonically: " + raw + L" -> " + root +
                         (mapped.empty() ? L"" : L"  (mapped drive resolved)"));
                ++changed;
            }
            out.push_back(root);
        }
        roots.swap(out);
    };

    fixList(cfg.sourceDrives, L"source");
    fixList(cfg.plexDrives, L"plex");

    // One folder cannot be both the unorganized pile and the curated library. The
    // curated reading wins, the same way provenance is sticky elsewhere.
    for (auto it = cfg.sourceDrives.begin(); it != cfg.sourceDrives.end();) {
        bool inPlex = false;
        for (const auto& plex : cfg.plexDrives)
            if (iequals(plex, *it)) { inPlex = true; break; }
        if (inPlex) {
            log.warning(L"[PATH] A root is listed as both unorganized and curated; "
                        L"reading it as curated: " + *it);
            it = cfg.sourceDrives.erase(it);
            ++changed;
        } else {
            ++it;
        }
    }
    return changed;
}

RekeyResult rekeyStoredPaths(Database& db, Logger& log, const PathIdentity& id,
                             const std::vector<std::wstring>& roots) {
    RekeyResult res;
    if (!id.enabled || !db.isOpen()) return res;

    // The roots a scan would crawl today, deepest first, so a row inside two
    // nested roots is written with the deeper one.
    std::vector<std::wstring> canonRoots;
    for (const auto& raw : roots) {
        std::wstring mapped;
        if (id.mappedRootResolver) mapped = id.mappedRootResolver(raw);
        const std::wstring root = canonicalPath(mapped.empty() ? raw : mapped, id);
        if (!root.empty()) canonRoots.push_back(root);
    }
    std::sort(canonRoots.begin(), canonRoots.end(),
              [](const std::wstring& a, const std::wstring& b) { return a.size() > b.size(); });

    // The spelling this row would be crawled with now. Below a configured root
    // the folders came from a directory listing, so they already carry the
    // server's own spelling; only the root part is replaced. A row under no
    // configured root (its root is gone from the config) keeps its own path and
    // only has its host folded, and its stored root is left alone: guessing a
    // root from a file's parent folder would invent provenance.
    auto asCrawled = [&](const std::wstring& path, const std::wstring& storedRoot,
                         std::wstring* rootOut) {
        const std::wstring canon = canonicalPath(path, id);
        for (const auto& root : canonRoots) {
            if (!underRoot(canon, root)) continue;
            if (rootOut) *rootOut = root;
            return root + canon.substr(root.size());
        }
        if (rootOut) *rootOut = canonicalPath(storedRoot, id);
        return canon;
    };

    const std::vector<Database::PathRow> rows = db.allPathRows();
    // One row per file, keyed case-insensitively: everything in one group is one
    // file written several ways.
    std::map<std::wstring, std::vector<const Database::PathRow*>> groups;
    for (const auto& row : rows)
        groups[toLowerAscii(asCrawled(row.path, row.root, nullptr))].push_back(&row);

    db.exec("BEGIN");
    for (const auto& entry : groups) {
        const Database::PathRow* keeper = nullptr;
        for (const auto* row : entry.second) {
            if (!keeper) { keeper = row; continue; }
            const int a = stateRank(row->status), b = stateRank(keeper->status);
            const bool better = a > b
                || (a == b && row->hash.size() > keeper->hash.size())
                || (a == b && row->hash.size() == keeper->hash.size() && row->size > keeper->size)
                || (a == b && row->hash.size() == keeper->hash.size()
                    && row->size == keeper->size && row->id < keeper->id);
            if (better) keeper = row;
        }
        for (const auto* row : entry.second) {
            if (row == keeper) continue;
            if (db.deleteFileRow(row->id)) {
                ++res.removed;
                log.warning(L"[PATH] One file was inventoried under two spellings; keeping "
                            L"the row that knows more:"
                            L"\n         kept    " + keeper->path +
                            L"\n         dropped " + row->path);
            }
        }
        std::wstring root;
        const std::wstring crawled = asCrawled(keeper->path, keeper->root, &root);
        if (keeper->path != crawled || keeper->root != root) {
            if (db.setFilePath(keeper->id, crawled, root)) ++res.rekeyed;
            else log.error(L"[PATH] Could not re-key inventory row " +
                           std::to_wstring(keeper->id) + L": " + keeper->path);
        }
    }
    db.exec("COMMIT");

    if (res.rekeyed || res.removed) {
        log.info(L"[PATH] Inventory keyed to one spelling: " +
                 std::to_wstring(res.rekeyed) + L" row(s) re-written, " +
                 std::to_wstring(res.removed) + L" second spelling(s) removed.");
    }
    return res;
}

void applyPathIdentity(Config& cfg, Database& db, Logger& log) {
    if (!cfg.normalizePaths) {
        log.info(L"[PATH] Path canonicalization is switched off (normalize_paths): "
                 L"library paths are used exactly as written.");
        return;
    }
    const PathIdentity id = defaultPathIdentity();
    canonicalizeRoots(cfg, log, id);
    std::vector<std::wstring> roots = cfg.sourceDrives;
    roots.insert(roots.end(), cfg.plexDrives.begin(), cfg.plexDrives.end());
    rekeyStoredPaths(db, log, id, roots);
}

} // namespace mo
