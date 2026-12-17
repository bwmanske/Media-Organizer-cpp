#include "harness.h"
#include "core/Config.h"
#include "core/Database.h"
#include "core/Jobs.h"
#include "core/Logger.h"
#include "core/Quarantine.h"
#include "core/StaleRows.h"

#include <filesystem>
#include <memory>
#include <windows.h>

namespace fs = std::filesystem;
using namespace mo;

namespace {

long long insertRow(Database& db, const std::wstring& root, const std::wstring& path,
                    long long size = 1024, const std::wstring& st = status::PARSED) {
    ScanRecord rec;
    rec.driveRoot = root;
    rec.filePath = path;
    rec.fileSize = size;
    rec.fileMtime = 1700000000.0;
    rec.mediaType = L"TV";
    rec.parsedTitle = L"Show";
    rec.season = 1;
    rec.episode = 1;
    rec.videoHeight = 1080;
    rec.duration = 1200.0;
    rec.parseSource = L"RULE";
    rec.status = st;
    return db.upsertScannedFile(rec);
}

std::vector<std::wstring> pathsOf(const std::vector<Database::PathRow>& rows) {
    std::vector<std::wstring> out;
    for (const auto& r : rows) out.push_back(r.path);
    return out;
}

bool holds(const std::vector<std::wstring>& list, const std::wstring& path) {
    for (const auto& p : list)
        if (p == path) return true;
    return false;
}

// A scratch data folder so the job has somewhere to write its report and log.
struct Scratch {
    fs::path root;
    Config cfg;
    Database db;
    std::unique_ptr<Logger> log;

    explicit Scratch(const wchar_t* tag) {
        static int seq = 0;
        const std::wstring name = std::wstring(tag) + L"_" + nowReportStamp() + L"_" +
                                  std::to_wstring(GetCurrentProcessId()) + L"_" +
                                  std::to_wstring(++seq);
        root = fs::temp_directory_path() / name;
        cfg.dataDir = (root / L"data").wstring();
        cfg.reportsDir = (root / L"data" / L"reports").wstring();
        cfg.logDirectory = (root / L"data" / L"logs").wstring();
        cfg.tvDestinationRoot = (root / L"TV").wstring();
        cfg.movieDestinationRoot = (root / L"Movies").wstring();
        cfg.quarantineDir = (root / L"Quarantine").wstring();
        cfg.tmpWorkDir = (root / L"Temp").wstring();
        std::error_code ec;
        fs::create_directories(cfg.reportsDir, ec);
        fs::create_directories(cfg.logDirectory, ec);
    }
    ~Scratch() {
        db.close();
        log.reset();
        std::error_code ec;
        fs::remove_all(root, ec);
    }
    void open(const Config& c) {
        CHECK(db.open((root / L"data" / L"inv.db").wstring()));
        CHECK(db.initSchema());
        log = std::make_unique<Logger>(c.logDirectory, L"test_stale_rows", false);
    }
};

} // namespace

static void t_known_roots() {
    BEGIN_TEST("stale rows: which roots own inventory rows");
    Config cfg;
    cfg.sourceDrives = { L"H:\\Overflow\\Video", L"Q:\\Video" };
    cfg.plexDrives = { L"F:\\Video\\TV" };
    cfg.tvDestinationRoot = L"F:\\Video\\TV";
    cfg.movieDestinationRoot = L"F:\\Video\\Movies";
    cfg.quarantineDir = L"F:\\Quarantine";
    const std::vector<std::wstring> roots = libraryRoots(cfg);
    CHECK(roots.size() == 6);   // two sources, one Plex root, three write roots
    // Files the organizing jobs moved are stored under where they went, so a row
    // under a destination must never be called stale.
    CHECK(pathUnderAny(L"F:\\Video\\Movies\\The Matrix.mkv", roots));
    CHECK(pathUnderAny(L"F:\\Quarantine\\UNKNOWN\\x.mkv", roots));
    CHECK(!pathUnderAny(L"H:\\Overflow\\Photos\\x.jpg", roots));
}

