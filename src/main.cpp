// src/main.cpp - application entry point.
//
// GUI:   MediaOrganizer.exe
// CLI:   MediaOrganizer.exe --cli <job> [options]   (attaches to the parent
//        console; same jobs, config and database as the GUI)
#include <windows.h>
#include <windowsx.h>

#include <objidl.h>
#include <gdiplus.h>

#include <shellapi.h> // CommandLineToArgvW

#include <filesystem>
#include <cstdio>
#include <cwchar>
#include <functional>
#include <iostream>
#include <string>
#include <vector>

#include "core/Config.h"
#include "core/Database.h"
#include "core/Jobs.h"
#include "core/Logger.h"
#include "core/PathIdentity.h"
#include "core/PlexCompare.h"
#include "core/PlanActions.h"
#include "core/Quarantine.h"
#include "core/SplitFiles.h"
#include "core/SplitEncode.h"
#include "core/StaleRows.h"
#include "gui/MainWindow.h"

// Common Controls v6: required for the modern folder-tree picker
// (SHBrowseForFolder BIF_NEWDIALOGSTYLE) and themed scrollbars.
#pragma comment(linker,                                                       \
    "\"/manifestdependency:type='win32' "                                      \
    "name='Microsoft.Windows.Common-Controls' version='6.0.0.0' "              \
    "processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace mo {

namespace fs = std::filesystem;

// --------------------------------------------------------------------- CLI

[[noreturn]] static void cliUsage() {
    const wchar_t* usage =
        L"Usage: MediaOrganizer.exe --cli <job> [options]\n"
        L"Jobs:\n"
        L"  scan        scan source drives, probe and parse every video file\n"
        L"  cleanup     quarantine junk/incomplete/unrecognized files\n"
        L"  duplicates  find duplicates (hash + title/season/episode), quarantine losers\n"
        L"  tv          plan/apply TV renames via TVDB\n"
        L"  movies      plan/apply movie renames via TMDB\n"
        L"  review      rebuild the review queue (JSON + Markdown)\n"
        L"  apply       execute decisions.json\n"
        L"  quarantine  move unusable (ffprobe failed) and ambiguous files aside\n"
        L"  plex        compare uncurated files with the curated Plex library (report only)\n"
        L"  prune-rows  forget inventory rows for a root the config no longer names\n"
        L"                (rows only, never files; needs advanced.prune_missing_source_rows)\n"
        L"  split       find files that hold two or three episodes (S01E29E30), work out\n"
        L"                where each episode starts and ends, and stage one output file\n"
        L"                per episode (reads the media, writes no media)\n"
        L"  split-encode encode the staged episode files with HandBrakeCLI, one output\n"
        L"                per episode (verifies each encode's length before publishing\n"
        L"                it; resumes where an earlier run stopped)\n"
        L"  plan        list the staged actions and the changes you excluded\n"
        L"  apply-plan  release the staged actions (this is what changes files)\n"
        L"  exclude     withdraw one staged change for good, until you restore it\n"
        L"  restore     drop an exclusion so the change is planned again\n"
        L"  paths       print where the config, database, logs and reports are kept\n"
        L"With --apply, cleanup/duplicates/tv/movies/quarantine only stage their plan;\n"
        L"nothing on disk changes until apply-plan releases it. Review is one row at a\n"
        L"time in the GUI, or the whole plan here.\n"
        L"Options:\n"
        L"  --apply     actually change files (else dry run for this invocation)\n"
        L"  --dry-run   force dry run even if config says otherwise\n"
        L"  --no-review  (apply) make the changes at once, skipping the review step\n"
        L"  --refresh   (scan) re-probe files already in the database\n"
        L"  --script=X  (plan, apply-plan) only that job's actions\n"
        L"                X = cleanup|duplicates|tv|movies|quarantine\n"
        L"  --action=X  (exclude, restore) MOVE|QUARANTINE|RENAME_DIR, default QUARANTINE\n"
        L"  --path=X    (exclude, restore) the file or directory the change acts on\n"
        L"  --clear     (plan) throw the waiting actions away, changing nothing\n"
        L"  --debug     verbose logging\n";
    fputws(usage, stdout);
    ExitProcess(2);
}

