// tests/test_plan.cpp - the 0.8 review step: a job stages the changes it wants
// to make (core plan_actions), the user reviews them, and only a release moves
// anything. These cases cover staging, the exclusion bookkeeping that keeps a
// withdrawn change out of later plans, releasing one action at a time, and the
// two refusals: dry run, and a delete proposal.
#include "harness.h"
#include "core/Database.h"
#include "core/Logger.h"
#include "core/PlanActions.h"
#include "core/common.h"

#include <filesystem>
#include <fstream>
#include <memory>
#include <tuple>
#include <vector>

using namespace mo;
namespace fs = std::filesystem;

namespace {

fs::path makeFile(const fs::path& path, const std::string& bytes) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << bytes;
    return path;
}

Config scratchConfig(const fs::path& root) {
    Config cfg;
    cfg.quarantineDir = (root / L"Quarantine").wstring();
    cfg.tvDestinationRoot = (root / L"TV").wstring();
    cfg.movieDestinationRoot = (root / L"Movies").wstring();
    cfg.tmpWorkDir = (root / L"Temp").wstring();
    cfg.dataDir = (root / L"data").wstring();
    cfg.reportsDir = (root / L"data" / L"reports").wstring();
    cfg.logDirectory = (root / L"data" / L"logs").wstring();
    fs::create_directories(cfg.reportsDir);
    fs::create_directories(cfg.logDirectory);
    return cfg;
}

// One scratch tree + database per case, cleaned up afterwards.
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
        cfg = scratchConfig(root);
        db.open((root / L"data" / L"inv.db").wstring());
        db.initSchema();
        log = std::make_unique<Logger>(cfg.logDirectory, L"test_plan", false);
    }
    ~Scratch() {
        db.close();
        log.reset();
        std::error_code ec;
        fs::remove_all(root, ec);
    }

    long long addRow(const fs::path& path, const std::wstring& st = status::PARSED) {
        ScanRecord rec;
        rec.driveRoot = path.parent_path().wstring();
        rec.filePath = path.wstring();
        rec.fileSize = static_cast<long long>(fs::file_size(path));
        rec.fileMtime = 1700000000.0;
        rec.mediaType = L"TV";
        rec.parsedTitle = L"Breaking Bad";
        rec.season = 1;
        rec.episode = 1;
        rec.status = st;
        return db.upsertScannedFile(rec);
    }

    JobContext ctx(const std::wstring& mode) const {
        JobContext c;
        c.cfg = cfg;
        c.db = const_cast<Database*>(&db);
        c.log = log.get();
        c.mode = mode;
        return c;
    }
};

PlanAction action(const std::wstring& kind, const std::wstring& source,
                  long long fileId = 0) {
    PlanAction a;
    a.action = kind;
    a.sourcePath = source;
    a.fileId = fileId;
    a.bytes = 1024;
    return a;
}

// ---------------------------------------------------------------- staging

static void t_stage_and_exclude() {
    BEGIN_TEST("plan: staging, and an excluded change is never staged again");
    Scratch s(L"mo_plan1");
    std::vector<PlanAction> props;
    for (int i = 1; i <= 3; ++i) {
        const fs::path p = makeFile(s.root / L"Video" / (L"junk" + std::to_wstring(i) + L".txt"), "x");
        props.push_back(action(planaction::QUARANTINE, p.wstring()));
    }
    std::wstring err;
    CHECK(stagePlanActions(s.db, L"cleanup_unnecessary", props, nullptr, &err));
    CHECK(s.db.planActionCount(planstatus::PENDING) == 3);
    CHECK(s.db.planActions(L"cleanup_unnecessary").size() == 3);

    // Withdraw the second one: the exclusion is durable and the pending row goes.
    const std::wstring gone = props[1].sourcePath;
    excludePlanAction(s.db, planaction::QUARANTINE, gone, L"cleanup_unnecessary", L"keep it");
    CHECK(s.db.planActionCount(planstatus::PENDING) == 2);
    CHECK(s.db.planExclusions().size() == 1);

    // The same job run again: the excluded proposal is dropped, and reported.
    std::vector<PlanAction> suppressed;
    CHECK(stagePlanActions(s.db, L"cleanup_unnecessary", props, &suppressed, &err));
    CHECK(suppressed.size() == 1);
    CHECK_W(suppressed[0].sourcePath, gone);
    CHECK(s.db.planActionCount(planstatus::PENDING) == 2);
    bool listed = false;
    for (const auto& a : s.db.planActions())
        if (a.sourcePath == gone) listed = true;
    CHECK(!listed);

    // Restoring it puts it back in play for the next run.
    restorePlanAction(s.db, planaction::QUARANTINE, gone);
    CHECK(s.db.planExclusions().empty());
    suppressed.clear();
    CHECK(stagePlanActions(s.db, L"cleanup_unnecessary", props, &suppressed, &err));
    CHECK(suppressed.empty());
    CHECK(s.db.planActionCount(planstatus::PENDING) == 3);

    // An exclusion is not tied to the job that proposed it.
    excludePlanAction(s.db, planaction::QUARANTINE, props[0].sourcePath, L"", L"never");
    suppressed.clear();
    CHECK(stagePlanActions(s.db, L"find_duplicates", props, &suppressed, &err));
    CHECK(suppressed.size() == 1);
    CHECK(s.db.planActions(L"find_duplicates").size() == 2);
}