static void t_stale_selection() {
    BEGIN_TEST("stale rows: selection");
    const std::vector<std::wstring> roots = {
        L"H:\\Overflow\\Video", L"F:\\Video\\TV", L"F:\\Video\\Movies" };
    std::vector<Database::PathRow> rows;
    auto add = [&](long long id, const std::wstring& root, const std::wstring& path) {
        Database::PathRow r;
        r.id = id; r.root = root; r.path = path; r.status = L"PARSED"; r.size = 100;
        rows.push_back(r);
    };
    add(1, L"H:\\Overflow\\Video", L"H:\\Overflow\\Video\\Show\\S01E01.mkv");
    add(2, L"h:\\overflow\\video", L"h:\\overflow\\video\\Show\\S01E02.mkv");      // case
    add(3, L"\\\\?\\H:\\Overflow\\Video", L"\\\\?\\H:\\Overflow\\Video\\a.mkv");   // long-path
    add(4, L"H:\\Overflow\\Video\\", L"H:\\Overflow\\Video\\b.mkv");               // trailing sep
    add(5, L"F:\\Video\\TV", L"F:\\Video\\TV\\Seinfeld\\S01E01.mkv");
    // A sibling folder of a configured root: never crawled again, so stale.
    add(6, L"H:\\Overflow\\Other", L"H:\\Overflow\\Other\\c.mkv");
    // The share that left the source list.
    add(7, L"\\\\bmanske-plex-pc\\Plex-K\\Overflow",
           L"\\\\bmanske-plex-pc\\Plex-K\\Overflow\\d.mkv");
    // Wider than every configured root: the config narrowed, the files are still
    // inside what the crawl reaches.
    add(8, L"H:\\Overflow", L"H:\\Overflow\\Video\\e.mkv");
    // No root recorded: judged by the folder its own path names.
    add(9, L"", L"G:\\Old\\f.mkv");

    const std::vector<Database::PathRow> stale = stalePathRows(rows, roots);
    const std::vector<std::wstring> got = pathsOf(stale);
    CHECK(got.size() == 3);
    CHECK(holds(got, L"H:\\Overflow\\Other\\c.mkv"));
    CHECK(holds(got, L"\\\\bmanske-plex-pc\\Plex-K\\Overflow\\d.mkv"));
    CHECK(holds(got, L"G:\\Old\\f.mkv"));
    // Nothing else may be in the list - one wrong row is a row the app forgets.
    for (const auto& p : got) {
        CHECK(p.find(L"S01E01") == std::wstring::npos);
        CHECK(p.find(L"S01E02") == std::wstring::npos);
        CHECK(p.find(L"Seinfeld") == std::wstring::npos);
    }

    // Grouped by the root they were crawled from, most rows first.
    const std::vector<StaleRoot> groups = staleRootCounts(stale);
    CHECK(groups.size() == 3);
    for (const auto& g : groups) {
        CHECK(g.rows == 1);
        CHECK(g.bytes == 100);
    }

    // The safety rail: a config that names no root at all makes nothing stale.
    CHECK(stalePathRows(rows, {}).empty());
}

static void t_job_switch_off() {
    BEGIN_TEST("stale rows: the switch keeps the job from running");
    Scratch s(L"mo_prune_off");
    Config cfg = s.cfg;
    cfg.sourceDrives = { (s.root / L"Source").wstring() };
    cfg.pruneMissingSourceRows = false;
    s.open(cfg);
    insertRow(s.db, (s.root / L"Source").wstring(),
              (s.root / L"Source" / L"keep.mkv").wstring());
    insertRow(s.db, (s.root / L"Gone").wstring(), (s.root / L"Gone" / L"drop.mkv").wstring());

    JobContext ctx;
    ctx.cfg = cfg; ctx.db = &s.db; ctx.log = s.log.get();
    ctx.mode = runmode::APPLY;   // even an apply run must stop at the switch
    const JobOutcome out = jobPruneStaleRows(ctx);
    CHECK(!out.ok);
    CHECK(s.db.countFiles() == 2);
}

