// src/core/PathIdentity.h - one canonical spelling for every library path
//
// Why this exists: an inventory row is found again by an exact string match on
// its path, and one library can be spelled many ways - by drive letter on one
// machine, by \\host\share, by IP, by host name with a DNS suffix, in any
// mixture of upper and lower case. Two spellings of one file mean two rows, and
// the duplicate job then reports the file as a duplicate of itself (measured:
// one 6-file folder written as \\192.168.1.3\Plex-K\... and
// \\BMANSKE-PLEX-PC\PLEX-K\... became 12 rows, and the duplicates job planned to
// quarantine 6 of them).
//
// A drive letter cannot be the identity - it belongs to one machine, and on this
// LAN K:\ here is a different volume from the Plex-K share that letter was named
// after. An IP cannot be it either, because they are handed out dynamically. The
// durable name is the share addressed by machine name: \\<host>\<share>\<rest>,
// where the share name already encodes which drive of that machine it is.
#pragma once

#include "core/common.h"

#include <functional>
#include <string>
#include <vector>

namespace mo {

struct Config;
class Database;
class Logger;

// Inputs for canonicalization. The defaults ask the operating system; tests
// inject their own answers so the rules can be checked offline.
struct PathIdentity {
    bool enabled = true;
    // A host ending in ".<suffix>" is the same host written without it, so
    // "\\server.lan\share" and "\\server\share" are one library.
    std::vector<std::wstring> dnsSuffixes;
    // What a numeric host (192.168.1.3, [fe80::1]) resolves to. An empty answer
    // means "DNS knew nothing" and the literal spelling is kept.
    std::function<std::wstring(const std::wstring&)> hostResolver;
    // The share a mapped drive letter stands for ("\\host\share"), empty when the
    // letter is a local volume. Remote roots written with a letter are otherwise
    // invisible to a machine that has no such letter.
    std::function<std::wstring(const std::wstring& root)> mappedRootResolver;
};

// The identity implied by this machine: the DNS suffixes its own adapters were
// given, a resolver that asks DNS for a numeric host's name, and the mapped
// drive table.
PathIdentity defaultPathIdentity();

// The identity rules, applied to one path:
//  - an extended-length prefix (\\?\ or \\?\UNC\, see apiPath()) is a calling
//    convention for the Win32 API, not part of a name: it is removed;
//  - repeated separators, "." segments and a trailing separator are removed;
//  - a share keeps the shape \\<host>\<share>\<rest> with the host lower-cased,
//    while the share and the folders below it keep their spelling: NTFS and SMB
//    are case-insensitive but case-preserving, and people read these paths in
//    the plan tables;
//  - a known DNS suffix is stripped from the host, and a numeric host becomes
//    its resolved name when DNS answers.
// A local path (C:\...) only gets the separator tidying. A bare letter means
// something on exactly one machine, and each machine keeps its own database
// next to the exe, so there is nothing to unify.
std::wstring canonicalPath(const std::wstring& path, const PathIdentity& id);

// True when the host part of a UNC path is an address rather than a name.
bool numericHostName(const std::wstring& host);

// The share a mapped drive letter stands for, with the rest of the path
// appended ("" when the root is not a remote mapping).
std::wstring remoteRootAsUnc(const std::wstring& root);

// Rewrites cfg.sourceDrives and cfg.plexDrives into canonical form: a remote
// root written as a mapped letter becomes the share it points at, spellings are
// unified, and a root that names a folder an earlier root already names is
// dropped instead of crawled twice. A folder listed as both unorganized and
// curated is read as curated, matching the way provenance is otherwise sticky.
// Returns how many roots were rewritten or dropped.
int canonicalizeRoots(Config& cfg, Logger& log, const PathIdentity& id);

// Re-points stored rows to the spelling the scan uses now, and removes rows that
// turn out to name one file twice. The prefix of a stored path that falls under
// a configured root is replaced by that root's canonical spelling, so a row
// found again by the next scan matches exactly; a row under no configured root
// only has its host folded. When one file is spelled two ways, the row holding
// more state (a parse, a hash, a move) survives and the other is deleted, and
// every deletion is logged.
struct RekeyResult {
    int rekeyed = 0;   // rows rewritten to the current spelling
    int removed = 0;   // rows deleted as second spellings of one file
};
RekeyResult rekeyStoredPaths(Database& db, Logger& log, const PathIdentity& id,
                             const std::vector<std::wstring>& roots);

// Both steps above with this machine's identity. Called once by the CLI and the
// GUI after the config and the database are open, before any job runs.
void applyPathIdentity(Config& cfg, Database& db, Logger& log);

} // namespace mo