static void t_another_scripts_plan_survives() {
    BEGIN_TEST("plan: staging one job's plan leaves another job's alone");
    Scratch s(L"mo_plan2");
    const fs::path a = makeFile(s.root / L"Video" / L"a.mkv", "x");
    const fs::path b = makeFile(s.root / L"Video" / L"b.mkv", "x");
    std::wstring err;
    CHECK(stagePlanActions(s.db, L"organize_tv",
                           { action(planaction::MOVE, a.wstring()) }, nullptr, &err));
    CHECK(stagePlanActions(s.db, L"find_duplicates",
                           { action(planaction::QUARANTINE, b.wstring()) }, nullptr, &err));
    CHECK(s.db.planActionCount(planstatus::PENDING) == 2);
    // Re-planning TV must not clear the duplicates proposal.
    CHECK(stagePlanActions(s.db, L"organize_tv", {}, nullptr, &err));
    CHECK(s.db.planActions(L"organize_tv").empty());
    CHECK(s.db.planActions(L"find_duplicates").size() == 1);
}

// ------------------------------------------------------------- one release

static void t_release_move() {
    BEGIN_TEST("plan: releasing one MOVE moves one file and updates its row");
    Scratch s(L"mo_plan3");
    const fs::path src = makeFile(s.root / L"In" / L"bad name.mkv", "payload");
    const long long id = s.addRow(src, status::PARSED);

    PlanAction mv = action(planaction::MOVE, src.wstring(), id);
    mv.destDir = (s.root / L"TV" / L"Breaking Bad" / L"Season 01").wstring();
    mv.newName = L"Breaking Bad S01E01.mkv";
    mv.fieldsJson = planFieldsJson({
        { "status", SqlValue::of(std::wstring(status::MOVED)) },
        { "official_name", SqlValue::of(std::wstring(L"Breaking Bad")) } });
    std::wstring err;
    CHECK(stagePlanActions(s.db, L"organize_tv", { mv }, nullptr, &err));

    // Dry run refuses, and changes nothing.
    const PlanActionRunResult dry = executePlanAction(s.db, *s.log, 1, s.cfg, true);
    CHECK(!dry.ok);
    CHECK(fs::exists(src));
    CHECK(s.db.planActionCount(planstatus::PENDING) == 1);

    // The release itself.
    const PlanActionRunResult r = executePlanAction(s.db, *s.log, 1, s.cfg, false);
    CHECK(r.ok);
    const fs::path dest = fs::path(mv.destDir) / mv.newName;
    CHECK_W(r.finalPath, dest.wstring());
    CHECK(!fs::exists(src));
    CHECK(fs::exists(dest));
    // A released action is gone from the plan, its result is in the audit log.
    CHECK(s.db.planActionCount() == 0);
    CHECK(s.db.recentActions(5).size() >= 1);

    MediaFile m;
    CHECK(s.db.getFileById(id, m));
    CHECK_W(m.filePath, dest.wstring());
    CHECK_W(m.status, status::MOVED);
    CHECK_W(m.officialName, L"Breaking Bad");

    // Re-running the job re-proposes it, so the release is only kept while the
    // plan is re-staged as done - the done carry-over is tested below.
}