static int runCli(int argc, wchar_t** argv) {
    // A GUI-subsystem process starts without console handles. Attach to the
    // parent console (or allocate one) and rebind stdout/stderr only when the
    // standard handles are missing; when the caller redirected output to a
    // pipe, the handles already exist and must be left alone.
    if (GetStdHandle(STD_OUTPUT_HANDLE) == nullptr) {
        if (!GetConsoleWindow()) {
            if (!AttachConsole(ATTACH_PARENT_PROCESS)) AllocConsole();
        }
        FILE* tmp = nullptr;
        freopen_s(&tmp, "CONOUT$", "w", stdout);
        freopen_s(&tmp, "CONOUT$", "w", stderr);
    }
    // No locale imbue: MSVC's wcout streams UTF-16 natively, and "C.UTF-8"
    // is not a valid MSVC locale name.

    std::wstring job;
    std::wstring scriptFilter, actionKind = L"QUARANTINE", excludePath;
    bool forceApply = false, forceDry = false, refresh = false, debug = false,
         clearPlan = false, noReview = false;
    for (int i = 2; i < argc; ++i) {
        const std::wstring a = argv[i];
        if (a == L"--apply") forceApply = true;
        else if (a == L"--dry-run") forceDry = true;
        else if (a == L"--no-review") noReview = true;
        else if (a == L"--refresh") refresh = true;
        else if (a == L"--debug") debug = true;
        else if (a == L"--clear") clearPlan = true;
        else if (a.rfind(L"--script=", 0) == 0) scriptFilter = a.substr(9);
        else if (a.rfind(L"--action=", 0) == 0) actionKind = a.substr(9);
        else if (a.rfind(L"--path=", 0) == 0) excludePath = a.substr(7);
        else if (!a.empty() && a[0] != L'-') job = a;
        else {
            std::wcout << L"Unknown option: " << a << L"\n";
            cliUsage();
        }
    }
    if (job.empty()) cliUsage();
    // The plan commands take the short job names the help uses.
    if (scriptFilter == L"cleanup") scriptFilter = L"cleanup_unnecessary";
    else if (scriptFilter == L"duplicates") scriptFilter = L"find_duplicates";
    else if (scriptFilter == L"tv") scriptFilter = L"organize_tv";
    else if (scriptFilter == L"movies") scriptFilter = L"organize_movies";

    const ConfigManager::HomeSetup home = ConfigManager::prepareHome();
    for (const auto& note : home.notes) std::wcout << note << L"\n";
    const ConfigManager mgr(home.home);
    std::wstring cfgErr;
    Config cfg = mgr.load(&cfgErr);
    // A config that does not parse leaves every path empty, which looks like an
    // empty library rather than a broken file - so say so out loud.
    if (!cfgErr.empty()) std::wcout << L"WARNING: " << cfgErr << L" - defaults are in use.\n";
    if (forceApply) cfg.dryRun = false;
    if (forceDry) cfg.dryRun = true;
    if (noReview) cfg.reviewPlannedChanges = false;

    // Where everything actually is. Handy when the same exe is built into
    // several folders, and the answer is no longer the exe's own folder.
    if (job == L"paths") {
        std::wcout << L"Home (config, secrets, data): " << cfg.homeDir << L"\n";
        std::wcout << L"  config      " << cfg.configFile << L"\n";
        std::wcout << L"  secrets     " << mgr.secretsPath()
                   << (fs::exists(mgr.secretsPath()) ? L"" : L"  (none)") << L"\n";
        std::wcout << L"  data        " << cfg.dataDir << L"\n";
        std::wcout << L"  database    " << cfg.dbPath
                   << (fs::exists(cfg.dbPath) ? L"" : L"  (none yet)") << L"\n";
        std::wcout << L"  logs        " << cfg.logDirectory << L"\n";
        std::wcout << L"  reports     " << cfg.reportsDir << L"\n";
        std::wcout << L"  review queue " << cfg.reviewQueueJson << L"\n";
        std::wcout << L"  decisions   " << cfg.decisionsFile << L"\n";
        // Opening the database is the only way to be sure this is the inventory the
        // jobs use, so say what is in it. Read-only: nothing is created or changed.
        if (fs::exists(cfg.dbPath)) {
            Database db;
            std::wstring dbErr;
            if (db.open(cfg.dbPath, &dbErr))
                std::wcout << L"  rows        " << db.countFiles()
                           << L" file(s) in this inventory\n";
            else
                std::wcout << L"  rows        could not open: " << dbErr << L"\n";
        }
        std::wcout << L"Override the home with the MEDIAORGANIZER_HOME environment"
                   << L" variable; the data folder with \"data_dir\" in config.json.\n";
        return 0;
    }

    // ------------------------------------------------------------ plan/exclude
    // The review step: what is staged, and the exclusions that keep a change from
    // being planned again. These three commands need the database but no job
    // context, and they never touch the files themselves.
    if (job == L"plan" || job == L"exclude" || job == L"restore") {
        Database pdb;
        std::wstring perr;
        if (!pdb.open(cfg.dbPath, &perr)) {
            std::wcout << L"Cannot open database " << cfg.dbPath << L": " << perr << L"\n";
            return 3;
        }
        if (job == L"exclude" || job == L"restore") {
            if (excludePath.empty()) {
                std::wcout << L"--path=<the file the change acts on> is required.\n";
                return 2;
            }
            if (job == L"exclude") {
                excludePlanAction(pdb, actionKind, excludePath, scriptFilter,
                                  L"excluded from the console");
                std::wcout << L"Excluded " << actionKind << L" for " << excludePath
                           << L". It will not be planned again until you restore it.\n";
            } else {
                restorePlanAction(pdb, actionKind, excludePath);
                std::wcout << L"Exclusion removed for " << excludePath
                           << L"; the next run of that job may propose it again.\n";
            }
            return 0;
        }
        if (clearPlan) {
            // Throw the proposal away (not the exclusions: those are yours to keep).
            const long long gone = pdb.clearPlanActions(scriptFilter, L"pending");
            std::wcout << L"Discarded " << gone << L" waiting action(s)";
            if (!scriptFilter.empty()) std::wcout << L" for " << scriptFilter;
            std::wcout << L". Nothing was changed on disk.\n";
            return 0;
        }
        const auto actions = pdb.planActions(scriptFilter);
        std::wcout << L"Staged actions: " << actions.size()
                   << L" (" << pdb.planActionCount(L"pending") << L" pending, "
                   << pdb.planActionCount(L"failed") << L" failed)\n";
        for (const auto& a : actions) {
            std::wcout << L"  [" << a.status << L"] " << a.script << L" " << a.action
                       << L"  " << a.sourcePath;
            if (!a.destDir.empty() || !a.newName.empty())
                std::wcout << L"  -> " << a.destDir << L"\\" << a.newName;
            if (!a.reason.empty()) std::wcout << L"  (" << a.reason << L")";
            std::wcout << L"\n";
        }
        const auto excl = pdb.planExclusions();
        std::wcout << L"Excluded (not planned again): " << excl.size() << L"\n";
        for (const auto& [action, path, script, when] : excl)
            std::wcout << L"  " << action << L"  " << path << L"  (" << script << L", "
                       << when << L")\n";
        return 0;
    }

    std::error_code ec;
    fs::create_directories(fs::path(cfg.logDirectory), ec);

    std::wstring script;
    std::function<JobOutcome(JobContext&)> fn;
    if (job == L"scan") {
        script = L"scan_inventory";
        fn = [refresh](JobContext& c) { return jobScanInventory(c, refresh); };
    } else if (job == L"cleanup") {
        script = L"cleanup_unnecessary";
        fn = [](JobContext& c) { return jobCleanupJunk(c); };
    } else if (job == L"duplicates") {
        script = L"find_duplicates";
        fn = [](JobContext& c) { return jobFindDuplicates(c); };
    } else if (job == L"tv") {
        script = L"organize_tv";
        fn = [](JobContext& c) { return jobOrganizeTv(c); };
    } else if (job == L"movies") {
        script = L"organize_movies";
        fn = [](JobContext& c) { return jobOrganizeMovies(c); };
    } else if (job == L"review") {
        script = L"review_queue";
        fn = [](JobContext& c) { return jobGenerateReviewQueue(c); };
    } else if (job == L"apply") {
        script = L"apply_decisions";
        fn = [](JobContext& c) { return jobApplyDecisions(c); };
    } else if (job == L"apply-plan") {
        script = L"apply_plan";
        fn = [scriptFilter](JobContext& c) { return jobApplyPlan(c, scriptFilter); };
    } else if (job == L"quarantine") {
        script = L"quarantine";
        fn = [](JobContext& c) { return jobQuarantine(c); };
    } else if (job == L"plex") {
        script = L"plex_compare";
        fn = [](JobContext& c) { return jobComparePlex(c); };
    } else if (job == L"prune-rows") {
        script = L"prune_stale_rows";
        fn = [](JobContext& c) { return jobPruneStaleRows(c); };
    } else if (job == L"split" || job == L"split-detect") {
        script = kSplitScript;
        fn = [](JobContext& c) { return jobSplitDetect(c); };
    } else if (job == L"split-encode") {
        script = kSplitEncodeScript;
        fn = [](JobContext& c) { return jobSplitEncode(c); };
    } else {
        std::wcout << L"Unknown job: " << job << L"\n";
        cliUsage();
    }

    Database db;
    std::wstring err;
    if (!db.open(cfg.dbPath, &err) || !db.initSchema(&err)) {
        std::wcout << L"Cannot open database " << cfg.dbPath << L": " << err << L"\n";
        return 3;
    }

    Logger logger(cfg.logDirectory, script, /*alsoConsole=*/true);
    logger.setLevelDebug(debug);

    JobContext ctx;
    ctx.cfg = cfg;
    // One spelling per library before anything reads or writes a path: a share
    // named by IP, by server name or by a mapped letter is one library, and the
    // inventory keeps one row per file (see core/PathIdentity.h).
    applyPathIdentity(ctx.cfg, db, logger);
    ctx.db = &db;
    ctx.log = &logger;
    ctx.mode = cfg.dryRun ? runmode::DRY_RUN : runmode::APPLY;
    std::atomic<bool> cancel(false);
    ctx.cancel = &cancel;
    long long lastPrinted = -1; // the percent of the last line, in thousandths
    long long lastTotal = -1;   // the total of the last line: its phase
    std::wstring lastLabel;     // for the lines that have no percent to show
    ctx.progress = [&](const JobProgress& p) {
        // A new phase restarts the throttle. TV organize counts series lookups and
        // then files, so the first phase reaches 100% and the second starts again
        // at 0; without this the rest of the job would print nothing at all.
        if (p.total != lastTotal) {
            lastTotal = p.total;
            lastPrinted = -1;
        }
        if (p.frac < 0) {
            // Nothing measurable yet (a crawl that is still counting its tree): one
            // line per label, not one per file.
            if (p.label == lastLabel) return;
            lastLabel = p.label;
            std::wcout << L"  ... " << p.label << L"\n";
            return;
        }
        const long long thousandths =
            static_cast<long long>(p.frac * 1000.0 + 0.5);
        // A line every half percent, plus the last one: a per-file job reports once
        // per file, and tens of thousands of console lines help nobody.
        if (thousandths - lastPrinted < 5 && thousandths != 1000) return;
        lastPrinted = thousandths;
        lastLabel = p.label;
        wchar_t pct[32];
        std::swprintf(pct, sizeof(pct) / sizeof(pct[0]), L"%8.2f%%", p.frac * 100.0);
        std::wcout << L"  " << pct;
        if (p.total > 0)
            std::wcout << L"  " << p.done << L" of " << p.total << L" complete";
        if (!p.label.empty()) std::wcout << L"  " << p.label;
        std::wcout << L"\n";
    };

    std::wcout << L"Running '" << job << L"' in "
               << (cfg.dryRun ? L"DRY RUN" : L"APPLY") << L" mode\n";
    const JobOutcome out = fn(ctx);
    std::wcout << (out.ok ? L"DONE: " : L"FAILED: ") << out.message << L"\n";
    std::wcout << L"Log: " << logger.logFilePath() << L"\n";
    db.close();
    return out.ok ? 0 : 1;
}

