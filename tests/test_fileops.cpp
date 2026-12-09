#include "harness.h"
#include "core/Database.h"
#include "core/FileOps.h"
#include "core/Hashing.h"
#include "core/Jobs.h"
#include "core/Logger.h"
#include "core/PathSafety.h"

#include <filesystem>
#include <fstream>

using namespace mo;
namespace fs = std::filesystem;

static void writeText(const fs::path& p, const std::string& content) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << content;
}

static void t_classify_junk() {
    BEGIN_TEST("classifyJunk");
    Config cfg;
    CHECK(!classifyJunk(L"movie.tmp", 1000000, cfg).empty());      // junk extension
    CHECK(!classifyJunk(L"Thumbs.db", 1000000, cfg).empty());      // junk filename
    CHECK(!classifyJunk(L"Show.S01E02.SAMPLE.mkv", 1000000, cfg).empty()); // pattern
    CHECK(!classifyJunk(L"movie.mkv", 10, cfg).empty());           // tiny media file
    CHECK(classifyJunk(L"movie.mkv", 1000000, cfg).empty());       // fine
    CHECK(classifyJunk(L"readme.txt", 10, cfg).empty()); // not media ext: not "tiny"
    CHECK(classifyJunk(L"The Promotion.mkv", 1000000, cfg).empty()); // word rule
}

static void t_quarantine_dir() {
    BEGIN_TEST("quarantineDirFor");
    CHECK_W(quarantineDirFor(L"TV", L"Duplicate"), L"TV\\Duplicate");
    CHECK_W(quarantineDirFor(L"MOVIE", L"File Corrupt"), L"Movies\\File Corrupt");
    CHECK_W(quarantineDirFor(L"UNKNOWN", L"Unnecessary file"),
            L"UNKNOWN\\Unnecessary file");
    CHECK_W(quarantineDirFor(L"TV", L"Not a recognized file format"),
            L"TV\\Not a recognized file format");
}

static void t_safe_move() {
    BEGIN_TEST("safeMove");
    const fs::path tmp = fs::temp_directory_path() / (L"mo_move_" + nowReportStamp());
    Config cfg; // maxPathLength 260 / maxNameLength 255 defaults
    Logger log((tmp / "logs").wstring(), L"test", false);
    Database db;
    db.open((tmp / "t.db").wstring());
    db.initSchema();

    writeText(tmp / "src" / "a.mkv", "hello");

    // Plain move + rename.
    auto r = safeMove(db, log, L"test", L"APPLY", (tmp / "src" / "a.mkv").wstring(),
                      (tmp / "dst").wstring(), L"b.mkv", cfg, std::nullopt);
    CHECK(r.ok);
    CHECK_W(baseNameOf(r.finalPath), L"b.mkv");
    CHECK(!pathExists((tmp / "src" / "a.mkv").wstring()));
    CHECK(pathExists(r.finalPath));

    // Collision: existing destination -> " (1)" suffix.
    writeText(tmp / "dst" / "b.mkv", "existing");
    writeText(tmp / "src" / "c.mkv", "new");
    r = safeMove(db, log, L"test", L"APPLY", (tmp / "src" / "c.mkv").wstring(),
                 (tmp / "dst").wstring(), L"b.mkv", cfg, std::nullopt);
    CHECK(r.ok);
    CHECK_W(baseNameOf(r.finalPath), L"b (1).mkv");

    // Long name gets shortened to fit (raise the full-path budget so only the
    // component rule applies).
    cfg.maxPathLength = 4000;
    const std::wstring longName = std::wstring(300, L'n') + L".mkv";
    writeText(tmp / "src" / L"long.mkv", "content");
    r = safeMove(db, log, L"test", L"APPLY", (tmp / "src" / L"long.mkv").wstring(),
                 (tmp / "dst").wstring(), longName, cfg, std::nullopt);
    CHECK(r.ok);
    CHECK(baseNameOf(r.finalPath).size() <= 255);
    // The final path is > 260 chars (policy allowed it), so probe with the
    // extended-length prefix.
    CHECK(pathExists(toLongPath(r.finalPath, 1)));

    db.close();
    std::error_code ec;
    fs::remove_all(tmp, ec);
}

static void t_move_to_quarantine() {
    BEGIN_TEST("moveToQuarantine");
    const fs::path tmp = fs::temp_directory_path() / (L"mo_quar_" + nowReportStamp());
    Config cfg;
    cfg.quarantineDir = (tmp / "quarantine").wstring();
    Logger log((tmp / "logs").wstring(), L"test", false);
    Database db;
    db.open((tmp / "t.db").wstring());
    db.initSchema();

    writeText(tmp / "src" / "junk.mkv", "junk");
    auto rows0 = db.upsertScannedFile([&] {
        ScanRecord rec; rec.filePath = (tmp / "src" / "junk.mkv").wstring();
        rec.fileSize = 4; rec.mediaType = L"TV"; rec.status = L"SCANNED"; return rec;
    }());

    // Invalid reason is rejected.
    auto bad = moveToQuarantine(db, log, L"test", L"APPLY",
                                (tmp / "src" / "junk.mkv").wstring(),
                                L"TV", L"Not A Real Reason", cfg, rows0);
    CHECK(!bad.ok);

    auto r = moveToQuarantine(db, log, L"test", L"APPLY",
                              (tmp / "src" / "junk.mkv").wstring(),
                              L"TV", L"Duplicate", cfg, rows0);
    CHECK(r.ok);
    CHECK_W(dirNameOf(r.finalPath), cfg.quarantineDir + L"\\TV\\Duplicate");
    MediaFile row;
    CHECK(db.getFileById(rows0, row));
    CHECK_W(row.status, L"QUARANTINED");
    CHECK_W(row.quarantineReason, L"Duplicate");
    CHECK_W(row.filePath, r.finalPath);

    db.close();
    std::error_code ec;
    fs::remove_all(tmp, ec);
}