static void t_release_quarantine() {
    BEGIN_TEST("plan: releasing a QUARANTINE files the row under its reason");
    Scratch s(L"mo_plan4");
    const fs::path src = makeFile(s.root / L"Video" / L"no name 1.mkv", "x");
    const long long id = s.addRow(src, status::NEEDS_REVIEW);
    s.db.updateFile(id, { { "review_reason", SqlValue::of(std::wstring(L"Unresolved")) } });

    PlanAction q = action(planaction::QUARANTINE, src.wstring(), id);
    q.reason = L"Unresolved";
    q.fieldsJson = planFieldsJson({ { "review_reason", SqlValue::null() } });
    std::wstring err;
    CHECK(stagePlanActions(s.db, L"quarantine", { q }, nullptr, &err));

    JobContext c = s.ctx(runmode::APPLY);
    const JobOutcome out = applyStagedPlan(c, L"quarantine");
    CHECK(out.ok);
    CHECK(!fs::exists(src));
    CHECK(fs::exists(fs::path(s.cfg.quarantineDir) / L"TV\\Unresolved" / L"no name 1.mkv"));
    MediaFile m;
    CHECK(s.db.getFileById(id, m));
    CHECK_W(m.status, status::QUARANTINED);
    CHECK_W(m.quarantineReason, L"Unresolved");
    CHECK(m.reviewReason.empty());          // it left the review queue too
    CHECK_W(m.driveRoot, s.cfg.quarantineDir);   // and no longer counts as a source file
    CHECK(s.db.planActionCount() == 0);
}

static void t_release_rename_then_move() {
    BEGIN_TEST("plan: a season directory rename is released before its moves");
    Scratch s(L"mo_plan5");
    const fs::path oldDir = s.root / L"In" / L"breaking bad s01";
    const fs::path file = makeFile(oldDir / L"ep1.mkv", "x");
    const long long id = s.addRow(file);

    // The two actions the TV job stages, in the order it stages them.
    PlanAction ren = action(planaction::RENAME_DIR, oldDir.wstring());
    ren.destDir = (s.root / L"In" / L"Breaking Bad" / L"Season 01").wstring();
    PlanAction mv = action(planaction::MOVE, file.wstring(), id);
    mv.destDir = s.cfg.tvDestinationRoot + L"\\Breaking Bad\\Season 01";
    mv.newName = L"Breaking Bad S01E01.mkv";
    mv.fieldsJson = planFieldsJson({ { "status", SqlValue::of(std::wstring(status::MOVED)) } });
    std::wstring err;
    CHECK(stagePlanActions(s.db, L"organize_tv", { ren, mv }, nullptr, &err));
    CHECK(s.db.planActionCount(planstatus::PENDING) == 2);

    JobContext c = s.ctx(runmode::APPLY);
    const JobOutcome out = applyStagedPlan(c, L"organize_tv");
    CHECK(out.ok);
    // The rename happened, the inventory followed it, and the move still found
    // its file at the new path.
    CHECK(!fs::exists(oldDir));
    CHECK(!fs::exists(file));
    CHECK(fs::exists(fs::path(mv.destDir) / mv.newName));
    MediaFile m;
    CHECK(s.db.getFileById(id, m));
    CHECK_W(m.filePath, (fs::path(mv.destDir) / mv.newName).wstring());
    CHECK_W(m.driveRoot, s.cfg.tvDestinationRoot);   // the row followed the move
    CHECK(s.db.planActionCount() == 0);
}

// ------------------------------------------------------------- refusals