static void t_job_dry_run_then_apply() {
    BEGIN_TEST("stale rows: dry run names them, apply forgets them");
    Scratch s(L"mo_prune_job");
    Config cfg = s.cfg;
    const fs::path src = s.root / L"Source";
    const fs::path gone = s.root / L"Gone";
    const fs::path moved = fs::path(cfg.tvDestinationRoot) / L"Show (2000) S01" /
                           L"moved.mkv";
    cfg.sourceDrives = { src.wstring() };
    cfg.pruneMissingSourceRows = true;
    s.open(cfg);
    insertRow(s.db, src.wstring(), (src / L"keep1.mkv").wstring(), 2048);
    insertRow(s.db, src.wstring(), (src / L"keep2.mkv").wstring(), 2048);
    insertRow(s.db, gone.wstring(), (gone / L"drop1.mkv").wstring(), 4096);
    insertRow(s.db, gone.wstring(), (gone / L"drop2.mkv").wstring(), 4096);
    // A file the TV job moved out to the destination root stays either way.
    insertRow(s.db, cfg.tvDestinationRoot, moved.wstring(), 512);

    JobContext ctx;
    ctx.cfg = cfg; ctx.db = &s.db; ctx.log = s.log.get();
    ctx.mode = runmode::DRY_RUN;
    const JobOutcome dry = jobPruneStaleRows(ctx);
    CHECK(dry.ok);
    CHECK(ctx.plan.rows.size() == 2);
    CHECK(ctx.summary.find(L"DRY RUN") == 0);
    CHECK(s.db.countFiles() == 5);   // dry run forgets nothing

    // The list is written even in dry run, so it can be read before deciding.
    bool report = false;
    for (fs::directory_iterator it(cfg.reportsDir); it != fs::directory_iterator(); ++it)
        if (it->path().extension() == L".csv") report = true;
    CHECK(report);

    ctx.plan = PlanTable{};
    ctx.mode = runmode::APPLY;
    const JobOutcome applied = jobPruneStaleRows(ctx);
    CHECK(applied.ok);
    CHECK(s.db.countFiles() == 3);
    // Rows under the configured roots survive, and every deletion is auditable.
    CHECK(s.db.findFileByPath((src / L"keep1.mkv").wstring()).has_value());
    CHECK(!s.db.findFileByPath((gone / L"drop1.mkv").wstring()).has_value());
    CHECK(s.db.findFileByPath(moved.wstring()).has_value());
    const std::vector<ActionRow> actions = s.db.recentActions(20);
    int dropped = 0, reported = 0;
    for (const auto& a : actions) {
        if (a.script != L"prune_stale_rows") continue;
        if (a.action == L"DROP_ROW" && a.success) ++dropped;
        if (a.action == L"REPORT") ++reported;   // the dry run records that it looked
    }
    CHECK(dropped == 2);
    CHECK(reported == 1);

    // A second run has nothing left to do.
    ctx.plan = PlanTable{};
    const JobOutcome again = jobPruneStaleRows(ctx);
    CHECK(again.ok);
    CHECK(ctx.plan.rows.empty());
    CHECK(s.db.countFiles() == 3);
}

static void t_job_needs_a_configured_root() {
    BEGIN_TEST("stale rows: an empty source list forgets nothing");
    Scratch s(L"mo_prune_empty");
    Config cfg = s.cfg;
    cfg.sourceDrives.clear();
    cfg.plexDrives.clear();
    cfg.tvDestinationRoot.clear();
    cfg.movieDestinationRoot.clear();
    cfg.quarantineDir.clear();
    cfg.tmpWorkDir.clear();
    cfg.pruneMissingSourceRows = true;
    s.open(cfg);
    insertRow(s.db, L"H:\\Whatever", L"H:\\Whatever\\a.mkv");
    insertRow(s.db, L"H:\\Whatever", L"H:\\Whatever\\b.mkv");

    JobContext ctx;
    ctx.cfg = cfg; ctx.db = &s.db; ctx.log = s.log.get();
    ctx.mode = runmode::APPLY;
    const JobOutcome out = jobPruneStaleRows(ctx);
    CHECK(!out.ok);
    CHECK(s.db.countFiles() == 2);
}

void tests_stale_rows() {
    t_known_roots();
    t_stale_selection();
    t_job_switch_off();
    t_job_dry_run_then_apply();
    t_job_needs_a_configured_root();
}
