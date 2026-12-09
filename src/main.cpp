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
#include "core/Quarantine.h"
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
        L"  paths       print where the config, database, logs and reports are kept\n"
        L"Options:\n"
        L"  --apply     actually change files (else dry run for this invocation)\n"
        L"  --dry-run   force dry run even if config says otherwise\n"
        L"  --refresh   (scan) re-probe files already in the database\n"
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
    bool forceApply = false, forceDry = false, refresh = false, debug = false;
    for (int i = 2; i < argc; ++i) {
        const std::wstring a = argv[i];
        if (a == L"--apply") forceApply = true;
        else if (a == L"--dry-run") forceDry = true;
        else if (a == L"--refresh") refresh = true;
        else if (a == L"--debug") debug = true;
        else if (!a.empty() && a[0] != L'-') job = a;
        else {
            std::wcout << L"Unknown option: " << a << L"\n";
            cliUsage();
        }
    }
    if (job.empty()) cliUsage();

    const ConfigManager::HomeSetup home = ConfigManager::prepareHome();
    for (const auto& note : home.notes) std::wcout << note << L"\n";
    const ConfigManager mgr(home.home);
    Config cfg = mgr.load();
    if (forceApply) cfg.dryRun = false;
    if (forceDry) cfg.dryRun = true;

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
    } else if (job == L"quarantine") {
        script = L"quarantine";
        fn = [](JobContext& c) { return jobQuarantine(c); };
    } else if (job == L"plex") {
        script = L"plex_compare";
        fn = [](JobContext& c) { return jobComparePlex(c); };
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
    int lastPct = -100;
    ctx.progress = [&lastPct](double frac, const std::wstring& label) {
        const int pct = frac < 0 ? -1 : static_cast<int>(frac * 100.0);
        if (pct >= 0 && pct - lastPct < 5 && pct != 100) return;
        lastPct = pct;
        if (pct < 0) std::wcout << L"  ... " << label << L"\n";
        else std::wcout << L"  " << pct << L"% " << label << L"\n";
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