static void t_dry_run_and_delete_are_refused() {
    BEGIN_TEST("plan: dry run releases nothing, and a delete never releases");
    Scratch s(L"mo_plan6");
    const fs::path keep = makeFile(s.root / L"Video" / L"keeper.mkv", "x");
    const fs::path del = makeFile(s.root / L"Video" / L"trash.mkv", "x");
    s.addRow(keep);
    s.addRow(del);

    PlanAction mv = action(planaction::MOVE, keep.wstring(), 1);
    mv.destDir = s.cfg.tvDestinationRoot + L"\\Breaking Bad\\Season 01";
    mv.newName = L"Breaking Bad S01E01.mkv";
    std::wstring err;
    CHECK(stagePlanActions(s.db, L"apply_decisions",
                           { action(planaction::DELETE_FILE, del.wstring(), 2) }, nullptr, &err));
    CHECK(stagePlanActions(s.db, L"organize_tv", { mv }, nullptr, &err));

    // Dry run: the plan is readable, but a release is refused outright.
    JobContext dry = s.ctx(runmode::DRY_RUN);
    const JobOutcome refused = applyStagedPlan(dry, L"");
    CHECK(!refused.ok);
    CHECK(refused.message.find(L"Dry run") != std::wstring::npos);
    CHECK(fs::exists(keep) && fs::exists(del));
    // The same refusal through the single-action entry point.
    const PlanActionRunResult one = executePlanAction(s.db, *s.log, 1, s.cfg, true);
    CHECK(!one.ok);
    CHECK(fs::exists(keep));

    // Apply mode: the delete is still refused, so the file stays for the
    // Apply Decisions job, where a delete has to be confirmed by hand.
    JobContext go = s.ctx(runmode::APPLY);
    const JobOutcome out = applyStagedPlan(go, L"");
    CHECK(out.ok);
    CHECK(out.message.find(L"1 released") != std::wstring::npos);
    CHECK(out.message.find(L"1 refused") != std::wstring::npos);
    CHECK(fs::exists(del));
    CHECK(!fs::exists(keep));
    CHECK(fs::exists(fs::path(mv.destDir) / mv.newName));
    CHECK(s.db.planActionCount(planstatus::PENDING) == 1);  // the delete waits
    const auto staged = s.db.planActions(L"apply_decisions");
    CHECK(staged.size() == 1);
    const PlanActionRunResult r = executePlanAction(s.db, *s.log, staged[0], s.cfg, false);
    CHECK(!r.ok);
    CHECK(r.message.find(L"Apply Decisions") != std::wstring::npos);
    CHECK(fs::exists(del));
    CHECK(s.db.planActionCount(planstatus::PENDING) == 1);  // refused, not failed
}

static void t_done_carryover_and_failures() {
    BEGIN_TEST("plan: a released action is not re-proposed, a failed one stays");
    Scratch s(L"mo_plan7");
    const fs::path good = makeFile(s.root / L"In" / L"good.mkv", "x");
    const long long goodId = s.addRow(good);

    PlanAction mv = action(planaction::MOVE, good.wstring(), goodId);
    mv.destDir = (s.root / L"TV" / L"Breaking Bad" / L"Season 01").wstring();
    mv.newName = L"Breaking Bad S01E01.mkv";
    // A second move whose source is already gone: it fails and stays visible.
    PlanAction bad = action(planaction::MOVE, (s.root / L"In" / L"missing.mkv").wstring());
    bad.destDir = mv.destDir;
    bad.newName = L"missing.mkv";
    std::wstring err;
    CHECK(stagePlanActions(s.db, L"organize_tv", { mv, bad }, nullptr, &err));

    JobContext c = s.ctx(runmode::APPLY);
    const JobOutcome out = applyStagedPlan(c, L"organize_tv");
    CHECK(!out.ok);                                   // one of the two failed
    CHECK(c.stats.size() == 4);
    CHECK(c.stats[0].second == 1);                    // 1 released
    CHECK(s.db.planActionCount(planstatus::FAILED) == 1);
    const auto stillThere = s.db.planActions(L"", planstatus::FAILED);
    CHECK(stillThere.size() == 1);
    CHECK(!stillThere[0].detail.empty());
    CHECK(!fs::exists(good));

    // Re-running the job re-plans the tree. The released file is gone from disk
    // and the failed row is replaced by whatever the new plan proposes, so a
    // re-plan neither resurrects a failure nor repeats a completed change.
    CHECK(stagePlanActions(s.db, L"organize_tv", {}, nullptr, &err));
    CHECK(s.db.planActionCount(planstatus::FAILED) == 0);
    CHECK(s.db.planActionCount() == 0);

    // A row that is already marked done stays done when the same change is
    // proposed again - it is not pushed back into the waiting list.
    PlanAction again = mv;
    again.sourcePath = good.wstring();     // the plan still names the old path
    CHECK(stagePlanActions(s.db, L"organize_tv", { again }, nullptr, &err));
    CHECK(s.db.planActionCount(planstatus::PENDING) == 1);
    const auto pending = s.db.planActions(L"", planstatus::PENDING);
    CHECK(s.db.setPlanActionStatus(pending[0].id, planstatus::DONE, L"applied earlier"));
    CHECK(stagePlanActions(s.db, L"organize_tv", { again }, nullptr, &err));
    CHECK(s.db.planActionCount(planstatus::PENDING) == 0);
    CHECK(s.db.planActionCount(L"done") == 1);
}

// --------------------------------------------------------- withdrawing / clearing

