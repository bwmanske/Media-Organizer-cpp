// tests/test_identity.cpp - one canonical spelling per library path
//
// The rules are checked offline: the identity object carries the DNS suffixes and
// the answers a name lookup would give, so no test depends on this LAN.
#include "harness.h"

#include "core/Config.h"
#include "core/Database.h"
#include "core/Logger.h"
#include "core/PathIdentity.h"

#include <filesystem>

using namespace mo;
namespace fs = std::filesystem;

namespace {

PathIdentity fixedIdentity() {
    PathIdentity id;
    id.dnsSuffixes = { L"lan" };
    // What 192.168.1.3 answers on the LAN it was measured on.
    id.hostResolver = [](const std::wstring& host) -> std::wstring {
        return host == L"192.168.1.3" ? L"BMANSKE-PLEX-PC.lan" : L"";
    };
    return id;
}

long long insertRow(Database& db, const std::wstring& root, const std::wstring& path,
                    const std::wstring& status, const std::wstring& hash,
                    long long size) {
    ScanRecord rec;
    rec.driveRoot = root;
    rec.filePath = path;
    rec.fileSize = size;
    rec.fileMtime = 1700000000.0;
    rec.mediaType = L"MOVIE";
    rec.parsedTitle = L"Archer";
    rec.status = status;
    rec.quickHash = hash;
    return db.upsertScannedFile(rec);
}

std::vector<std::wstring> pathsIn(Database& db) {
    std::vector<std::wstring> out;
    for (const auto& row : db.allPathRows()) out.push_back(row.path);
    return out;
}

void t_canonical_rules() {
    BEGIN_TEST("canonical path rules");
    const PathIdentity id = fixedIdentity();

    // Only the host is folded: people read these paths in the plan tables, and
    // SMB/NTFS are case-insensitive but case-preserving.
    CHECK_W(canonicalPath(L"\\\\BMANSKE-PLEX-PC\\Plex-K\\Overflow", id),
            L"\\\\bmanske-plex-pc\\Plex-K\\Overflow");
    // The DNS suffix the LAN hands out is not part of the machine's name.
    CHECK_W(canonicalPath(L"\\\\BMANSKE-PLEX-PC.lan\\Plex-K", id), L"\\\\bmanske-plex-pc\\Plex-K");
    // A dynamic address becomes the machine's name; the share name is what says
    // which drive of that machine it is.
    CHECK_W(canonicalPath(L"\\\\192.168.1.3\\Plex-K\\Overflow", id),
            L"\\\\bmanske-plex-pc\\Plex-K\\Overflow");
    // An address DNS has no answer for keeps its own spelling.
    CHECK_W(canonicalPath(L"\\\\192.168.9.9\\Share", id), L"\\\\192.168.9.9\\Share");
    // No resolver at all: still never rewritten to something else.
    PathIdentity offline;
    offline.dnsSuffixes = { L"lan" };
    CHECK_W(canonicalPath(L"\\\\192.168.1.3\\Plex-K", offline), L"\\\\192.168.1.3\\Plex-K");

    // The \\?\ prefix is a calling convention for the API, not part of a name
    // (apiPath() adds it back when the file is opened).
    CHECK_W(canonicalPath(L"\\\\?\\UNC\\server\\share\\Video", id), L"\\\\server\\share\\Video");
    CHECK_W(canonicalPath(L"\\\\?\\C:\\Video", id), L"C:\\Video");

    // Separators: repeats, "." segments and a trailing one are noise.
    CHECK_W(canonicalPath(L"\\\\server\\share\\a\\\\b\\.\\", id), L"\\\\server\\share\\a\\b");
    // A local volume stays a local volume: the letter means something on exactly
    // one machine, and each machine keeps its own database.
    CHECK_W(canonicalPath(L"C:\\Overflow\\Video\\", id), L"C:\\Overflow\\Video");
    CHECK_W(canonicalPath(L"C:\\", id), L"C:\\");
    CHECK_W(canonicalPath(L"C:", id), L"C:\\");
    // Already canonical: unchanged.
    CHECK_W(canonicalPath(L"\\\\bmanske-plex-pc\\Plex-K\\Overflow", id),
            L"\\\\bmanske-plex-pc\\Plex-K\\Overflow");
    CHECK_W(canonicalPath(L"", id), L"");

    // Switched off, nothing moves: the behavior of the release before this one.
    PathIdentity off = fixedIdentity();
    off.enabled = false;
    CHECK_W(canonicalPath(L"\\\\192.168.1.3\\Plex-K\\", off), L"\\\\192.168.1.3\\Plex-K\\");

    // Measured on the LAN: an IP, a bare name, the name with its DNS suffix and
    // the mixed-case forms all list the same files. Canonical, the host is one
    // string and the whole path matches case-insensitively - the share and the
    // folders below it keep the spelling the server preserves.
    const std::vector<std::wstring> spellings = {
        L"\\\\192.168.1.3\\Plex-K\\Overflow",
        L"\\\\BMANSKE-PLEX-PC\\Plex-K\\Overflow",
        L"\\\\bmanske-plex-pc.lan\\Plex-K\\Overflow",
        L"\\\\BMANSKE-PLEX-PC.lan\\plex-k\\overflow",
    };
    for (const auto& form : spellings) {
        const std::wstring canon = canonicalPath(form, id);
        CHECK(startsWith(canon, L"\\\\bmanske-plex-pc\\"));
        CHECK(iequals(canon, L"\\\\bmanske-plex-pc\\Plex-K\\Overflow"));
    }
    // A share spelled two ways is one library, but the spelling that survives is
    // the one the current config crawls with, so rows re-key to it.
    CHECK_W(canonicalPath(L"\\\\BMANSKE-PLEX-PC.lan\\plex-k\\overflow", id),
            L"\\\\bmanske-plex-pc\\plex-k\\overflow");
}

void t_numeric_host() {
    BEGIN_TEST("numeric host names");
    CHECK(numericHostName(L"192.168.1.3"));
    CHECK(numericHostName(L"10.0.0"));
    CHECK(numericHostName(L"fe80::1"));
    CHECK(!numericHostName(L"bmanske-plex-pc"));
    CHECK(!numericHostName(L"dale"));
    CHECK(!numericHostName(L"fe80--1"));
    CHECK(!numericHostName(L""));
}

void t_roots() {
    BEGIN_TEST("root lists");
    const fs::path tmp = fs::temp_directory_path() / (L"mo_id_" + nowReportStamp());
    Logger log((tmp / "logs").wstring(), L"test", false);
    const PathIdentity id = fixedIdentity();
    const std::wstring tail = L"\\Animation Series (unsorted)\\The Secret Squirrel Show";

    // One folder written two ways: crawled once.
    Config cfg;
    cfg.sourceDrives = { L"\\\\192.168.1.3\\Plex-K\\Overflow" + tail,
                         L"\\\\BMANSKE-PLEX-PC\\Plex-K\\Overflow" + tail };
    CHECK(canonicalizeRoots(cfg, log, id) == 2);
    CHECK(cfg.sourceDrives.size() == 1);
    CHECK_W(cfg.sourceDrives[0], L"\\\\bmanske-plex-pc\\Plex-K\\Overflow" + tail);

    // A root that is a mapped drive on this machine is the share it points at:
    // the letter belongs to this machine, the library does not.
    Config mapped;
    mapped.sourceDrives = { L"G:\\Video\\Movies" };
    PathIdentity withMap = fixedIdentity();
    withMap.mappedRootResolver = [](const std::wstring& root) {
        return root == L"G:\\Video\\Movies" ? L"\\\\BMANSKE-PLEX-PC\\Plex-F\\Video\\Movies"
                                            : L"";
    };
    CHECK(canonicalizeRoots(mapped, log, withMap) == 1);
    CHECK_W(mapped.sourceDrives[0], L"\\\\bmanske-plex-pc\\Plex-F\\Video\\Movies");

    // A local volume is left alone (no resolver: a real drive, not a mapping).
    Config local;
    local.sourceDrives = { L"H:\\Overflow\\Video\\" };
    CHECK(canonicalizeRoots(local, log, id) == 1);
    CHECK_W(local.sourceDrives[0], L"H:\\Overflow\\Video");

    // The same folder as both unorganized and curated: curated wins.
    Config both;
    both.sourceDrives = { L"\\\\server.lan\\Plex-J\\Video" };
    both.plexDrives = { L"\\\\server\\Plex-J\\Video" };
    // One for the rewrite, one for dropping the source copy of the Plex root.
    CHECK(canonicalizeRoots(both, log, id) == 2);
    CHECK(both.sourceDrives.empty());
    CHECK(both.plexDrives.size() == 1);

    // Off: exactly as written, including the duplicate.
    Config off;
    off.sourceDrives = { L"\\\\server\\Share\\a", L"\\\\server.lan\\Share\\a\\" };
    PathIdentity offId = fixedIdentity();
    offId.enabled = false;
    CHECK(canonicalizeRoots(off, log, offId) == 0);
    CHECK(off.sourceDrives.size() == 2);
}

void t_rekey() {
    BEGIN_TEST("re-key stored rows");
    const fs::path tmp = fs::temp_directory_path() / (L"mo_id_db_" + nowReportStamp());
    Logger log((tmp / "logs").wstring(), L"test", false);
    Database db;
    std::wstring err;
    CHECK(db.open((tmp / "inv.db").wstring(), &err));
    CHECK(db.initSchema(&err));
    const PathIdentity id = fixedIdentity();

    // The hazard that started this: one 6-file folder crawled as
    // \\192.168.1.3\Plex-K\... and as \\BMANSKE-PLEX-PC\PLEX-K\... became twelve
    // rows, and the duplicates job then moved six files it thought were copies.
    const std::wstring oldA = L"\\\\192.168.1.3\\Plex-K\\Overflow\\Archer S03E01.mkv";
    const std::wstring oldB = L"\\\\BMANSKE-PLEX-PC\\plex-k\\overflow\\Archer S03E01.mkv";
    insertRow(db, L"\\\\192.168.1.3\\Plex-K\\Overflow", oldA, status::SCANNED, L"", 100);
    insertRow(db, L"\\\\BMANSKE-PLEX-PC\\plex-k\\overflow", oldB, status::PARSED, L"abc123", 100);
    CHECK(db.countFiles() == 2);

    const std::vector<std::wstring> roots = { L"\\\\192.168.1.3\\Plex-K\\Overflow" };
    const RekeyResult res = rekeyStoredPaths(db, log, id, roots);
    CHECK(res.removed == 1);
    CHECK(db.countFiles() == 1);
    const auto kept = pathsIn(db);
    // The row that had been parsed is the one that survives, spelled the way the
    // next scan will crawl it.
    CHECK_W(kept[0], L"\\\\bmanske-plex-pc\\Plex-K\\Overflow\\Archer S03E01.mkv");
    Database::PathRow row = db.allPathRows()[0];
    CHECK(row.status == status::PARSED);
    CHECK(row.hash == L"abc123");
    CHECK(row.root == L"\\\\bmanske-plex-pc\\Plex-K\\Overflow");

    // Already keyed: a second pass changes nothing.
    CHECK(rekeyStoredPaths(db, log, id, roots).rekeyed == 0);
    CHECK(rekeyStoredPaths(db, log, id, roots).removed == 0);

    // Distinct files under one root stay distinct rows, and a file under no
    // configured root is kept with only its host folded.
    Database other;
    CHECK(other.open((tmp / "other.db").wstring(), &err));
    CHECK(other.initSchema(&err));
    insertRow(other, L"\\\\h\\s", L"\\\\H\\S\\a.mkv", status::SCANNED, L"", 1);
    insertRow(other, L"\\\\h\\s", L"\\\\H\\S\\b.mkv", status::SCANNED, L"", 1);
    insertRow(other, L"C:\\gone", L"C:\\gone\\c.mkv", status::SCANNED, L"", 1);
    const RekeyResult r2 = rekeyStoredPaths(other, log, id, { L"\\\\H\\S" });
    CHECK(other.countFiles() == 3);
    CHECK(r2.removed == 0);
    // The two rows under the share are re-spelled with the host folded (the
    // share keeps the case the server preserves); the local row is already the
    // way a scan would write it.
    CHECK(r2.rekeyed == 2);
    const auto names = pathsIn(other);
    CHECK(std::find(names.begin(), names.end(), L"\\\\h\\S\\a.mkv") != names.end());
    CHECK(std::find(names.begin(), names.end(), L"\\\\h\\S\\b.mkv") != names.end());
    CHECK(std::find(names.begin(), names.end(), L"C:\\gone\\c.mkv") != names.end());

    // Switched off: a stored spelling is nobody's business.
    Database off;
    CHECK(off.open((tmp / "off.db").wstring(), &err));
    CHECK(off.initSchema(&err));
    insertRow(off, L"\\\\192.168.1.3\\Plex-K", oldA, status::SCANNED, L"", 1);
    insertRow(off, L"\\\\BMANSKE-PLEX-PC\\plex-k", oldB, status::SCANNED, L"", 1);
    PathIdentity offId = fixedIdentity();
    offId.enabled = false;
    CHECK(rekeyStoredPaths(off, log, offId, { L"\\\\192.168.1.3\\Plex-K" }).removed == 0);
    CHECK(off.countFiles() == 2);

    // Two configured roots, one inside the other: the deeper one is the row's
    // provenance, and a row whose root has left the config keeps the root it was
    // stored with rather than a guessed one.
    Database nested;
    CHECK(nested.open((tmp / "nested.db").wstring(), &err));
    CHECK(nested.initSchema(&err));
    insertRow(nested, L"\\\\server\\share", L"\\\\server\\share\\Video\\a.mkv",
              status::SCANNED, L"", 1);
    insertRow(nested, L"\\\\server\\gone", L"\\\\server\\gone\\b.mkv",
              status::PARSED, L"", 1);
    rekeyStoredPaths(nested, log, id, { L"\\\\SERVER\\share", L"\\\\server\\share\\Video" });
    const auto deep = nested.getFiles("file_path LIKE ?", { SqlValue::of(L"%a.mkv") });
    CHECK(deep.size() == 1);
    CHECK_W(deep[0].driveRoot, L"\\\\server\\share\\Video");
    const auto orphan = nested.getFiles("file_path LIKE ?", { SqlValue::of(L"%b.mkv") });
    CHECK(orphan.size() == 1);
    CHECK_W(orphan[0].driveRoot, L"\\\\server\\gone");
    CHECK_W(orphan[0].filePath, L"\\\\server\\gone\\b.mkv");
}

void t_mapped_drives() {
    BEGIN_TEST("mapped drives on this machine");
    // Whatever letters this machine happens to map: each one has to resolve to
    // the share it stands for, or a library under it would be invisible to a
    // machine that has no such letter.
    int remote = 0;
    std::wstring summary;
    for (wchar_t letter = L'A'; letter <= L'Z'; ++letter) {
        const std::wstring drive = std::wstring(1, letter) + L":\\";
        if (GetDriveTypeW(drive.c_str()) != DRIVE_REMOTE) continue;
        ++remote;
        const std::wstring unc = remoteRootAsUnc(drive);
        CHECK(!unc.empty());
        CHECK(startsWith(unc, L"\\\\"));
        if (!summary.empty()) summary += L", ";
        summary += drive + L"=" + unc;
        // A path under the letter keeps its own folders.
        CHECK(iequals(remoteRootAsUnc(drive + L"sub\\folder"), unc + L"\\sub\\folder"));
    }
    std::printf("  %d mapped network drive(s): %ls\n", remote, summary.c_str());
}

} // namespace

void tests_identity() {
    t_canonical_rules();
    t_numeric_host();
    t_roots();
    t_rekey();
    t_mapped_drives();
}