static void t_remove_empty_dirs() {
    BEGIN_TEST("removeEmptyDirs");
    const fs::path tmp = fs::temp_directory_path() / (L"mo_tidy_" + nowReportStamp());
    Config cfg;
    cfg.sourceDrives = { (tmp / "source").wstring() };
    cfg.tvDestinationRoot = (tmp / "dest_tv").wstring();
    cfg.quarantineDir = (tmp / "quarantine").wstring();
    cfg.tmpWorkDir = (tmp / "tmp").wstring();
    Logger log((tmp / "logs").wstring(), L"test", false);

    // source\empty1\empty2 (nested empties), source\keepfile\file, dest protected.
    fs::create_directories(tmp / "source" / "empty1" / "empty2");
    writeText(tmp / "source" / "keepfile" / "keep.mkv", "x");
    fs::create_directories(tmp / "quarantine" / "emptyinner");

    removeEmptyDirs(cfg, log);
    CHECK(!fs::exists(tmp / "source" / "empty1"));
    CHECK(fs::exists(tmp / "source" / "keepfile"));
    CHECK(fs::exists(tmp / "quarantine" / "emptyinner")); // protected roots untouched
    CHECK(fs::exists(tmp / "source"));

    std::error_code ec;
    fs::remove_all(tmp, ec);
}

static void t_long_paths() {
    BEGIN_TEST("long paths");
    // A real library contains paths well past 260 characters, and MSVC's
    // <filesystem> refuses those unless they carry the \\?\ prefix. The scan
    // used to answer "Cannot stat" for them and leave the file out of the
    // inventory entirely (123 files in the reference library, see
    // docs/engineEvaluation.md), so the file helpers add the prefix themselves.
    const fs::path tmp = fs::temp_directory_path() / (L"mo_deep_" + nowReportStamp());
    std::wstring deep = tmp.wstring();
    while (static_cast<int>(deep.size()) < 270)
        deep += L"\\a-deeply-nested-library-folder";
    CHECK(static_cast<int>(deep.size()) > 260);
    CHECK(createDirectories(deep));
    CHECK(isDirectory(deep));

    const std::wstring file = joinPath(deep, L"a-file-name-past-the-max-path-length.mkv");
    CHECK(static_cast<int>(file.size()) > 260);
    // Written through the prefixed path, because a plain stream open cannot
    // reach it either - which is the whole reason the helpers exist.
    { std::ofstream out(fs::path(apiPath(file)), std::ios::binary); out << "0123456789"; }

    CHECK(pathExists(file));
    const auto size = fileSizeOf(file);
    CHECK(size && *size == 10);
    const auto mtime = fileMtimeOf(file);
    CHECK(mtime && *mtime > 0.0);
    CHECK(!quickHash(file).empty());

    CHECK(deleteFile(file));
    CHECK(!pathExists(file));

    // The off-by-one the reference library actually hit: the API accepts a path
    // of 259 characters and refuses one of 260 (MAX_PATH counts the terminating
    // NUL), so the prefix has to appear at 260, not above it. Four files on the
    // \\192.168.1.3\Plex-K share sit at exactly that length, and every one of
    // them was reported as "Cannot stat" and left out of the inventory.
    std::wstring pad = tmp.wstring();
    while (static_cast<int>(pad.size()) < 240)
        pad += L"\\d";   // two characters at a time, to land just under the edge
    CHECK(static_cast<int>(pad.size()) <= 245);
    CHECK(createDirectories(pad));
    CHECK(isDirectory(pad));
    for (const int total : {259, 260, 261}) {
        const int stem = total - static_cast<int>(pad.size()) - 1 - 4;
        const std::wstring edge = joinPath(pad, std::wstring(stem, L'n') + L".mkv");
        CHECK(static_cast<int>(edge.size()) == total);
        { std::ofstream out(fs::path(apiPath(edge)), std::ios::binary); out << "abc"; }
        CHECK(pathExists(edge));
        const auto es = fileSizeOf(edge);
        CHECK(es && *es == 3);
        CHECK(fileMtimeOf(edge).has_value());
        CHECK(!quickHash(edge).empty());
        CHECK(deleteFile(edge));
    }

    // Clean up with the \\?\ prefix forced on: remove_all walks the tree itself,
    // and it is the folders under here that are past 260 characters.
    std::error_code ec;
    fs::remove_all(fs::path(L"\\\\?\\" + tmp.wstring()), ec);
    CHECK(!pathExists(tmp.wstring()));
}

void tests_fileops() {
    t_classify_junk();
    t_quarantine_dir();
    t_safe_move();
    t_move_to_quarantine();
    t_remove_empty_dirs();
    t_long_paths();
}