static void t_withdrawal_clears_every_plan() {
    BEGIN_TEST("plan: excluding a change drops it from every job's plan, not just one");
    Scratch s(L"mo_plan8");
    const fs::path p = makeFile(s.root / L"Video" / L"Thumbs.db", "x");
    std::wstring err;
    // Two jobs both want the same file quarantined.
    CHECK(stagePlanActions(s.db, L"cleanup_unnecessary",
                           { action(planaction::QUARANTINE, p.wstring()) }, nullptr, &err));
    CHECK(stagePlanActions(s.db, L"quarantine_low_quality",
                           { action(planaction::QUARANTINE, p.wstring(), 0) }, nullptr, &err));
    CHECK(s.db.planActionCount() == 2);

    excludePlanAction(s.db, planaction::QUARANTINE, p.wstring(),
                      L"cleanup_unnecessary", L"keep it");
    // Gone from both plans, even though only one was named.
    CHECK(s.db.planActionCount() == 0);
    CHECK(s.db.findPlanActionByPath(L"quarantine_low_quality", p.wstring()) <= 0);
    const auto keys = s.db.planExclusionKeys();
    CHECK(keys.size() == 1);
    CHECK(keys[0].find(p.wstring()) != std::wstring::npos);

    // And it stays out while the exclusion stands, whichever job asks for it.
    CHECK(stagePlanActions(s.db, L"quarantine_low_quality",
                           { action(planaction::QUARANTINE, p.wstring()) }, nullptr, &err));
    CHECK(s.db.planActionCount() == 0);
    CHECK(fs::exists(p));                            // withdrawing never touches disk

    restorePlanAction(s.db, planaction::QUARANTINE, p.wstring());
    CHECK(s.db.planExclusionKeys().empty());
    CHECK(stagePlanActions(s.db, L"cleanup_unnecessary",
                           { action(planaction::QUARANTINE, p.wstring()) }, nullptr, &err));
    CHECK(s.db.planActionCount() == 1);
}

static void t_clear_pending_plan() {
    BEGIN_TEST("plan: clearing the waiting list leaves released rows and exclusions");
    Scratch s(L"mo_plan9");
    std::vector<PlanAction> props;
    for (int i = 1; i <= 2; ++i)
        props.push_back(action(planaction::QUARANTINE,
                               (s.root / L"In" / (L"a" + std::to_wstring(i) + L".mkv")).wstring()));
    std::wstring err;
    CHECK(stagePlanActions(s.db, L"cleanup_unnecessary", props, nullptr, &err));
    CHECK(stagePlanActions(s.db, L"find_duplicates",
                           { action(planaction::MOVE, (s.root / L"In" / L"a1.mkv").wstring()) },
                           nullptr, &err));
    CHECK(s.db.planActionCount() == 3);
    excludePlanAction(s.db, planaction::QUARANTINE,
                      (s.root / L"In" / L"kept.mkv").wstring(), L"cleanup_unnecessary", L"mine");

    const long long done = s.db.clearPlanActions(L"", planstatus::PENDING);
    CHECK(done == 3);
    CHECK(s.db.planActionCount() == 0);
    // The exclusion is a decision, not a proposal: it survives.
    CHECK(s.db.planExclusionKeys().size() == 1);
    CHECK(s.db.clearPlanActions(L"organize_tv", L"pending") == 0);

    // A released row is not waiting, so a clear leaves it alone.
    const fs::path moved = makeFile(s.root / L"In" / L"b.mkv", "x");
    CHECK(stagePlanActions(s.db, L"organize_tv",
                           { action(planaction::MOVE, moved.wstring()) }, nullptr, &err));
    auto pending = s.db.planActions(L"", planstatus::PENDING);
    CHECK(s.db.setPlanActionStatus(pending[0].id, planstatus::DONE, L"released"));
    CHECK(s.db.clearPlanActions(L"", planstatus::PENDING) == 0);
    CHECK(s.db.planActionCount(planstatus::DONE) == 1);
    CHECK(s.db.clearPlanActions(L"organize_tv", L"") == 1);
    CHECK(s.db.planActionCount() == 0);
}

// ------------------------------------------------- the "no review" escape hatch