// --------------------------------------------------------------------- GUI

[[noreturn]] static int runGui(HINSTANCE instance, int showCmd) {
    ULONG_PTR gdiplusToken = 0;
    Gdiplus::GdiplusStartupInput si;
    if (Gdiplus::GdiplusStartup(&gdiplusToken, &si, nullptr) != Gdiplus::Ok) {
        MessageBoxW(nullptr, L"GDI+ initialization failed.", L"Media Organizer",
                    MB_ICONERROR);
        ExitProcess(1);
    }

    // MainWindow::create registers its own window class.
    if (!MainWindow::create(instance, showCmd)) {
        MessageBoxW(nullptr, L"Failed to create the main window.", L"Media Organizer",
                    MB_ICONERROR);
        Gdiplus::GdiplusShutdown(gdiplusToken);
        ExitProcess(1);
    }

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    Gdiplus::GdiplusShutdown(gdiplusToken);
    ExitProcess(static_cast<int>(msg.wParam));
}

} // namespace mo

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int showCmd) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argc > 1 && lstrcmpiW(argv[1], L"--cli") == 0) {
        const int rc = mo::runCli(argc, argv);
        LocalFree(argv);
        return rc;
    }
    if (argc > 1 && (lstrcmpiW(argv[1], L"--help") == 0 ||
                     lstrcmpiW(argv[1], L"-h") == 0)) {
        if (GetStdHandle(STD_OUTPUT_HANDLE) == nullptr) {
            if (!GetConsoleWindow() && !AttachConsole(ATTACH_PARENT_PROCESS))
                AllocConsole();
            FILE* tmp = nullptr;
            freopen_s(&tmp, "CONOUT$", "w", stdout);
        }
        mo::cliUsage();
    }
    LocalFree(argv);
    return mo::runGui(instance, showCmd);
}