static void t_review_switch_off_applies_at_once() {
    BEGIN_TEST("plan: switching review off makes an apply run release its own plan");
    Scratch s(L"mo_plan10");
    const fs::path junk = makeFile(s.root / L"Video" / L"Thumbs.db", "x");
    const long long id = s.addRow(junk);
    std::wstring err;

    // The default: staging waits, and the helper does nothing.
    JobContext keep = s.ctx(runmode::APPLY);
    PlanAction q = action(planaction::QUARANTINE, junk.wstring(), id);
    q.reason = L"Unnecessary file";
    CHECK(stagePlanActions(s.db, L"cleanup_unnecessary", { q }, nullptr, &err));
    keep.summary = L"Planned: 1";
    releasePlanWithoutReview(keep, L"cleanup_unnecessary");
    CHECK(fs::exists(junk));
    CHECK(s.db.planActionCount(planstatus::PENDING) == 1);
    CHECK(keep.summary == L"Planned: 1");

    // Switched off (File > Settings > Job limits, or --no-review): the same job run
    // releases what it staged, in the job.
    JobContext go = s.ctx(runmode::APPLY);
    go.cfg.reviewPlannedChanges = false;
    go.summary = L"Planned: 1";
    releasePlanWithoutReview(go, L"cleanup_unnecessary");
    CHECK(!fs::exists(junk));
    CHECK(fs::exists(fs::path(s.cfg.quarantineDir) / L"TV\\Unnecessary file" /
                     L"Thumbs.db"));
    CHECK(s.db.planActionCount() == 0);
    CHECK(go.summary.find(L"released") != std::wstring::npos);

    // A dry run never releases, however the switch is set.
    const fs::path more = makeFile(s.root / L"Video" / L"desktop.ini", "x");
    PlanAction q2 = action(planaction::QUARANTINE, more.wstring());
    q2.reason = L"Unnecessary file";
    CHECK(stagePlanActions(s.db, L"cleanup_unnecessary", { q2 }, nullptr, &err));
    JobContext dry = s.ctx(runmode::DRY_RUN);
    dry.cfg.reviewPlannedChanges = false;
    releasePlanWithoutReview(dry, L"cleanup_unnecessary");
    CHECK(fs::exists(more));
    CHECK(s.db.planActionCount(planstatus::PENDING) == 1);
}

// The two columns a staged row needs in order to look like the report that staged
// it (0.19): what the file is, and what the job's rule saw. Without them the
// Quarantine tab could only show half of its own table twice.
static void t_stage_carries_type_and_finding() {
    BEGIN_TEST("plan: a staged row keeps the media type and the finding");
    Scratch s(L"mo_plan_finding");
    const fs::path p = makeFile(s.root / L"Video" / L"corrupt.mkv", "x");
    PlanAction a = action(planaction::QUARANTINE, p.wstring(), 77);
    a.bytes = 4242;
    a.reason = L"File Corrupt";
    a.mediaType = L"MOVIE";
    a.finding = L"Probe failed: the scan marked this file unreadable";
    std::wstring err;
    CHECK(stagePlanActions(s.db, L"quarantine", { a }, nullptr, &err));
    const auto back = s.db.planActions(L"quarantine");
    CHECK(back.size() == 1);
    CHECK(back[0].fileId == 77);
    CHECK(back[0].bytes == 4242);
    CHECK_W(back[0].mediaType, L"MOVIE");
    CHECK_W(back[0].finding, L"Probe failed: the scan marked this file unreadable");
    // `detail` stays the release column: the finding does not move into it, and a
    // row that has not been released has nothing to say about its outcome.
    CHECK(back[0].detail.empty());

    // A row staged before these columns existed reads back empty, which is what
    // tells the grid to fall back to the quarantine root instead of guessing a
    // reason folder it cannot name.
    PlanAction plain = action(planaction::QUARANTINE, p.wstring(), 78);
    plain.reason = L"File Corrupt";
    CHECK(stagePlanActions(s.db, L"quarantine", { plain }, nullptr, &err));
    const auto again = s.db.planActions(L"quarantine");
    CHECK(again.size() == 1);
    CHECK(again[0].mediaType.empty());
    CHECK(again[0].finding.empty());
}

} // namespace

void tests_plan() {
    t_stage_and_exclude();
    t_another_scripts_plan_survives();
    t_release_move();
    t_release_quarantine();
    t_release_rename_then_move();
    t_dry_run_and_delete_are_refused();
    t_done_carryover_and_failures();
    t_withdrawal_clears_every_plan();
    t_clear_pending_plan();
    t_review_switch_off_applies_at_once();
    t_stage_carries_type_and_finding();
}
