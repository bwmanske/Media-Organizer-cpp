#include "gui/MainWindow.h"

#include <windowsx.h>

#include <shellapi.h>
#include <shlobj.h>   // SHBrowseForFolder, for the data-folder picker
#include <commdlg.h>  // GetOpenFileName, for the encoder picker

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <filesystem>
#include <iomanip>
#include <map>
#include <sstream>

#include "core/LlmClient.h"
#include "core/FileOps.h"
#include "core/PlexCompare.h"
#include "core/PlanActions.h"
#include "core/Quarantine.h"
#include "core/ReportColumns.h"
#include "core/SplitFiles.h"
#include "core/SplitEncode.h"
#include "core/StaleRows.h"
#include "core/TmdbClient.h"
#include "core/TvdbClient.h"
#include "gui/ColumnTitles.h"
#include "gui/DrivesDialog.h"
#include "gui/Theme.h"
#include "gui/Widgets.h"

namespace mo {

namespace fs = std::filesystem;

namespace {

// A column border dragged to the right edge of the grid keeps growing while the
// pointer is held there. Mouse messages stop when the pointer stops, so a timer
// supplies the steps: without it a column would freeze at the width of the window,
// which is the limit the sideways bar exists to remove.
constexpr UINT_PTR kColumnEdgeTimer = 0x4D01;
constexpr UINT kColumnEdgeMs = 120;   // one 10 px step every 120 ms at the edge

} // namespace

const wchar_t* MainWindow::kClassName = L"MediaOrganizerMainWindow";

MainWindow::MainWindow(HINSTANCE instance)
    : instance_(instance),
      homeSetup_(ConfigManager::prepareHome()),
      cfgMgr_(homeSetup_.home) {}

// static
bool MainWindow::create(HINSTANCE instance, int showCmd) {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProcThunk;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr; // fully double-buffered
    wc.lpszClassName = kClassName;
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        return false;

    auto* self = new MainWindow(instance);
    const wchar_t* title = L"Media Organizer";
    // Wide enough that the Advanced area shows three captioned columns; a
    // narrower window reflows it to two (see layoutSettingsForm).
    HWND hwnd = CreateWindowExW(
        0, kClassName, title, WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
        1400, 820, nullptr, nullptr, instance, self);
    if (!hwnd) {
        delete self;
        return false;
    }
    ShowWindow(hwnd, showCmd);
    UpdateWindow(hwnd);
    return true;
}

const wchar_t* MainWindow::tabName(int tab) {
    static const wchar_t* names[TAB_COUNT] = {L"Dashboard", L"Inventory", L"Cleanup",
                                              L"Duplicates", L"TV",        L"Movies",
                                              L"Review",     L"Apply",     L"Quarantine",
                                              L"Plex",       L"Split Files",
                                              L"Settings"};
    return names[tab];
}

// ------------------------------------------------------------------ lifecycle

// static
const wchar_t* const* MainWindow::fieldLabels() {
    static const wchar_t* const labels[kFieldCount] = {
        L"Source drives (;)", L"TV destination root", L"Movies destination root",
        L"Quarantine directory", L"LLM base URL", L"LLM model", L"LLM API key",
        L"TVDB API key", L"TVDB PIN", L"TMDB API key", L"Max path length",
        L"Max name length", L"No-dialogue titles (;)", L"Series folder levels",
        L"Max share moved %", L"Silent year <", L"Plex drives (;)",
        L"Movie height p", L"TV height p", L"Data folder (database, logs)",
        L"Probe min (s)", L"Local MB/s", L"Share MB/s",
        L"Probe margin %", L"Spin-up (s)",
        // The split-file cut search, in the Advanced column it belongs to: the
        // last four are numbers, the folders list is a row of its own.
        L"Split-encode folders (;)", L"Black seam (s)", L"Black pixels %",
        L"Scan window (s)", L"Scan max (s)", L"Max parts",
        // The encode pass: the two settings on rows of their own, then the two
        // numbers that stack under the split switches.
        L"Split encode output folder", L"HandBrakeCLI path", L"Encode preset",
        L"Encode max (s)", L"Retry passes"};
    return labels;
}

void MainWindow::onCreate() {
    // Create the worker first so Cancel/progress messages route cleanly.
    runner_ = std::make_unique<JobRunner>(hwnd_, cfgMgr_, db_);

    uiFont_ = CreateFontW(-12, 0, 0, 0, FW_REGULAR, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                          OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                          DEFAULT_GUI_FONT, L"Segoe UI");
    editBrush_ = CreateSolidBrush(RGB(0x25, 0x25, 0x26));

    // Native EDIT controls for the Settings tab (hidden until that tab opens).
    for (int i = 0; i < kFieldCount; ++i) {
        edits_[i] = CreateWindowExW(
            WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | ES_AUTOHSCROLL, 0, 0, 10, 10,
            hwnd_, nullptr, instance_, nullptr);
        SendMessageW(edits_[i], WM_SETFONT, reinterpret_cast<WPARAM>(uiFont_), TRUE);
    }

    // Open the database.
    std::wstring cfgErr;
    const Config cfg = cfgMgr_.load(&cfgErr);
    if (!cfgErr.empty())
        addLocalLog(3, L"Config problem: " + cfgErr + L" - defaults are in use.");
    std::error_code ec;
    fs::create_directories(fs::path(cfg.dataDir), ec);
    fs::create_directories(fs::path(cfg.logDirectory), ec);
    fs::create_directories(fs::path(cfg.reportsDir), ec);
    std::wstring err;
    if (!db_.open(cfg.dbPath, &err)) {
        addLocalLog(3, L"Could not open database: " + err);
    } else if (!db_.initSchema(&err)) {
        addLocalLog(3, L"Could not create schema: " + err);
    }
    dryRun_ = cfg.dryRun;
    llmFallback_ = cfg.useLlmFallback;
    dataDir_ = cfg.dataDir;
    applyWindowSettings(cfg);   // the log height and every tab's grid view
    for (const auto& note : homeSetup_.notes) addLocalLog(2, note);
    addLocalLog(1, L"Database: " + cfg.dbPath);
    addLocalLog(1, L"Config: " + cfgMgr_.configPath());

    refreshDashboard();
    reloadPlanRows();
    if (isPlanTab(tab_)) buildPlanTable(tab_);
    refreshGrid();
    loadSettingsForm();
    buildToolbar();
    syncPlanButtons();
}

void MainWindow::onDestroy() {
    if (runner_) runner_->join(); // worker may still post log lines
    db_.close();
    PostQuitMessage(0);
    delete this;
}

// ------------------------------------------------------------------ toolbars

void MainWindow::buildToolbar() {
    buttons_.clear();
    checks_.clear();
    auto btn = [&](int id, const wchar_t* label, bool primary = false, bool danger = false) {
        Button b;
        b.id = id;
        b.label = label;
        b.primary = primary;
        b.danger = danger;
        buttons_.push_back(b);
    };
    auto chk = [&](int id, const wchar_t* label, bool* state) {
        CheckBox c;
        c.id = id;
        c.label = label;
        c.state = state;
        checks_.push_back(c);
    };

    switch (tab_) {
    case TAB_DASHBOARD:
        btn(ID_REFRESH, L"Refresh");
        btn(ID_OPEN_DATA, L"Open Data Folder");
        // The review step: everything every job has staged, released at once.
        btn(ID_APPLY_ALL, L"Apply All", false, true);
        break;
    case TAB_INVENTORY:
        btn(ID_SCAN, L"Scan Inventory", true);
        chk(ID_REFRESH_ALL, L"Re-scan existing rows", &refreshAll_);
        // The inventory outlives the source list: a share that leaves Settings
        // leaves its rows behind. This forgets those rows, never the files.
        btn(ID_PRUNE_ROWS, L"Remove Rows for Missing Sources", false, true);
        break;
    case TAB_CLEANUP:
        btn(ID_CLEANUP, L"Clean Junk", true);
        break;
    case TAB_DUPES:
        btn(ID_DUPES, L"Find Duplicates", true);
        break;
    case TAB_TV:
        btn(ID_TV, L"Organize TV", true);
        break;
    case TAB_MOVIES:
        btn(ID_MOVIES, L"Organize Movies", true);
        break;
    case TAB_REVIEW:
        btn(ID_REVIEW, L"Build Review Queue", true);
        break;
    case TAB_APPLY:
        btn(ID_APPLY, L"Apply Decisions", true, true);
        break;
    case TAB_QUARANTINE:
        btn(ID_QUARANTINE, L"Quarantine Files", true, true);
        break;
    case TAB_PLEX:
        btn(ID_PLEX, L"Compare with Plex", true);
        break;
    case TAB_SPLIT:
        // Reads the media to find where one episode ends and the next starts, and
        // stages one output file per episode. It never touches the source file, so
        // it is safe to run as often as the library changes.
        btn(ID_SPLIT_DETECT, L"Detect Split Files", true);
        // The other half: HandBrakeCLI makes the staged files real. Costly enough
        // (a 720p two-pass encode is minutes per episode) that the dry run shows
        // what it would do and what it would cost first.
        btn(ID_SPLIT_ENCODE, L"Encode Episodes", true);
        chk(ID_SHOW_SPLIT_CHUNKS, L"Show each episode", &splitChunksView_);
        // Only once an encode pass has reported: its rows are this session's, not
        // something the database keeps.
        if (!splitRunTable_.rows.empty())
            chk(ID_SHOW_SPLIT_RUN, L"Show encode run", &splitRunView_);
        break;
    case TAB_SETTINGS:
        btn(ID_SAVE_SETTINGS, L"Save Settings", true);
        btn(ID_TEST_LLM, L"Test LLM");
        btn(ID_TEST_TVDB, L"Test TVDB");
        btn(ID_TEST_TMDB, L"Test TMDB");
        break;
    }
    // The plan tabs review a staged proposal row by row: one row is released or
    // withdrawn at a time with these, the checkbox adds back what you withdrew.
    if (isPlanTab(tab_)) {
        btn(ID_RELEASE_ONE, L"Release Selected", true);
        btn(ID_EXCLUDE_ONE, L"Exclude Selected");
        chk(ID_SHOW_EXCLUDED, L"Show excluded", &showExcluded_);
    }
    // Pencil buttons beside the two drive-list fields (positioned by
    // layoutSettingsForm, drawn/hit-tested with the toolbar buttons).
    if (tab_ == TAB_SETTINGS) {
        btn(ID_EDIT_DRIVES, L"");
        buttons_.back().icon = Button::kIconPencil;
        btn(ID_EDIT_PLEX_DRIVES, L"");
        buttons_.back().icon = Button::kIconPencil;
        // The split-encode folders are a list of folders too, so they get the
        // same editor rather than a longer field to type into.
        btn(ID_EDIT_SPLIT_ROOTS, L"");
        buttons_.back().icon = Button::kIconPencil;
        // The data folder is one path, so a shell folder picker is the quicker
        // way to point at it than typing it - and the same for the folder the
        // split-file episode outputs go in.
        btn(ID_BROWSE_DATA, L"...");
        btn(ID_BROWSE_SPLIT_OUT, L"...");
        // The encoder is one program, so a file picker pointed at *.exe is the
        // shortest way to name it - and the field may be left empty, in which case
        // the job looks for HandBrakeCLI itself.
        btn(ID_BROWSE_HANDBRAKE, L"...");
        // Advanced switches: drawn in the form body, positioned by
        // layoutSettingsForm, saved by "Save Settings".
        chk(ID_ADV_SPLIT_TITLES, L"Split 'Show - Episode' titles", &splitTitles_);
        chk(ID_ADV_FOLDER_SERIES, L"Use folder name as series", &folderSeries_);
        chk(ID_ADV_RAW_FIRST, L"Query raw title first", &rawTitleFirst_);
        chk(ID_ADV_DUPES_SERIES, L"Duplicates key = series", &dupesSeries_);
        chk(ID_ADV_FOLDER_SEASONS, L"Season from season folders", &folderSeasons_);
        chk(ID_ADV_MOVIE_FOLDERS, L"Movie folders mean movies", &movieFolders_);
        chk(ID_ADV_LOOSE_DIRS, L"Loose season folder names", &looseDirs_);
        chk(ID_ADV_TV_RETRY, L"Retry unmatched TV rows", &tvRetry_);
        chk(ID_ADV_REMOVE_EMPTY, L"Remove empty source dirs", &removeEmptyDirs_);
        chk(ID_ADV_PARTIAL_SEASONS, L"Organize partial seasons", &partialSeasons_);
        chk(ID_ADV_NORMALIZE, L"Canonical share paths", &normalizePaths_);
        chk(ID_ADV_REVIEW_PLAN, L"Review plan before applying", &reviewPlan_);
        chk(ID_ADV_PRUNE_ROWS, L"Forget rows for missing sources", &pruneRows_);
        // Quarantine rules (the "quarantine" job).
        chk(ID_ADV_QUAR_UNUSABLE, L"Unusable files", &quarUnusable_);
        chk(ID_ADV_QUAR_UNRECOGNIZED, L"Unrecognized formats", &quarUnrecognized_);
        chk(ID_ADV_QUAR_NAMES, L"Unparseable names", &quarNames_);
        chk(ID_ADV_QUAR_LOWCONF, L"Low-confidence parses", &quarLowConf_);
        chk(ID_ADV_QUAR_VERIFY, L"Re-probe before moving", &quarVerify_);
        // The language rule: audio in no preferred language, no subtitles to
        // rescue it. Its switches sit under the rules they belong to.
        chk(ID_ADV_LANG, L"Wrong audio language", &langRule_);
        chk(ID_ADV_LANG_SUBS, L"Preferred subs count", &langSubs_);
        chk(ID_ADV_LANG_UNKNOWN_AUDIO, L"No audio language tag", &langUnknownAudio_);
        chk(ID_ADV_LANG_UNKNOWN_SUBS, L"Untagged subs = none", &langUnknownSubs_);
        chk(ID_ADV_LANG_ALIASES, L"Fold language aliases", &langAliases_);
        chk(ID_ADV_LANG_NO_DIALOGUE, L"No-dialogue exempt", &langNoDialogue_);
        // Files that hold two or three episodes in one file (S01E29E30): left to
        // the Split Files tab, and how that tab finds the cuts.
        chk(ID_ADV_SPLIT_MULTI, L"Split files to tab", &splitMulti_);
        chk(ID_ADV_SPLIT_CUTS, L"Find cuts in media", &splitCuts_);
        chk(ID_ADV_SPLIT_TVDB, L"TVDB lengths guide", &splitTvdb_);
        chk(ID_ADV_SPLIT_EST, L"Estimated cuts allowed", &splitEst_);
        // The encode pass. Off by default, because an estimated cut can run a few
        // seconds into an episode and an hour of encoding is the wrong way to find
        // that out: the plan lists those rows flagged, and this says when to burn
        // the time anyway.
        chk(ID_ADV_SPLIT_ENC_FLAG, L"Encode estimated cuts", &splitEncFlag_);
        // The Plex library: what the scan records for the curated copies.
        chk(ID_ADV_PLEX_MARK, L"Plex rows = curated", &plexMark_);
        chk(ID_ADV_PLEX_HASH, L"Hash Plex files", &plexHash_);
        chk(ID_ADV_PLEX_DETAIL, L"Refresh probe detail", &plexDetail_);
        chk(ID_ADV_PLEX_PROBE, L"Re-probe when comparing", &plexProbe_);
        chk(ID_ADV_PLEX_PROCESS, L"Jobs may move Plex rows", &plexProcess_);
        // What makes one copy of a title better than the other.
        chk(ID_ADV_PLEX_CODEC, L"Prefer H.264 High 4.1", &plexCodec_);
        chk(ID_ADV_PLEX_SIZE, L"Prefer target size", &plexSize_);
        chk(ID_ADV_PLEX_AUDIO, L"Prefer English audio", &plexAudio_);
        chk(ID_ADV_PLEX_SUBS, L"Prefer English subtitle set", &plexSubs_);
        chk(ID_ADV_PLEX_ANIME, L"Look up anime on TMDB", &plexAnime_);
    }
    // Shared state indicators (drawn after the tab buttons).
    chk(ID_DRYRUN, L"Dry run", &dryRun_);
    if (tab_ == TAB_SETTINGS) chk(ID_LLMFALLBACK, L"Use LLM fallback", &llmFallback_);

    if (runner_ && runner_->busy()) setJobButtonsEnabled(false);
}

void MainWindow::setJobButtonsEnabled(bool enabled) {
    for (auto& b : buttons_) {
        const bool jobBtn = b.id == ID_SCAN || b.id == ID_CLEANUP || b.id == ID_DUPES ||
                            b.id == ID_TV || b.id == ID_MOVIES || b.id == ID_REVIEW ||
                            b.id == ID_APPLY || b.id == ID_QUARANTINE || b.id == ID_PLEX ||
                            b.id == ID_PRUNE_ROWS || b.id == ID_SPLIT_DETECT ||
                            b.id == ID_SPLIT_ENCODE ||
                            b.id == ID_TEST_LLM || b.id == ID_TEST_TVDB ||
                            b.id == ID_TEST_TMDB ||
                            b.id == ID_SAVE_SETTINGS || b.id == ID_APPLY_ALL ||
                            b.id == ID_RELEASE_ONE || b.id == ID_EXCLUDE_ONE;
        if (jobBtn) b.enabled = enabled;
    }
}

void MainWindow::layoutWidgets(RECT client) {
    const int W = client.right - client.left;
    const int H = client.bottom - client.top;

    // Tab strip.
    tabStripRc_ = gp::Rect(0, 0, W, Theme::kTabHeight);
    // Toolbar (wrap buttons into rows of Theme::kToolbarHeight).
    int x = 10, row = 0;
    // Reserve room for the shared checkboxes drawn at the right end of the
    // toolbar: the dry-run switch, plus "Show excluded" on the plan tabs.
    int sharedChecks = 120;
    for (const auto& c : checks_) {
        if (c.id == ID_REFRESH_ALL && tab_ == TAB_INVENTORY) continue; // in button flow
        if (c.id >= ID_ADV_SPLIT_TITLES) continue;                     // Settings form
        if (c.id == ID_DRYRUN) continue;                               // in the 120
        sharedChecks += 34 + 8 * static_cast<int>(c.label.size()) + 10;
    }
    const int rightLimit = std::max(240, W - sharedChecks);
    // Inventory keeps its "Re-scan existing rows" box in the button flow, right
    // after **Scan Inventory**. It is part of the flow, so the buttons that come
    // after it have to step over it: measure it first and take its width out of
    // the same running x the buttons use.
    int flowCheckW = 0;
    for (const auto& c : checks_)
        if (c.id == ID_REFRESH_ALL && tab_ == TAB_INVENTORY)
            flowCheckW = 34 + 8 * static_cast<int>(c.label.size());
    gp::Rect flowCheckRc(0, 0, 0, 0);
    for (auto& b : buttons_) {
        const int w = 20 + 8 * static_cast<int>(b.label.size());
        if (x + w > rightLimit) { x = 10; ++row; }
        b.rc = gp::Rect(x, Theme::kTabHeight + 6 + row * Theme::kToolbarHeight, w, 28);
        x += w + 8;
        if (b.id == ID_SCAN && flowCheckW) {
            if (x + flowCheckW > rightLimit) { x = 10; ++row; }
            flowCheckRc = gp::Rect(x, Theme::kTabHeight + 6 + row * Theme::kToolbarHeight,
                                   flowCheckW, 28);
            x += flowCheckW + 8;
        }
    }
    const int toolbarRows = buttons_.empty() ? 1 : row + 1;
    // Shared checkbox at the right of the toolbar.
    int cx = W - 120;
    for (auto& c : checks_) {
        if (c.id == ID_REFRESH_ALL && tab_ == TAB_INVENTORY) continue; // in button flow
        if (c.id >= ID_ADV_SPLIT_TITLES) continue; // Settings > Advanced column
        const int w = 34 + 8 * static_cast<int>(c.label.size());
        c.rc = gp::Rect(std::max(10, cx - w), Theme::kTabHeight + 6, w, 28);
        cx -= w + 10;
    }
    // Inventory's refresh-all checkbox sits in that flow, where the loop above
    // left room for it.
    for (auto& c : checks_)
        if (c.id == ID_REFRESH_ALL && tab_ == TAB_INVENTORY) c.rc = flowCheckRc;

    const int contentTop = Theme::kTabHeight + 6 + toolbarRows * Theme::kToolbarHeight;
    statusRc_ = gp::Rect(client.left, contentTop, W, Theme::kStatusHeight);
    // On the plan tabs a summary band (what is proposed, and where) sits between
    // the status line and the grid, so the grid starts lower.
    int gridTop = contentTop + Theme::kStatusHeight + 6;
    if (isPlanTab(tab_)) {
        summaryRc_ = gp::Rect(client.left + 8, gridTop, W - 16, Theme::kPlanSummaryHeight);
        gridTop = summaryRc_.Y + summaryRc_.Height + 6;
    } else {
        summaryRc_ = gp::Rect(0, 0, 0, 0);
    }
    // The log pane takes logHeight_ pixels - the user drags the divider between it
    // and the grid - and the grid takes the rest. Clamped here, so a height saved
    // in a bigger window cannot squeeze the grid away in a smaller one.
    logHeightMax_ = std::max(Theme::kMinLogHeight,
                             H - Theme::kProgressHeight - Theme::kLogGripHeight -
                                 gridTop - 6 - Theme::kMinGridHeight);
    logHeight_ = std::clamp(logHeight_, Theme::kMinLogHeight, logHeightMax_);
    // The Settings tab has no grid to keep legible: its form and its Advanced
    // columns are painted straight on the window, top down, and the log panel
    // paints over whatever falls below them. So there the log gives way to the
    // taller of the two blocks - it shows only as much of itself as the room under
    // the last row allows, and the height the user set stays in force on the tabs
    // that have room for it. The Advanced block is measured here rather than in the
    // layout pass, because the layout pass needs the divider's position to know how
    // much room it has.
    const int advW = advLabelWidth();
    const int gridX = client.left + 8;
    const int gridW = W - 16;
    const int advColumns = advColumnsFor(gridX, gridW, advW);
    AdvancedRows advRows[3];
    advancedCounts(advColumns, advRows);
    // Stacked, the block starts under the last form row and both heights count;
    // beside the fields, only the taller of the two competes with the log.
    const int advHeight = tab_ != TAB_SETTINGS
                              ? 0
                              : advHeightNeed(advRows, advColumns, kAdvMinPitch) +
                                    (advSideBySide(gridX, gridW, advW)
                                         ? 0 : kFormRows * kFormMinPitch + 8);
    const SettingsSplit split = settingsSplit(H, gridTop, logHeight_, advHeight);
    const int shownLogH = tab_ == TAB_SETTINGS ? split.logHeight : logHeight_;
    settingsLogCap_ = tab_ == TAB_SETTINGS
                          ? std::max(split.logMax, Theme::kMinLogHeight)
                          : 0;
    const int bottom = H - Theme::kProgressHeight - shownLogH;
    grid_.rc = gp::Rect(client.left + 8, gridTop, W - 16,
                        std::max(Theme::kMinGridHeight,
                                 bottom - Theme::kLogGripHeight - (gridTop + 6)));
    // Settings again: the rows step down by whatever pitch fits the room above the
    // divider, so a window that is short for fifteen rows of settings still shows
    // all of them instead of burying the last.
    formPitch_ = tab_ == TAB_SETTINGS ? split.rowPitch : kFormPitch;
    // Widths come from what the user set for this tab, not from the last window's
    // fit: dragging a `file` column wide and then widening the window shows the
    // wide column again instead of keeping the shrunken one. A narrower window no
    // longer squeezes them either - the grid scrolls sideways - so the only thing
    // the layout has to do is keep the scroll position inside the new range.
    for (auto& c : grid_.columns) c.width = columnWidth(tab_, c.title);
    grid_.clampScrollX();
    logGrip_ = gp::Rect(client.left + 8, bottom - Theme::kLogGripHeight, W - 16,
                        Theme::kLogGripHeight);
    log_.rc = gp::Rect(client.left, bottom, W, shownLogH);
    progress_.rc = gp::Rect(8, H - Theme::kProgressHeight + 2,
                            W - 8 - 96 - 12, Theme::kProgressHeight - 4);
}

// ------------------------------------------------------------------- painting

void MainWindow::onPaint() {
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(hwnd_, &ps);

    RECT client;
    GetClientRect(hwnd_, &client);
    const int w = client.right, h = client.bottom;
    if (w <= 0 || h <= 0) {
        EndPaint(hwnd_, &ps);
        return;
    }

    // Manual double buffer: paint everything to a memory DC-backed Graphics,
    // then blit once.
    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
    HBITMAP oldBmp = static_cast<HBITMAP>(SelectObject(mem, bmp));
    {
        gp::Graphics g(mem);
        g.SetTextRenderingHint(gp::TextRenderingHintClearTypeGridFit);
        g.SetSmoothingMode(gp::SmoothingModeNone);

        layoutWidgets(client);
        // Settings edits (and the drives pencil button) ride on grid_.rc, so
        // position them before anything is drawn.
        if (tab_ == TAB_SETTINGS) layoutSettingsForm();

        gp::SolidBrush bkg(Theme::kBkg);
        g.FillRectangle(&bkg, 0, 0, w, h);

        const gp::Font* fUi = makeFont(g, 12.0f, false);
        const gp::Font* fBold = makeFont(g, 12.0f, true);
        // The progress bar is 16 px tall, so its text is a step smaller than the
        // UI font: at 12 px the line box no longer fits inside the bar.
        const gp::Font* fBar = makeFont(g, 11.0f, false);
        static gp::Font* fMono = nullptr;
        if (!fMono) {
            gp::FontFamily monoFamily(L"Consolas");
            fMono = new gp::Font(&monoFamily, 11.0f, gp::FontStyleRegular, gp::UnitPixel);
        }

        // Tab strip.
        int tx = 6;
        for (int t = 0; t < TAB_COUNT; ++t) {
            const int tw = 24 + 8 * static_cast<int>(std::wcslen(tabName(t)));
            const gp::Rect rc(tx, 4, tw, Theme::kTabHeight - 6);
            gp::Color fill = (t == tab_) ? Theme::kAccent
                           : (mouse_.x >= rc.X && mouse_.x < rc.X + rc.Width)
                               ? gp::Color(0xFF, 0x2F, 0x2F, 0x33)
                               : Theme::kPanel;
            gp::SolidBrush tb(fill);
            g.FillRectangle(&tb, rc);
            drawText(g, rc, tabName(t), (t == tab_) ? *fBold : *fUi, Theme::kText,
                     gp::StringAlignmentCenter);
            tx += tw + 4;
        }

        // Toolbar.
        for (const auto& b : buttons_) b.draw(g, mouse_);
        // On the Settings tab the Advanced switches belong to the scrolled area, so
        // the band they live in is clipped to them: a column scrolled past the top
        // or bottom of it stops at the edge instead of painting over the toolbars,
        // the status line or the log. The tab's own toolbar checkboxes sit above
        // that band and are drawn without the clip.
        const gp::Rect advBand = tab_ == TAB_SETTINGS ? settingsBand() : gp::Rect(0, 0, 0, 0);
        for (const auto& c : checks_) {
            const bool inBand = tab_ == TAB_SETTINGS && c.id >= ID_ADV_SPLIT_TITLES;
            if (inBand) g.SetClip(advBand);
            c.draw(g, mouse_);
            if (inBand) g.ResetClip();
        }

        // Status line.
        drawText(g, statusRc_, statusLine(), *fUi, Theme::kTextDim);

        // Grid or Settings form.
        if (tab_ == TAB_SETTINGS) {
            g.SetClip(advBand);      // reset at the end of this block
            const wchar_t* const* labels = fieldLabels();
            for (int i = 0; i < kFieldCount; ++i) {
                // The Advanced numbers carry their own labels, in their column.
                if (isNumericField(i)) continue;
                const int y = formY0_ + fieldRow(i) * formPitch_;
                const gp::Rect lr(grid_.rc.X + 4, y, 220, 24);
                drawText(g, lr, labels[i], *fUi, Theme::kText);
            }
            // Advanced section: heading and column captions; layoutSettingsForm
            // positions the widgets themselves.
            const int advSpan = advColumns_ == 3 ? 3 * advWidth_ + 48
                            : advColumns_ == 2 ? 2 * advWidth_ + 24 : advWidth_;
            drawText(g, gp::Rect(advOrigin_.X, advOrigin_.Y, advSpan, 22), L"Advanced",
                     *fBold, Theme::kText);
            gp::Pen sep(Theme::kGridline);
            const int ruleEnd = std::min(advOrigin_.X + std::max(advSpan, 320) - 4, w - 8);
            g.DrawLine(&sep, advOrigin_.X, advOrigin_.Y + 22, ruleEnd, advOrigin_.Y + 22);
            const int capW = advColumns_ == 1 ? std::max(advSpan, 320) : advWidth_;
            drawText(g, gp::Rect(advOrigin_.X, advOrigin_.Y + 25, capW, 20),
                     L"Matching & general", *fUi, Theme::kTextDim);
            if (advColumns_ >= 2)
                drawText(g, gp::Rect(advCol2X_, advOrigin_.Y + 25, capW, 20),
                         L"Quarantine rules", *fUi, Theme::kTextDim);
            if (advColumns_ >= 3)
                drawText(g, gp::Rect(advCol3X_, advOrigin_.Y + 25, capW, 20),
                         L"Plex library", *fUi, Theme::kTextDim);
            for (const auto& cap : advCaptions_)
                drawText(g, cap.first, cap.second.c_str(), *fUi, Theme::kTextDim);
            g.ResetClip();
        } else {
            // On a plan tabs the summary band (counts, action chips, destination
            // bars) sits above the grid, so it is painted first.
            if (isPlanTab(tab_)) drawPlanSummary(g, *fUi, *fBold);
            grid_.draw(g, mouse_, *fUi, *fBold);
        }

        // Log + progress + cancel.
        log_.draw(g, *fMono);
        // The divider between the grid and the log: a line with a handle in the
        // middle, so the draggable edge is visible before it is grabbed, and
        // bright while the mouse is on it or a drag is running.
        {
            const bool hot = logGripHover_ || draggingLog_;
            const int y = log_.rc.Y - Theme::kLogGripHeight / 2;
            gp::Pen line(hot ? Theme::kAccent : Theme::kGridline, 2.0f);
            g.DrawLine(&line, logGrip_.X, y, logGrip_.X + logGrip_.Width, y);
            gp::Pen mark(hot ? Theme::kAccentHover : Theme::kBorder, 3.0f);
            const int mid = logGrip_.X + logGrip_.Width / 2;
            for (int d = -14; d <= 14; d += 14)
                g.DrawLine(&mark, mid + d - 5, y, mid + d + 5, y);
        }
        progress_.draw(g, *fBar);
        if (tab_ == TAB_SETTINGS) {
            // The numeric Advanced fields' labels are painted last: the log panel
            // fills its whole rectangle, and a short window can bring a column of
            // switches and numbers right up against it. Same clip as above, so what
            // has been scrolled out of the band stays out.
            g.SetClip(advBand);
            const wchar_t* const* labels = fieldLabels();
            for (int i = 0; i < kNumFieldCount; ++i)
                drawText(g, gp::Rect(advNumX_[i] + 4, advNumY_[i], advEditOff_ - 8, 24),
                         labels[numericFields()[i]], *fUi, Theme::kText);
            g.ResetClip();
            // A tab that does not fit says so: a strip down the right edge of the
            // band with a thumb showing how much is above and below, dragged the
            // same way the grid's thumb is.
            if (settingsScrollMax_ > 0) {
                gp::SolidBrush track(Theme::kPanel);
                g.FillRectangle(&track, settingsBar_);
                gp::Pen edge(Theme::kGridline);
                g.DrawRectangle(&edge, settingsBar_);
                // The thumb, brighter while the mouse is on it or it is being
                // dragged - the same cue the grid's thumb and the log divider give.
                gp::SolidBrush grip(settingsThumbHot_ || draggingSettings_
                                        ? Theme::kAccentHover : Theme::kBorder);
                g.FillRectangle(&grip, settingsThumb_);
                // Three lines across the thumb, so it reads as something to grab.
                gp::Pen mark(Theme::kTextDim, 1.0f);
                const int midY = settingsThumb_.Y + settingsThumb_.Height / 2;
                for (int d = -3; d <= 3; d += 3)
                    g.DrawLine(&mark, settingsThumb_.X + 2, midY + d,
                               settingsThumb_.X + settingsThumb_.Width - 3, midY + d);
            }
        }
        if (runner_ && runner_->busy()) {
            Button cancelBtn;
            cancelBtn.id = ID_CANCEL;
            cancelBtn.label = L"Cancel";
            cancelBtn.danger = true;
            cancelBtn.rc = gp::Rect(progress_.rc.X + progress_.rc.Width + 12,
                                    progress_.rc.Y - 1, 96, Theme::kProgressHeight - 2);
            cancelBtn.draw(g, mouse_);
            cancelRect_ = cancelBtn.rc;
        } else {
            cancelRect_ = gp::Rect(0, 0, 0, 0);
        }
    }

    BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, oldBmp);
    DeleteObject(bmp);
    DeleteDC(mem);
    EndPaint(hwnd_, &ps);
}

void MainWindow::onSize(int, int) {
    InvalidateRect(hwnd_, nullptr, FALSE);
}

// ---------------------------------------------------------------- status text

std::wstring MainWindow::statusLine() {
    std::wostringstream out;
    out << L"Mode: " << (dryRun_ ? L"DRY RUN (no writes)" : L"APPLY")
        << L"   Files: " << (db_.isOpen() ? db_.countFiles() : 0);
    if (!dataDir_.empty()) out << L"   Data: " << dataDir_;
    if (!lastJobScript_.empty())
        out << L"   Last job: " << lastJobScript_ << L" - " << lastJobMessage_;
    return out.str();
}

void MainWindow::addLocalLog(int level, const std::wstring& text) {
    log_.append(level, text);
    if (IsWindow(hwnd_)) InvalidateRect(hwnd_, nullptr, FALSE);
}

// ------------------------------------------------------------------ grid data

// ------------------------------------------------------------------ view state
//
// The sort, the column widths and the height of the log pane are window state, and
// they go into config.json as they change (`grid_views` per tab, `log_height`):
// a plan sorted by destination comes back sorted by destination after a restart.

std::wstring MainWindow::viewKey(int tab) {
    // The tab's own name in lower case, so the entry in config.json reads as what
    // it is: "tv", "cleanup", "dashboard".
    return toLowerAscii(tabName(tab));
}

void MainWindow::applyWindowSettings(const Config& cfg) {
    logHeight_ = cfg.logHeight > 0 ? cfg.logHeight : Theme::kLogHeight;
    for (int tab = 0; tab < TAB_COUNT; ++tab) {
        const auto it = cfg.gridViews.find(viewKey(tab));
        if (it == cfg.gridViews.end()) continue;
        if (!it->second.sortColumn.empty())
            tabSort_[tab] = { it->second.sortColumn, it->second.sortAscending };
        for (const auto& w : it->second.columnWidths)
            colWidths_[{ tab, w.first }] = w.second;
    }
}

void MainWindow::rememberWindowSettings() {
    // Read-modify-write, like the dry-run switch does: the file may have been
    // edited while the window was open, and only these keys are the window's to
    // change.
    Config cfg = cfgMgr_.load();
    cfg.logHeight = logHeight_;
    for (int tab = 0; tab < TAB_COUNT; ++tab) {
        if (tab == TAB_SETTINGS) continue;   // a form, not a grid
        GridView gv;
        const auto s = tabSort_.find(tab);
        if (s != tabSort_.end()) {
            gv.sortColumn = s->second.first;
            gv.sortAscending = s->second.second;
        }
        for (const auto& w : colWidths_)
            if (w.first.first == tab) gv.columnWidths[w.first.second] = w.second;
        if (gv.sortColumn.empty() && gv.columnWidths.empty()) {
            cfg.gridViews.erase(viewKey(tab));   // nothing worth remembering
            continue;
        }
        cfg.gridViews[viewKey(tab)] = gv;
    }
    std::wstring err;
    if (!cfgMgr_.save(cfg, &err))
        addLocalLog(2, L"[UI] Could not save the window layout: " + err);
}

// The index of the column this tab remembers sorting by, or -1 when the table has
// no such column - a report with different columns, or a plan not built yet.
int MainWindow::sortIndexFor(int tab, const std::vector<std::wstring>& columns) const {
    const auto it = tabSort_.find(tab);
    if (it == tabSort_.end() || it->second.first.empty()) return -1;
    for (size_t i = 0; i < columns.size(); ++i)
        if (columns[i] == it->second.first) return static_cast<int>(i);
    return -1;
}

// Rows at the bottom of a table that are not entries, so no sort moves them: the
// Dashboard's last row is the TOTAL of the counts above it, and it stays where a
// total belongs whether the table is sorted by count, by status or by type.
int MainWindow::pinnedTailRows(int tab) {
    return tab == TAB_DASHBOARD ? 1 : 0;
}

// Is the point on the divider between the grid and the log? The band is only
// eight pixels tall, so the hit test lives in one place: the grab, the
// double-click, the cursor and the highlight all use it.
bool MainWindow::overLogGrip(POINT p) const {
    return logGrip_.Width > 0 && p.x >= logGrip_.X &&
           p.x < logGrip_.X + logGrip_.Width && p.y >= logGrip_.Y &&
           p.y < logGrip_.Y + logGrip_.Height;
}

// Anywhere inside the grid - header, rows or either thumb track. The wheel and the
// cursor both ask "is this pointer over the grid", and the answer has to include the
// bottom track, which is where the sideways bar is.
bool MainWindow::overGrid(POINT p) const {
    return grid_.rc.Width > 0 && p.x >= grid_.rc.X &&
           p.x < grid_.rc.X + grid_.rc.Width && p.y >= grid_.rc.Y &&
           p.y < grid_.rc.Y + grid_.rc.Height;
}

// Double-click on the divider between grid and log: back to the default height.
void MainWindow::resetLogHeight() {
    if (logHeight_ == Theme::kLogHeight) return;
    logHeight_ = Theme::kLogHeight;
    rememberWindowSettings();
    addLocalLog(1, L"Log pane back to its default height.");
    InvalidateRect(hwnd_, nullptr, FALSE);
}

// Puts a table's rows in the order one column gives, and re-orders a parallel
// index list the same way. The plan tabs pass one: it maps a grid row back to the
// staged action behind it, so it has to move with the row or a check box would
// withdraw the wrong change. `pinnedTail` rows at the bottom are left where they
// are - see pinnedTailRows.
void MainWindow::sortTableRows(std::vector<std::vector<std::wstring>>& rows, int col,
                               bool asc, std::vector<int>* aux, int pinnedTail) const {
    if (col < 0) return;
    if (aux && !aux->empty() && aux->size() != rows.size()) return;
    const int movable = std::max(0, static_cast<int>(rows.size()) - std::max(0, pinnedTail));
    std::vector<int> idx;
    idx.reserve(rows.size());
    for (int k = 0; k < movable; ++k) idx.push_back(k);
    const std::wstring empty;
    std::stable_sort(idx.begin(), idx.end(), [&](int p, int q) {
        const std::wstring& x = col < (int)rows[p].size() ? rows[p][col] : empty;
        const std::wstring& y = col < (int)rows[q].size() ? rows[q][col] : empty;
        const int cmp = naturalCompare(x, y);
        return asc ? cmp < 0 : cmp > 0;
    });
    // The pinned rows go back on the end in their own order.
    for (int k = movable; k < (int)rows.size(); ++k) idx.push_back(k);
    std::vector<std::vector<std::wstring>> out;
    out.reserve(rows.size());
    for (int k : idx) out.push_back(std::move(rows[k]));
    rows = std::move(out);
    if (aux && !aux->empty()) {
        std::vector<int> moved;
        moved.reserve(aux->size());
        for (int k : idx) moved.push_back((*aux)[k]);
        *aux = std::move(moved);
    }
}

// A header click: the first click sorts by that column, the next one flips it.
void MainWindow::sortByColumn(int col) {
    if (col < 0 || col >= (int)grid_.columns.size()) return;
    if (grid_.sortCol == col) grid_.sortAsc = !grid_.sortAsc;
    else {
        grid_.sortCol = col;
        grid_.sortAsc = true;
    }
    // Remembered by name, for this tab, and written out to config.json.
    tabSort_[tab_] = { grid_.columns[col].title, grid_.sortAsc };
    if (isPlanTab(tab_)) buildPlanTable(tab_);
    refreshGrid();
    rememberWindowSettings();
    addLocalLog(1, L"Sorted by " + grid_.columns[col].title +
                   (grid_.sortAsc ? L" (A-Z)" : L" (Z-A)"));
    InvalidateRect(hwnd_, nullptr, FALSE);
}

// Double-click on a header border: make that column as wide as its content.
void MainWindow::fitColumnToContent(int col) {
    if (col < 0 || col >= (int)grid_.columns.size()) return;
    gp::Bitmap tmp(1, 1);
    gp::Graphics g(&tmp);
    const int w = grid_.fitColumnWidth(g, *makeFont(g, 12.0f, false), col, 400);
    if (w > 0) {
        grid_.columns[col].width = w;
        colWidths_[{tab_, grid_.columns[col].title}] = w;
        rememberWindowSettings();
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
}

// The width a column should have on this tab: what the user dragged it to, or the
// default for a column of that name. The grid build asks this once and every layout
// pass asks it again, so a window that was made narrow - and had to shrink its
// columns to fit - gives the widths back when it is widened.
int MainWindow::columnWidth(int tab, const std::wstring& name) {
    const auto saved = colWidths_.find({tab, name});
    if (saved != colWidths_.end()) return saved->second;
    return defaultColumnWidth(name);   // gui/ColumnTitles.h
}

void MainWindow::refreshGrid() {
    // The sort belongs to the tab and is remembered by column *name*, so it has
    // to be resolved against this tab's columns before anything is ordered.
    grid_.sortCol = sortIndexFor(tab_, plans_[tab_].columns);
    const auto rememberedSort = tabSort_.find(tab_);
    grid_.sortAsc = rememberedSort != tabSort_.end() ? rememberedSort->second.second : true;
    // On a plan tab the grid lists the job's proposed changes, not its report:
    // that is what can be reviewed, excluded and released.
    if (isPlanTab(tab_) && !planRows_[tab_].empty()) {
        buildPlanTable(tab_);
        // buildPlanTable may have created the column list for the first time.
        grid_.sortCol = sortIndexFor(tab_, plans_[tab_].columns);
    }
    const PlanTable& p = plans_[tab_];
    // Scrolling sideways belongs to the table on the screen, not to the tab: a
    // different set of columns starts at its left edge, while re-listing the same
    // one - a sort, a refresh, a new plan from the same job - keeps showing whatever
    // part of it the user had scrolled to.
    const bool sameColumns = [&] {
        if (grid_.columns.size() != p.columns.size()) return false;
        for (size_t i = 0; i < p.columns.size(); ++i)
            if (grid_.columns[i].title != p.columns[i]) return false;
        return true;
    }();
    grid_.columns.clear();
    for (const auto& c : p.columns)
        grid_.columns.push_back(Grid::Column{c, columnWidth(tab_, c)});
    grid_.setRows(p.rows);
    if (!sameColumns) grid_.scrollX = 0;
    grid_.clampScrollX();
    if (grid_.sortCol >= 0 && (!isPlanTab(tab_) || planRows_[tab_].empty())) {
        // A report table has no index list behind it, so the rows sort here; a
        // plan table was already sorted in buildPlanTable, together with the
        // rows it maps back to.
        sortTableRows(grid_.rows, grid_.sortCol, grid_.sortAsc, nullptr,
                      pinnedTailRows(tab_));
    }
    if (isPlanTab(tab_) && !planRows_[tab_].empty()) {
        // The check box marks a change you have withdrawn; those rows are drawn
        // struck through so they stay visible instead of disappearing.
        std::vector<char> flags(grid_.rows.size(), 0);
        for (size_t i = 0; i < grid_.rows.size() && i < planVisible_[tab_].size(); ++i) {
            const PlanRow& r = planRows_[tab_][planVisible_[tab_][i]];
            flags[i] = r.excluded ? 1 : 0;
            grid_.checked[i] = r.excluded ? 1 : 0;
        }
        grid_.setDimmed(flags);
    }
}

void MainWindow::refreshDashboard() {
    PlanTable t;
    t.columns = {L"media_type", L"status", L"count"};
    if (db_.isOpen()) {
        long long total = 0;
        for (const auto& kv : db_.summaryByTypeAndStatus()) {
            // The key is "<media_type> / <status>".
            const size_t slash = kv.first.find(L" / ");
            const std::wstring type =
                slash == std::wstring::npos ? kv.first : kv.first.substr(0, slash);
            const std::wstring st =
                slash == std::wstring::npos ? L"" : kv.first.substr(slash + 3);
            t.rows.push_back({type, st, std::to_wstring(kv.second)});
            total += kv.second;
        }
        t.rows.push_back({L"TOTAL", L"", std::to_wstring(total)});
    } else {
        t.rows.push_back({L"(database not open)", L"", L""});
    }
    plans_[TAB_DASHBOARD] = std::move(t);
}

void MainWindow::applyJobPlan(const std::wstring& script) {
    int tab = -1;
    if (script == L"scan_inventory") tab = TAB_INVENTORY;
    else if (script == L"cleanup_unnecessary") tab = TAB_CLEANUP;
    else if (script == L"find_duplicates") tab = TAB_DUPES;
    else if (script == L"organize_tv") tab = TAB_TV;
    else if (script == L"organize_movies") tab = TAB_MOVIES;
    else if (script == L"review_queue") tab = TAB_REVIEW;
    else if (script == L"apply_decisions") tab = TAB_APPLY;
    else if (script == L"quarantine") tab = TAB_QUARANTINE;
    else if (script == L"plex_compare") tab = TAB_PLEX;
    // The rows a prune run named - stale or dropped - are worth seeing on the
    // tab whose button starts it. It is not a plan tab: nothing is waiting.
    else if (script == L"prune_stale_rows") tab = TAB_INVENTORY;
    // The split plan is staged in its own tables, not in plan_actions, so the tab
    // is a report tab that happens to hold several views of the same plan: the
    // detect job's report, and the encode pass's.
    else if (script == kSplitScript || script == kSplitEncodeScript) tab = TAB_SPLIT;
    if (tab >= 0 && !runner_->lastPlan.columns.empty()) {
        // A job names its columns the way its CSV report names them, because the
        // report files on disk and the specs quote those names. The grid draws the
        // words a person reads, and on the quarantine and junk tabs those words are
        // the ones its staged plan already used - which is the whole point: the
        // header row must not change when the button is pressed.
        plans_[tab] = runner_->lastPlan;
        for (auto& c : plans_[tab].columns) c = displayColumnName(c);
        reportScript_[tab] = script;
    }
    if (tab == TAB_SPLIT && !runner_->lastPlan.columns.empty()) {
        if (script == kSplitScript) {
            splitSourceTable_ = plans_[TAB_SPLIT];
            splitRunView_ = false;
        } else {
            // The encode pass changes the chunk rows themselves - done, failed,
            // measured, how long it took - so the per-episode view is re-read from
            // the database rather than kept from the report.
            splitRunTable_ = plans_[TAB_SPLIT];
            splitRunView_ = true;
            splitChunksView_ = true;
            // The toolbar gains its "Show encode run" switch with the run: before
            // it there was nothing to show, and after it there is a report worth
            // going back to.
            if (tab_ == TAB_SPLIT) buildToolbar();
        }
        loadSplitTables();
        showSplitView();
    }
}

// ------------------------------------------------------- the plan review (0.8)
//
// A planning job (Cleanup, Duplicates, TV, Movies, Quarantine) writes the
// changes it proposes into plan_actions and leaves the files alone. These
// functions show that proposal: the grid lists one row per proposed change,
// the strip above it counts them and shows where they go. A row is released
// on its own, or everything waiting is released from the Dashboard. Withdrawing
// a row (its check box) keeps it out of every later plan until it is restored.

// static
bool MainWindow::isPlanTab(int tab) {
    switch (tab) {
    case TAB_CLEANUP: case TAB_DUPES: case TAB_TV:
    case TAB_MOVIES:  case TAB_QUARANTINE:
        return true;
    default:
        return false;
    }
}

// static
const wchar_t* MainWindow::planScript(int tab) {
    switch (tab) {
    case TAB_CLEANUP:    return L"cleanup_unnecessary";
    case TAB_DUPES:      return L"find_duplicates";
    case TAB_TV:         return L"organize_tv";
    case TAB_MOVIES:     return L"organize_movies";
    case TAB_QUARANTINE: return L"quarantine";
    default:             return L"";
    }
}

// static
int MainWindow::planTabForScript(const std::wstring& script) {
    for (int t = 0; t < TAB_COUNT; ++t)
        if (isPlanTab(t) && script == planScript(t)) return t;
    return -1;
}

namespace {
// "H:\MO_Video\TV\Breaking Bad\Season 04\x.mkv" -> "H:\MO_Video\TV": the roots
// the plan spreads itself over, for the summary bars.
std::wstring destRootOf(const std::wstring& path) {
    const size_t s1 = path.find_first_of(L"\\/");
    if (s1 == std::wstring::npos) return path;
    const size_t s2 = path.find_first_of(L"\\/", s1 + 1);
    if (s2 == std::wstring::npos) return path;
    const size_t s3 = path.find_first_of(L"\\/", s2 + 1);
    if (s3 == std::wstring::npos) return path;
    return path.substr(0, s3);
}

std::wstring planJoin(const std::wstring& dir, const std::wstring& name) {
    if (name.empty()) return dir;
    if (dir.empty()) return name;
    return (fs::path(dir) / name).wstring();
}

std::wstring planBytes(long long bytes) {
    std::wostringstream o;
    const double b = static_cast<double>(bytes);
    o << std::fixed;
    if (b >= 1e12) o << std::setprecision(1) << b / 1e12 << L" TB";
    else if (b >= 1e9) o << std::setprecision(1) << b / 1e9 << L" GB";
    else if (b >= 1e6) o << std::setprecision(1) << b / 1e6 << L" MB";
    else o << bytes << L" B";
    return o.str();
}
} // namespace

void MainWindow::reloadPlanRows() {
    for (int t = 0; t < TAB_COUNT; ++t) planRows_[t].clear();
    pendingTotal_ = 0;
    pendingBytes_ = 0;
    if (!db_.isOpen()) return;

    const Config cfg = cfgMgr_.load();
    for (const auto& a : db_.planActions()) {
        PlanRow r;
        r.id = a.id;
        r.fileId = a.fileId;
        r.action = a.action;
        r.sourcePath = a.sourcePath;
        r.mediaType = a.mediaType;
        r.finding = a.finding;
        if (a.action == planaction::QUARANTINE)
            // Spell out the folder the mover will choose, so the staged plan shows
            // the same `to` the run's report showed instead of only the quarantine
            // root. A plan staged before the media type was recorded has nothing to
            // build the folder from, and keeps the root.
            r.dest = a.mediaType.empty()
                         ? cfg.quarantineDir
                         : planJoin(cfg.quarantineDir,
                                    quarantineDirFor(a.mediaType, a.reason));
        else if (a.action == planaction::RENAME_DIR)
            r.dest = a.destDir;           // the directory's new full path
        else
            r.dest = planJoin(a.destDir, a.newName);
        r.note = a.detail.empty() ? a.reason : a.detail;
        r.stagedAt = a.stagedAt;
        r.bytes = a.bytes;
        // The summary bars group by the configured root a change lands in, not by
        // the folder of each individual file.
        r.destRoot = planRootForDestination(r.dest, cfg);
        if (r.destRoot.empty()) r.destRoot = destRootOf(r.dest);
        r.failed = (a.status == planstatus::FAILED);
        const int tab = planTabForScript(a.script);
        if (tab < 0) continue;
        planRows_[tab].push_back(std::move(r));
        if (a.status == planstatus::PENDING) {
            ++pendingTotal_;
            pendingBytes_ += a.bytes;
        }
    }
    for (const auto& e : db_.planExclusions()) {
        PlanRow r;
        r.id = 0;                         // an exclusion, not a runnable action
        r.action = std::get<0>(e);
        r.sourcePath = std::get<1>(e);
        r.excluded = true;
        r.note = L"excluded " + std::get<3>(e);
        const int tab = planTabForScript(std::get<2>(e));
        if (tab < 0) continue;
        planRows_[tab].push_back(std::move(r));
    }
    // Waiting first, then the ones that failed, then what you withdrew.
    for (int t = 0; t < TAB_COUNT; ++t) {
        // Staged rows of its own: this tab no longer falls back to a report table.
        if (!planRows_[t].empty()) reportScript_[t].clear();
        std::stable_sort(planRows_[t].begin(), planRows_[t].end(),
                         [](const PlanRow& a, const PlanRow& b) {
                             auto rank = [](const PlanRow& r) {
                                 return r.excluded ? 2 : (r.failed ? 1 : 0);
                             };
                             if (rank(a) != rank(b)) return rank(a) < rank(b);
                             return a.id < b.id;
                         });
    }
}

// Is this plan tab showing a job's *report* rather than a staged plan? A dry run
// reports what it would do and stages nothing, so the grid falls back to the table
// that run produced - the changes it was proposing - and the summary strip has to
// say which of the two is on screen.
bool MainWindow::showsRunReport(int tab) const {
    return isPlanTab(tab) && planRows_[tab].empty() &&
           reportScript_[tab] == planScript(tab) && !plans_[tab].rows.empty();
}

// static
std::vector<std::wstring> MainWindow::planColumnsFor(int tab) {
    if (tab == TAB_QUARANTINE || tab == TAB_CLEANUP) {
        // The table the job's report writes, spelled the way the grid spells a
        // header. Both halves of these jobs - the run that found the files and the
        // plan that waits to release them - list the same files, so they list them
        // with the same words.
        std::vector<std::wstring> shown;
        for (const auto& c : quarantinedFileColumns())
            shown.push_back(displayColumnName(c));
        return shown;
    }
    return { L"action", L"file", L"to", L"why" };
}

// static
std::vector<std::wstring> MainWindow::planCellsFor(int tab, const PlanRow& r) {
    if (tab != TAB_QUARANTINE && tab != TAB_CLEANUP)
        return { r.action, r.sourcePath, r.dest, r.note };
    // The explanation lives in one cell. A row that was released and failed, or
    // withdrawn, carries that in its note: worth keeping in sight, because the
    // grid is where a person reads why a change is dimmed rather than waiting.
    std::wstring reason = r.finding.empty() ? r.note : r.finding;
    if ((r.failed || r.excluded) && !r.note.empty() && r.note != reason)
        reason += L" [" + r.note + L"]";
    return {
        r.fileId ? std::to_wstring(r.fileId) : std::wstring(),
        r.sourcePath,
        r.bytes ? std::to_wstring(r.bytes) : std::wstring(),
        r.mediaType,
        r.action == planaction::QUARANTINE ? L"quarantine" : r.action,
        reason,
        r.dest,
    };
}

// static
const wchar_t* MainWindow::reportRowSubject(int tab) {
    switch (tab) {
    case TAB_TV:
    case TAB_MOVIES:
        return L"one row per series, not per file";
    case TAB_DUPES:
        return L"one row per duplicate group, not per file";
    default:
        // The quarantine and junk tabs report the same rows they stage, so there
        // is nothing to explain about the change of table: there is only one.
        return L"";
    }
}

void MainWindow::buildPlanTable(int tab) {
    // A dry run staged nothing, so rebuilding this tab's table would replace the
    // report the run just wrote with an empty one: the grid would go blank right
    // after a job listed a couple of thousand changes. Keep the report instead -
    // but still say what is staged, because showing a report means nothing is: the
    // counts and the row map belong to the staged table, and leaving the old ones
    // behind kept the strip claiming changes were waiting after the plan had been
    // cleared, and kept a grid row mapped to an action that no longer exists.
    if (showsRunReport(tab)) {
        planSummary_[tab] = PlanSummary{};
        planVisible_[tab].clear();
        return;
    }
    PlanTable t;
    t.columns = planColumnsFor(tab);
    planVisible_[tab].clear();
    PlanSummary s;
    std::map<std::wstring, std::pair<long long, long long>> byAction;
    std::map<std::wstring, long long> byDest;
    const std::vector<PlanRow>& rows = planRows_[tab];
    for (size_t i = 0; i < rows.size(); ++i) {
        const PlanRow& r = rows[i];
        if (r.excluded) {
            ++s.excluded;
        } else {
            if (r.failed) ++s.failed;
            else {
                ++s.pending;
                s.bytes += r.bytes;
                auto& cell = byAction[r.action];
                ++cell.first;
                cell.second += r.bytes;
                byDest[r.destRoot] += r.bytes;
            }
        }
        // A withdrawn row is only listed when asked for, and then struck out.
        if (r.excluded && !showExcluded_) continue;
        t.rows.push_back(planCellsFor(tab, r));
        planVisible_[tab].push_back(static_cast<int>(i));
    }
    for (const auto& kv : byAction)
        s.actions.emplace_back(kv.first, kv.second.first, kv.second.second);
    std::vector<std::pair<std::wstring, long long>> dests(byDest.begin(), byDest.end());
    std::sort(dests.begin(), dests.end(),
              [](const std::pair<std::wstring, long long>& a,
                 const std::pair<std::wstring, long long>& b) { return a.second > b.second; });
    s.destinations = std::move(dests);
    planSummary_[tab] = s;
    // A header click re-orders the grid; planVisible_ has to follow, since it is
    // what maps a grid row back to the staged action behind it. The column is
    // resolved by name, which is what the tab remembers.
    const int sortCol = sortIndexFor(tab, t.columns);
    const auto sortIt = tabSort_.find(tab);
    const bool sortAsc = sortIt != tabSort_.end() ? sortIt->second.second : true;
    if (sortCol >= 0)
        sortTableRows(t.rows, sortCol, sortAsc, &planVisible_[tab]);
    plans_[tab] = std::move(t);
}

void MainWindow::syncPlanButtons() {
    const bool planTab = isPlanTab(tab_);
    const bool hasRows = planTab && !planVisible_[tab_].empty();
    for (auto& b : buttons_) {
        if (b.id == ID_APPLY_ALL)
            b.enabled = !dryRun_ && pendingTotal_ > 0;
        else if (b.id == ID_RELEASE_ONE)
            b.enabled = !dryRun_ && hasRows;
        else if (b.id == ID_EXCLUDE_ONE)
            b.enabled = hasRows;
    }
}

void MainWindow::releaseSelectedAction() {
    if (dryRun_) {
        addLocalLog(2, L"Dry run is on: a planned change cannot be released. "
                       L"Switch Dry run off to change files.");
        return;
    }
    if (grid_.sel < 0 || grid_.sel >= (int)planVisible_[tab_].size()) {
        addLocalLog(2, L"Select a row of the plan first.");
        return;
    }
    const PlanRow& r = planRows_[tab_][planVisible_[tab_][grid_.sel]];
    if (r.excluded) {
        addLocalLog(2, L"That change is excluded. Clear its check box to plan it "
                       L"again, then release it.");
        return;
    }
    const long long id = r.id;
    const std::wstring what = r.action + L" " + r.sourcePath;
    addLocalLog(1, L"[PLAN] Releasing " + what);
    runJob(L"apply_plan", [id, what](JobContext& ctx) {
        const PlanActionRunResult r = executePlanAction(
            *ctx.db, *ctx.log, id, ctx.cfg, ctx.mode == runmode::DRY_RUN);
        return JobOutcome{ r.ok, (r.ok ? L"Done: " : L"Failed: ") + what +
                                          L" - " + r.message };
    });
}

void MainWindow::togglePlanExclusion(int row) {
    if (!db_.isOpen()) return;
    if (row < 0 || row >= (int)planVisible_[tab_].size()) return;
    const PlanRow& r = planRows_[tab_][planVisible_[tab_][row]];
    if (r.excluded) {
        restorePlanAction(db_, r.action, r.sourcePath);
        addLocalLog(1, L"[PLAN] Exclusion withdrawn: " + r.action + L" " + r.sourcePath +
                       L" - the next run of that job may propose it again.");
    } else {
        excludePlanAction(db_, r.action, r.sourcePath, planScript(tab_),
                          L"excluded in the GUI");
        addLocalLog(1, L"[PLAN] Change excluded: " + r.action + L" " + r.sourcePath +
                       L" - it will not be planned again until you restore it.");
    }
    reloadPlanRows();
    buildPlanTable(tab_);
    refreshGrid();
    syncPlanButtons();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::applyAllPlanActions() {
    if (dryRun_) {
        addLocalLog(2, L"Dry run is on: nothing can be applied. Switch Dry run off "
                       L"to change files.");
        return;
    }
    if (pendingTotal_ <= 0) {
        addLocalLog(2, L"No planned changes are waiting.");
        return;
    }
    addLocalLog(1, L"[PLAN] Applying " + std::to_wstring(pendingTotal_) +
                   L" planned change(s), " + planBytes(pendingBytes_) + L"...");
    runJob(L"apply_plan", [](JobContext& ctx) { return applyStagedPlan(ctx, L""); });
}

void MainWindow::drawPlanSummary(gp::Graphics& g, const gp::Font& ui, const gp::Font& bold) {
    if (summaryRc_.Width <= 0 || summaryRc_.Height <= 0) return;
    const PlanSummary& s = planSummary_[tab_];
    gp::SolidBrush panel(Theme::kPanel);
    g.FillRectangle(&panel, summaryRc_);
    gp::Pen border(Theme::kGridline);
    g.DrawRectangle(&border, summaryRc_.X, summaryRc_.Y,
                    summaryRc_.Width - 1, summaryRc_.Height - 1);

    const int pad = 10;
    const int innerW = summaryRc_.Width - 2 * pad;
    int y = summaryRc_.Y + 7;

    // Line 1: how much is waiting, in which mode.
    std::wostringstream head;
    const bool staged = s.pending + s.failed + s.excluded > 0;
    const bool report = showsRunReport(tab_);
    // A dry run reports what a job would do and stages nothing on purpose, so this
    // box is empty after one by design. Saying only "no planned changes for this
    // job yet - run it in dry run" sent people back to the run they had just
    // watched finish, so after a dry run the box talks about that run instead.
    const bool dryRunHere = lastJobDryRun_ && lastJobScript_ == planScript(tab_);
    // A run that stopped with an error is not a dry run that chose to stage nothing:
    // it would have staged them and could not get that far. After a failure the box
    // says so, instead of telling someone to switch "Dry run" off - which sends them
    // back to the button that just failed.
    const bool failedHere = !lastJobOk_ && lastJobScript_ == planScript(tab_);
    if (staged) {
        head << (dryRun_ ? L"DRY RUN - planned changes cannot be released yet: "
                         : L"Planned changes: ")
             << std::to_wstring(s.pending) << L" waiting";
        if (s.bytes > 0) head << L", " << planBytes(s.bytes);
        if (s.failed) head << L", " << std::to_wstring(s.failed) << L" failed";
        if (s.excluded) head << L", " << std::to_wstring(s.excluded) << L" excluded";
        // On the tabs whose report and plan are two different tables, say which one
        // this is and what the other one counted.
        const std::wstring subject = reportRowSubject(tab_);
        if (!subject.empty())
            head << L"  The grid is the staged plan, one row per change; that job's"
                 L" report was " << subject << L".";
    } else if (report) {
        head << (failedHere
                     ? L"Report from a run that stopped with an error: this far it got,"
                       L" and nothing is staged to release."
                     : L"Report from a dry run: this is what the job would have done, and"
                       L" nothing is staged to release.");
    } else if (failedHere) {
        head << L"The last run stopped with an error: it staged nothing.";
    } else if (dryRunHere) {
        head << L"No plan is staged here: a dry run only reports what the job would do.";
    } else {
        head << (reviewPlan_ ? L"No planned changes for this job yet."
                             : L"Nothing waiting: this job applies its plan at once.");
        head << (dryRun_ ? L" Run it in dry run to see what it would do."
                         : (reviewPlan_ ? L" Run it to see what it would change."
                                        : L" Switch \"Review plan before applying\" back on"
                                          L" to review changes first."));
    }
    drawText(g, gp::Rect(summaryRc_.X + pad, y, innerW, 18), head.str(), bold,
             staged ? Theme::kText : Theme::kTextDim);
    y += 22;

    // Line 2 (only when there is no plan to review): what the last run of this job
    // reported, and the switch that turns that report into a plan you can release
    // row by row. Those numbers were visible only in the log and status line, two
    // places away from the box that stayed empty.
    if (!staged) {
        // Which table the grid is holding, and what one of its rows means. A plan
        // tab can show the report a run wrote or the changes that run staged, and
        // on the organize and duplicate tabs those two tables are about different
        // things - a series, a duplicate group, a file - so the strip names the one
        // that is on screen (0.19).
        const std::wstring subject = reportRowSubject(tab_);
        std::wostringstream note;
        if (failedHere) {
            note << L"Last run failed: " << lastJobMessage_;
            if (report)
                note << L"  The grid shows that run's report: "
                     << plans_[tab_].rows.size() << L" row(s)"
                     << (subject.empty() ? std::wstring(L".")
                                         : L", " + subject + L".");
        } else if (report || dryRunHere) {
            note << L"Last run: " << lastJobMessage_;
            if (report)
                note << L"  The grid shows the report, not a staged plan: "
                     << plans_[tab_].rows.size() << L" row(s)"
                     << (subject.empty() ? std::wstring(L".")
                                         : L", " + subject + L".");
            note << (reviewPlan_
                         ? L"  Switch \"Dry run\" off and run it again to put those"
                           L" changes here, one row at a time."
                         : L"  Switch \"Dry run\" off and run it again to make them.");
        } else if (!lastJobMessage_.empty() && lastJobScript_ == planScript(tab_)) {
            note << L"Last run: " << lastJobMessage_;
        }
        if (!note.str().empty()) {
            drawText(g, gp::Rect(summaryRc_.X + pad, y, innerW, 18), note.str(), ui,
                     Theme::kTextDim);
            y += 22;
        }
    }

    // Line 3: one chip per kind of change, with its count and size.
    int x = summaryRc_.X + pad;
    for (const auto& kv : s.actions) {
        std::wostringstream chip;
        chip << std::get<0>(kv) << L"  " << std::to_wstring(std::get<1>(kv));
        if (std::get<2>(kv) > 0) chip << L"  (" << planBytes(std::get<2>(kv)) << L")";
        const std::wstring label = fitText(g, chip.str(), ui, 420.0f);
        // MeasureString with no layout box answers "the tightest box it can
        // squeeze the text into", which wraps; measure the way fitText does.
        const gp::RectF big(0.0f, 0.0f, 100000.0f, 20.0f);
        gp::RectF box;
        g.MeasureString(label.c_str(), static_cast<int>(label.size()), &ui, big, &box);
        const int textW = static_cast<int>(box.Width) + 2;
        const int w = textW + 20;
        if (x + w > summaryRc_.X + summaryRc_.Width - pad) break;
        gp::SolidBrush cb(Theme::kHeader);
        g.FillRectangle(&cb, gp::Rect(x, y, w, 20));
        gp::Pen cp(Theme::kBorder);
        g.DrawRectangle(&cp, x, y, w - 1, 19);
        drawText(g, gp::Rect(x + 10, y, textW, 20), label, ui, Theme::kText);
        x += w + 8;
    }
    y += 26;

    // Line 4: one bar, split by destination root - where all this is going.
    if (!s.destinations.empty()) {
        long long total = 0;
        for (const auto& d : s.destinations) total += d.second;
        const gp::Color palette[] = {
            gp::Color(0xFF, 0x2E, 0x8B, 0xC6), gp::Color(0xFF, 0x4F, 0xA0, 0x6A),
            gp::Color(0xFF, 0xC8, 0x8A, 0x3C), gp::Color(0xFF, 0x9A, 0x5B, 0xB8),
            gp::Color(0xFF, 0xB0, 0x4A, 0x4A), gp::Color(0xFF, 0x6F, 0x8E, 0xC1),
        };
        const int barTop = y;
        const int barH = 10;
        int segX = summaryRc_.X + pad;
        std::wostringstream legend;
        const int shown = static_cast<int>(std::min<size_t>(s.destinations.size(), 6));
        for (size_t i = 0; i < s.destinations.size(); ++i) {
            const double frac = total > 0
                                    ? static_cast<double>(s.destinations[i].second) /
                                          static_cast<double>(total)
                                    : 1.0 / static_cast<double>(s.destinations.size());
            const int segW = std::max(2, static_cast<int>(frac * innerW + 0.5));
            if (segX + segW > summaryRc_.X + pad + innerW) break;
            gp::SolidBrush sb(palette[i % (sizeof(palette) / sizeof(palette[0]))]);
            g.FillRectangle(&sb, gp::Rect(segX, barTop, segW, barH));
            if (i < static_cast<size_t>(shown)) {
                if (i) legend << L"   ";
                legend << L"\u25a0 " << s.destinations[i].first << L" "
                       << planBytes(s.destinations[i].second);
            }
            segX += segW;
        }
        y = barTop + barH + 4;
        if (shown < s.destinations.size())
            legend << L"   +" << std::to_wstring(s.destinations.size() - shown) << L" more";
        drawText(g, gp::Rect(summaryRc_.X + pad, y, innerW, 16),
                 fitText(g, legend.str(), ui, static_cast<float>(innerW)), ui,
                 Theme::kTextDim);
    }
}


// ---------------------------------------------------------------------- jobs

void MainWindow::runJob(const wchar_t* script, std::function<JobOutcome(JobContext&)> fn) {
    if (!runner_) return;
    if (runner_->busy()) {
        addLocalLog(2, L"A job is already running.");
        return;
    }
    if (!db_.isOpen()) {
        addLocalLog(3, L"The database is not open; cannot run jobs.");
        return;
    }
    // A new job starts with nothing to show yet: no counts and no fraction, so the
    // bar is stripes and the label alone until the job reports its first tick.
    progress_.frac = -1.0;
    progress_.done = 0;
    progress_.total = 0;
    progress_.label = std::wstring(L"Starting ") + script;
    setJobButtonsEnabled(false);
    if (!runner_->start(script, std::move(fn))) {
        addLocalLog(2, L"Failed to start job.");
        setJobButtonsEnabled(true);
        return;
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::testIntegration(int id) {
    if (id == ID_TEST_LLM) {
        runJob(L"test_llm", [](JobContext& ctx) {
            LlmClient llm(ctx.cfg);
            const bool ok = llm.available();
            return JobOutcome{ok, ok ? L"LLM endpoint reachable"
                                     : L"LLM unavailable: " + llm.lastError()};
        });
    } else if (id == ID_TEST_TVDB) {
        runJob(L"test_tvdb", [this](JobContext& ctx) {
            TvdbClient tvdb(ctx.cfg, db_);
            const bool ok = tvdb.loginOk();
            return JobOutcome{ok, ok ? L"TVDB login OK"
                                     : L"TVDB login failed: " + tvdb.lastError()};
        });
    } else if (id == ID_TEST_TMDB) {
        runJob(L"test_tmdb", [](JobContext& ctx) {
            TmdbClient tmdb(ctx.cfg);
            std::wstring detail;
            const bool ok = tmdb.ping(&detail);
            return JobOutcome{ok, ok ? detail : L"TMDB test failed: " + detail};
        });
    }
}

// ------------------------------------------------------------------- settings

void MainWindow::showSettingsForm(bool visible) {
    for (HWND e : edits_)
        if (e) ShowWindow(e, visible ? SW_SHOW : SW_HIDE);
}

void MainWindow::layoutSettingsForm() {
    const int editX = grid_.rc.X + 230;
    const int formW = grid_.rc.Width - 30;

    // Advanced: up to three captioned columns - how series names are matched,
    // what a job may move, and what the Plex library means. They sit to the right
    // of the path/key edits whenever the window is wide enough, otherwise the
    // whole area stacks below them. A column is only added when it really fits
    // beside a still-usable form column: advOrigin_ also anchors the heading
    // onPaint draws, so both places stay in sync.
    const int advW = advLabelWidth();
    const int gap = kAdvColumnGap;
    const int minFormW = 220;             // path/key edits never get narrower
    const int gridRight = grid_.rc.X + grid_.rc.Width - 4;
    const bool sideBySide = advSideBySide(grid_.rc.X, grid_.rc.Width, advW);
    const int columns = advColumnsFor(grid_.rc.X, grid_.rc.Width, advW);
    const int advSpan = columns * advW + (columns - 1) * gap;
    int w = std::min(std::min(560, formW), formW - 230); // never past the right edge
    if (sideBySide)
        w = std::max(minFormW, std::min(w, gridRight - (grid_.rc.X + 230) - 40 - advSpan));
    const int advX = sideBySide ? editX + w + 40 : grid_.rc.X + 4;
    // Stacked: below the last visible form row (the Advanced numbers do not
    // occupy a row of their own). These are the unscrolled positions: how far the
    // content overflows decides whether the tab scrolls at all, and the scroll is
    // only applied to the drawing once that is known.
    // The form's last row is the split-encode folders list, so the block below it
    // starts after kFormRows rows rather than after one named field.
    const int formBottom = grid_.rc.Y + kFormRows * formPitch_;
    const int advYBase = sideBySide ? grid_.rc.Y : formBottom + 8;
    advWidth_ = advW;
    advColumns_ = columns;
    advCol2X_ = advColumns_ >= 2 ? advX + advW + gap : advX;
    advCol3X_ = advColumns_ >= 3 ? advCol2X_ + advW + gap : advCol2X_;

    // Each column holds its own switches, one optional group caption, and then
    // its own numeric fields. Counting that first lets the row pitch shrink when
    // the window is short, which keeps as much of the block above the log panel as
    // a readable pitch allows: the labels are painted on the window, and the log
    // panel paints over anything drawn below it. The counts and the pitch come from
    // the same helpers the window's vertical budget is computed with (onSize), so
    // the block that is measured is the block that is drawn.
    AdvancedRows advRows[3];
    advancedCounts(advColumns_, advRows);
    const int availH = log_.rc.Y - 8 - advYBase;
    const int pitch = advPitchFor(availH, advRows, advColumns_,
                                  advColumns_ >= 3 ? kAdvWidePitch : kAdvNarrowPitch);
    const int contentBottom =
        std::max(formBottom, advYBase + advHeightNeed(advRows, advColumns_, pitch));
    settingsContentBottom_ = contentBottom;

    // What still does not fit below the log is scrolled rather than cut off.
    const int bandTop = grid_.rc.Y;
    const int bandBottom = log_.rc.Y - kFormLogGap;
    const int bandH = bandBottom > bandTop ? bandBottom - bandTop : 0;
    settingsScrollMax_ = settingsScrollMax(bandH, contentBottom - bandTop);
    settingsScroll_ = clampSettingsScroll(settingsScroll_, settingsScrollMax_);
    const int scroll = settingsScroll_;
    const int advY = advYBase - scroll;
    formY0_ = bandTop - scroll;
    const SettingsThumb thumb = settingsThumb(bandTop, bandH, bandH,
                                              contentBottom - bandTop, scroll);
    settingsBar_ = gp::Rect(grid_.rc.X + grid_.rc.Width - kSettingsBarWidth - 2,
                            bandTop, kSettingsBarWidth, bandH);
    settingsThumb_ = gp::Rect(settingsBar_.X, thumb.top, settingsBar_.Width, thumb.height);
    if (settingsScrollMax_ == 0)
        settingsBar_ = settingsThumb_ = gp::Rect(0, 0, 0, 0);

    // Both drive lists and the split-encode folders leave room on their right for a
    // pencil button, and the data folder and the split output folder for their
    // "..." pickers.
    const int drivesW = std::max(120, w - 36);
    for (int i = 0; i < kFieldCount; ++i) {
        // The Advanced numbers follow their column instead of this grid, and the
        // fields with a button beside them get their own width.
        if (!edits_[i]) continue;
        const bool withButton = (i == kFieldSourceDrives || i == kFieldPlexDrives ||
                                 i == kFieldSplitRoots || i == kFieldSplitOut ||
                                 i == kFieldSplitEncoder || i == kFieldDataDir);
        if (!withButton && isNumericField(i)) continue;
        const int y = formY0_ + fieldRow(i) * formPitch_;
        // A scrolled-off edit box is hidden rather than moved: it is a real window,
        // and one sitting over the toolbars or the log would both show through and
        // catch clicks meant for them.
        const bool offView = settingsOffView(gp::Rect(0, y, 0, 26));
        ShowWindow(edits_[i], offView ? SW_HIDE : SW_SHOWNA);
        if (offView) continue;
        MoveWindow(edits_[i], editX, y, withButton ? drivesW : w,
                   std::min(26, formPitch_ - 2), TRUE);
    }
    for (auto& b : buttons_) {
        const int field = b.id == ID_EDIT_PLEX_DRIVES ? kFieldPlexDrives
                        : b.id == ID_EDIT_DRIVES      ? kFieldSourceDrives
                        : b.id == ID_EDIT_SPLIT_ROOTS ? kFieldSplitRoots
                        : b.id == ID_BROWSE_SPLIT_OUT ? kFieldSplitOut
                        : b.id == ID_BROWSE_HANDBRAKE ? kFieldSplitEncoder
                        : b.id == ID_BROWSE_DATA      ? kFieldDataDir : -1;
        if (field < 0) continue;
        b.rc = gp::Rect(editX + drivesW + 6, formY0_ + fieldRow(field) * formPitch_ - 1,
                        30, std::min(28, formPitch_));
    }

    advOrigin_ = gp::Rect(advX, advY, 0, 0);
    int y[3] = { advY + 52, advY + 52, advY + 52 }; // heading + column caption
    advCaptions_.clear();
    const int colX[3] = { advX, advCol2X_, advCol3X_ };
    for (auto& c : checks_) {
        if (c.id < ID_ADV_SPLIT_TITLES) continue;     // toolbar checkboxes stay put
        const int col = advColumn(c.id, advColumns_);
        const int x = colX[col];
        // A group inside a column gets a caption of its own so the switches
        // below it are readable; when the Plex switches have their own column,
        // that column's caption already says it.
        if (const wchar_t* sub = subCaption(c.id, advColumns_)) {
            advCaptions_.push_back({ gp::Rect(x, y[col], advW, 16), sub });
            y[col] += kAdvCaptionRow;
        }
        c.rc = gp::Rect(x, y[col],
                        std::min(advW, grid_.rc.X + grid_.rc.Width - x - 4), pitch - 2);
        y[col] += pitch;
    }
    // Each column's numeric fields follow that column's own checkboxes, label to
    // the left: folder levels in the matching column, the two quarantine/language
    // limits in the quarantine column, the two target heights in the Plex column
    // (which is column 0 when the window is too narrow for a third), and the
    // probe allowance with the switches about reading files.
    advEditOff_ = std::max(96, std::min(182, advW - 64));
    int numY[3] = { y[0] + 6, y[1] + 6, y[2] + 6 };
    for (int i = 0; i < kNumFieldCount; ++i) {
        const int col = numericColumn(i, advColumns_);
        const int field = numericFields()[i];
        advNumX_[i] = colX[col];
        advNumY_[i] = numY[col];
        numY[col] += kAdvNumberRow;
        if (!edits_[field]) continue;
        const bool offView = settingsOffView(gp::Rect(0, advNumY_[i], 0, 26));
        ShowWindow(edits_[field], offView ? SW_HIDE : SW_SHOWNA);
        if (offView) continue;
        MoveWindow(edits_[field], advNumX_[i] + advEditOff_, advNumY_[i], 56, 26, TRUE);
    }
}

// The band the Settings tab paints in: everything from the first form row down to
// just above the log's drag handle. Anything the tab holds that falls outside it is
// scrolled, not painted over its neighbours.
gp::Rect MainWindow::settingsBand() const {
    const int top = grid_.rc.Y;
    const int bottom = log_.rc.Y - kFormLogGap;
    return bottom > top ? gp::Rect(grid_.rc.X, top, grid_.rc.Width, bottom - top)
                        : gp::Rect(0, 0, 0, 0);
}

// True when a row at these coordinates sits outside the visible band, so it must be
// hidden (edit boxes) or skipped (checkbox clicks).
bool MainWindow::settingsOffView(const gp::Rect& rc) const {
    const gp::Rect band = settingsBand();
    if (band.Height <= 0) return false;
    return rc.Y + rc.Height <= band.Y || rc.Y >= band.Y + band.Height;
}

void MainWindow::setSettingsScroll(int to) {
    const int want = clampSettingsScroll(to, settingsScrollMax_);
    if (want == settingsScroll_) return;
    settingsScroll_ = want;
    layoutSettingsForm();      // the edit boxes move with the painted rows
    InvalidateRect(hwnd_, nullptr, FALSE);
}

// static
const int* MainWindow::numericFields() {
    static const int fields[kNumFieldCount] = {
        kFieldFolderLevels, kFieldQuarantineShare, kFieldSilentYear,
        kFieldMovieHeight, kFieldTvHeight,
        kFieldProbeTimeout, kFieldProbeLocalMB, kFieldProbeShareMB,
        kFieldProbeMargin, kFieldProbeSpinUp,
        kFieldSplitBlackSeconds, kFieldSplitBlackPixels, kFieldSplitWindow,
        kFieldSplitTimeout, kFieldSplitMaxParts,
        kFieldSplitEncodeTimeout, kFieldSplitEncodePasses,
    };
    return fields;
}

// static
int MainWindow::numericColumn(int index, int columns) {
    // Which column each number stacks under, as configured above: the folder
    // levels in the matching column, the share cap and the silent year under what a
    // job may move, the two Plex target heights in the Plex column (column 0 when
    // there is no third), and the five numbers the probe allowance is built from
    // with the switches about reading files. The split-file numbers join the
    // switches that use them, in the second column.
    static const int raw[kNumFieldCount] = {
        0, 1, 1, -1, -1, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    };
    const int plexCol = columns >= 3 ? 2 : 0;
    const int col = raw[index] < 0 ? plexCol : raw[index];
    return col < columns ? col : columns - 1;
}

void MainWindow::advancedCounts(int columns, AdvancedRows cols[3]) const {
    for (int c = 0; c < 3; ++c) cols[c] = AdvancedRows{};
    for (const auto& c : checks_) {
        if (c.id < ID_ADV_SPLIT_TITLES) continue;   // toolbar checkboxes stay put
        const int col = advColumn(c.id, columns);
        ++cols[col].switches;
        if (subCaption(c.id, columns)) ++cols[col].captions;
    }
    for (int i = 0; i < kNumFieldCount; ++i)
        ++cols[numericColumn(i, columns)].numbers;
}

// static
bool MainWindow::isNumericField(int field) {
    const int* fields = numericFields();
    for (int i = 0; i < kNumFieldCount; ++i)
        if (fields[i] == field) return true;
    return false;
}

// Which Advanced column a switch belongs to: 0 = how names are matched and the
// general organizing flags, 1 = what a job is allowed to move, 2 = the Plex
// library. The language switches follow the rule they configure, so the caption
// above a column stays true for everything under it. With only two columns the
// Plex switches join the column they relate to instead of forming their own.
// Group caption above a switch, or nullptr when the switch starts a group
// nothing needs to explain. With three Advanced columns the Plex switches have a
// captioned column of their own, so only the two narrower layouts need extra
// captions to say what the switches under them mean.
// static
const wchar_t* MainWindow::subCaption(int id, int columns) {
    if (id == ID_ADV_LANG) return L"Audio language rule";
    // The five numbers under these switches belong to them, and a caption is the
    // only thing that says so.
    if (id == ID_ADV_SPLIT_MULTI) return L"Split-file encodes";
    if (id == ID_ADV_PLEX_MARK && columns < 3) return L"Plex library";
    if (id == ID_ADV_PLEX_CODEC && columns == 2) return L"Plex copy rules";
    return nullptr;
}

// static
int MainWindow::advColumn(int id, int columns) {
    if (columns >= 3) {
        if (id >= ID_ADV_PLEX_MARK) return 2;      // the Plex column
        if (id >= ID_ADV_QUAR_UNUSABLE) return 1;  // quarantine + audio language
        return 0;                                  // matching + general
    }
    if (columns == 2) {
        // Too narrow for a column of its own: the switches about *scanning* the
        // Plex library join the matching column, the ones about *comparing*
        // copies join the quarantine column. That keeps both columns short
        // enough for the numbers under them to stay above the log panel.
        if (id >= ID_ADV_PLEX_CODEC) return 1;
        if (id >= ID_ADV_PLEX_MARK) return 0;
        if (id >= ID_ADV_QUAR_UNUSABLE) return 1;
        return 0;
    }
    return 0;
}

// Width every Advanced checkbox row needs: the box plus the widest label,
// measured with the same 12 px Segoe UI the widgets draw with. A fixed
// 8 px-per-character estimate used to clip the longest labels.
int MainWindow::advLabelWidth() {
    static int cached = 0;
    if (cached) return cached;
    gp::Graphics g(hwnd_);
    const gp::Font* f = makeFont(g, 12.0f, false);
    for (const auto& c : checks_) {
        if (c.id < ID_ADV_SPLIT_TITLES) continue;
        gp::RectF box;
        g.MeasureString(c.label.c_str(), static_cast<INT>(c.label.size()), f,
                        gp::PointF(0.f, 0.f), &box);
        cached = std::max(cached, static_cast<int>(std::ceil(box.Width)) + 36);
    }
    if (!cached) cached = 280; // no Advanced rows to measure: keep the old width
    return cached;
}

void MainWindow::loadSettingsForm() {
    const Config cfg = cfgMgr_.load();
    auto set = [&](int i, const std::wstring& v) {
        if (edits_[i]) SetWindowTextW(edits_[i], v.c_str());
    };
    auto joinList = [](const std::vector<std::wstring>& v) {
        std::wstring s;
        for (size_t i = 0; i < v.size(); ++i) {
            if (i) s += L";";
            s += v[i];
        }
        return s;
    };
    set(kFieldSourceDrives, joinList(cfg.sourceDrives));
    set(kFieldPlexDrives, joinList(cfg.plexDrives));
    set(1, cfg.tvDestinationRoot);
    set(2, cfg.movieDestinationRoot);
    set(3, cfg.quarantineDir);
    set(4, cfg.llmBaseUrl);
    set(5, cfg.llmModel);
    set(6, cfg.llmApiKey);
    set(7, cfg.tvdbApiKey);
    set(8, cfg.tvdbPin);
    set(9, cfg.tmdbApiKey);
    set(10, std::to_wstring(cfg.maxPathLength));
    set(11, std::to_wstring(cfg.maxNameLength));
    set(kFieldFolderLevels, std::to_wstring(cfg.matchFolderLevels));
    set(kFieldQuarantineShare, std::to_wstring(cfg.quarantineMaxSharePercent));
    set(kFieldSilentYear, std::to_wstring(cfg.languageSilentYearBefore));
    set(kFieldMovieHeight, std::to_wstring(cfg.plexMovieHeight));
    set(kFieldTvHeight, std::to_wstring(cfg.plexTvHeight));
    set(kFieldProbeTimeout, std::to_wstring(cfg.probeTimeoutSeconds));
    set(kFieldProbeLocalMB, std::to_wstring(cfg.probeLocalMBPerSecond));
    set(kFieldProbeShareMB, std::to_wstring(cfg.probeShareMBPerSecond));
    set(kFieldProbeMargin, std::to_wstring(cfg.probeMarginPercent));
    set(kFieldProbeSpinUp, std::to_wstring(cfg.probeSpinUpSeconds));
    set(kFieldSplitBlackPixels, std::to_wstring(cfg.splitBlackPixelPercent));
    set(kFieldSplitWindow, std::to_wstring(cfg.splitScanWindowSeconds));
    set(kFieldSplitTimeout, std::to_wstring(cfg.splitScanTimeoutSeconds));
    set(kFieldSplitMaxParts, std::to_wstring(cfg.splitMaxParts));
    set(kFieldSplitEncodeTimeout, std::to_wstring(cfg.splitEncodeTimeoutSeconds));
    set(kFieldSplitEncodePasses, std::to_wstring(cfg.splitEncodePasses));
    // The shortest black run that counts as a cut seam is a fraction of a second,
    // and the field should read "0.6" rather than "0.600000".
    {
        std::wstring secs = std::to_wstring(cfg.splitBlackSeconds);
        while (secs.size() > 1 && secs.back() == L'0') secs.pop_back();
        if (secs.size() > 1 && secs.back() == L'.') secs.pop_back();
        set(kFieldSplitBlackSeconds, secs);
    }
    set(kFieldSplitRoots, joinList(cfg.splitRoots));
    set(kFieldSplitOut, cfg.splitOutputRoot);
    set(kFieldSplitEncoder, cfg.splitHandBrakePath);
    set(kFieldSplitPreset, cfg.splitPreset);
    set(kFieldDataDir, cfg.dataDir);
    std::wstring noDialogue;
    for (size_t i = 0; i < cfg.languageNoDialogueTitles.size(); ++i) {
        if (i) noDialogue += L";";
        noDialogue += cfg.languageNoDialogueTitles[i];
    }
    set(kFieldNoDialogueTitles, noDialogue);
    dryRun_ = cfg.dryRun;
    llmFallback_ = cfg.useLlmFallback;
    splitTitles_ = cfg.matchSplitTitles;
    folderSeries_ = cfg.matchFolderSeries;
    rawTitleFirst_ = cfg.matchRawTitleFirst;
    dupesSeries_ = cfg.dupesUseSeriesName;
    folderSeasons_ = cfg.parseFolderSeasons;
    movieFolders_ = cfg.parseMovieFolders;
    looseDirs_ = cfg.looseSeasonDirs;
    tvRetry_ = cfg.tvRetryUnmatched;
    removeEmptyDirs_ = cfg.removeEmptySourceDirs;
    partialSeasons_ = cfg.organizePartialSeasons;
    normalizePaths_ = cfg.normalizePaths;
    reviewPlan_ = cfg.reviewPlannedChanges;
    pruneRows_ = cfg.pruneMissingSourceRows;
    quarUnusable_ = cfg.quarantineUnusable;
    quarUnrecognized_ = cfg.quarantineUnrecognized;
    quarNames_ = cfg.quarantineUnparseable;
    quarLowConf_ = cfg.quarantineLowConfidence;
    quarVerify_ = cfg.verifyProbeBeforeQuarantine;
    langRule_ = cfg.quarantineWrongAudioLanguage;
    langSubs_ = cfg.languageAcceptPreferredSubs;
    langUnknownAudio_ = cfg.languageFlagUnknownAudio;
    langUnknownSubs_ = cfg.languageUnknownSubsAreMissing;
    langAliases_ = cfg.languageMatchAliasTags;
    langNoDialogue_ = cfg.languageExemptNoDialogue;
    splitMulti_ = cfg.splitRecognizeMulti;
    splitCuts_ = cfg.splitDetectCuts;
    splitTvdb_ = cfg.splitUseTvdbRuntimes;
    splitEst_ = cfg.splitAllowEstimatedCuts;
    splitEncFlag_ = cfg.splitEncodeFlagged;
    plexMark_ = cfg.plexMarkCurated;
    plexHash_ = cfg.plexHashFiles;
    plexDetail_ = cfg.plexBackfillProbe;
    plexProbe_ = cfg.plexCompareProbe;
    plexProcess_ = cfg.plexAllowJobs;
    plexCodec_ = cfg.plexRuleCodec;
    plexSize_ = cfg.plexRuleHeight;
    plexAudio_ = cfg.plexRuleAudio;
    plexSubs_ = cfg.plexRuleSubs;
    plexAnime_ = cfg.plexRuleAnime;
}

static std::vector<std::wstring> splitSemi(const std::wstring& s) {
    std::vector<std::wstring> out;
    std::wstring cur;
    for (wchar_t ch : s) {
        if (ch == L';') {
            if (!cur.empty()) out.push_back(cur);
            cur.clear();
        } else cur += ch;
    }
    if (!cur.empty()) out.push_back(cur);
    for (auto& v : out) {
        while (!v.empty() && v.front() == L' ') v.erase(v.begin());
        while (!v.empty() && v.back() == L' ') v.pop_back();
    }
    return out;
}

void MainWindow::saveSettingsForm() {
    auto get = [&](int i) {
        wchar_t buf[8192] = L"";
        if (edits_[i]) GetWindowTextW(edits_[i], buf, 8192);
        return std::wstring(buf);
    };
    std::wstring err;
    Config cfg = cfgMgr_.load(); // merge with current file/env state
    cfg.sourceDrives = splitSemi(get(kFieldSourceDrives));
    cfg.plexDrives = splitSemi(get(kFieldPlexDrives));
    cfg.splitRoots = splitSemi(get(kFieldSplitRoots));
    cfg.splitOutputRoot = get(kFieldSplitOut);
    cfg.splitHandBrakePath = get(kFieldSplitEncoder);
    cfg.splitPreset = get(kFieldSplitPreset);
    cfg.tvDestinationRoot = get(1);
    cfg.movieDestinationRoot = get(2);
    cfg.quarantineDir = get(3);
    cfg.llmBaseUrl = get(4);
    cfg.llmModel = get(5);
    cfg.llmApiKey = get(6);
    cfg.tvdbApiKey = get(7);
    cfg.tvdbPin = get(8);
    cfg.tmdbApiKey = get(9);
    try {
        cfg.maxPathLength = std::max(0, std::stoi(get(10)));
        cfg.maxNameLength = std::max(0, std::stoi(get(11)));
        cfg.matchFolderLevels = std::max(0, std::min(5, std::stoi(get(kFieldFolderLevels))));
        cfg.quarantineMaxSharePercent =
            std::max(0, std::min(100, std::stoi(get(kFieldQuarantineShare))));
        cfg.languageSilentYearBefore =
            std::max(0, std::min(9999, std::stoi(get(kFieldSilentYear))));
        // The probe allowance: the same ranges Config.cpp clamps to, so what the
        // form accepts is what the loader keeps.
        cfg.probeTimeoutSeconds =
            std::max(5, std::min(86400, std::stoi(get(kFieldProbeTimeout))));
        cfg.probeLocalMBPerSecond =
            std::max(1, std::min(10000, std::stoi(get(kFieldProbeLocalMB))));
        cfg.probeShareMBPerSecond =
            std::max(1, std::min(10000, std::stoi(get(kFieldProbeShareMB))));
        cfg.probeMarginPercent =
            std::max(0, std::min(1000, std::stoi(get(kFieldProbeMargin))));
        cfg.probeSpinUpSeconds =
            std::max(0, std::min(3600, std::stoi(get(kFieldProbeSpinUp))));
        // The split-file cut search, in the same ranges Config.cpp clamps to.
        // The shortest seam is a fraction of a second, so that one field is read
        // as a decimal and the rest as whole numbers.
        cfg.splitBlackSeconds = std::max(0.05, std::min(5.0, std::stod(get(kFieldSplitBlackSeconds))));
        cfg.splitBlackPixelPercent =
            std::max(1, std::min(100, std::stoi(get(kFieldSplitBlackPixels))));
        cfg.splitScanWindowSeconds =
            std::max(30, std::min(1800, std::stoi(get(kFieldSplitWindow))));
        cfg.splitScanTimeoutSeconds =
            std::max(60, std::min(14400, std::stoi(get(kFieldSplitTimeout))));
        cfg.splitMaxParts = std::max(2, std::min(8, std::stoi(get(kFieldSplitMaxParts))));
        // The encode pass: one chunk's allowance, and how many times the batch
        // goes back over what failed. Same ranges Config.cpp clamps to.
        cfg.splitEncodeTimeoutSeconds =
            std::max(60, std::min(86400, std::stoi(get(kFieldSplitEncodeTimeout))));
        cfg.splitEncodePasses =
            std::max(1, std::min(10, std::stoi(get(kFieldSplitEncodePasses))));
    } catch (...) {
        addLocalLog(3, L"Max path/name, folder levels, quarantine share, silent year, "
                       L"the probe allowance (minimum, MB/s, margin, spin-up), the "
                       L"split-file numbers (black seam, black pixels, window, scan "
                       L"limit, parts) and the encode numbers (allowance, retries) "
                       L"must be numbers.");
        return;
    }
    cfg.dryRun = dryRun_;
    cfg.useLlmFallback = llmFallback_;
    cfg.matchSplitTitles = splitTitles_;
    cfg.matchFolderSeries = folderSeries_;
    cfg.matchRawTitleFirst = rawTitleFirst_;
    cfg.dupesUseSeriesName = dupesSeries_;
    cfg.parseFolderSeasons = folderSeasons_;
    cfg.parseMovieFolders = movieFolders_;
    cfg.looseSeasonDirs = looseDirs_;
    cfg.tvRetryUnmatched = tvRetry_;
    cfg.removeEmptySourceDirs = removeEmptyDirs_;
    cfg.organizePartialSeasons = partialSeasons_;
    cfg.normalizePaths = normalizePaths_;
    cfg.reviewPlannedChanges = reviewPlan_;
    cfg.pruneMissingSourceRows = pruneRows_;
    cfg.quarantineUnusable = quarUnusable_;
    cfg.quarantineUnrecognized = quarUnrecognized_;
    cfg.quarantineUnparseable = quarNames_;
    cfg.quarantineLowConfidence = quarLowConf_;
    cfg.verifyProbeBeforeQuarantine = quarVerify_;
    cfg.quarantineWrongAudioLanguage = langRule_;
    cfg.languageAcceptPreferredSubs = langSubs_;
    cfg.languageFlagUnknownAudio = langUnknownAudio_;
    cfg.languageUnknownSubsAreMissing = langUnknownSubs_;
    cfg.languageMatchAliasTags = langAliases_;
    cfg.languageExemptNoDialogue = langNoDialogue_;
    cfg.splitRecognizeMulti = splitMulti_;
    cfg.splitDetectCuts = splitCuts_;
    cfg.splitUseTvdbRuntimes = splitTvdb_;
    cfg.splitAllowEstimatedCuts = splitEst_;
    cfg.splitEncodeFlagged = splitEncFlag_;
    cfg.plexMarkCurated = plexMark_;
    cfg.plexHashFiles = plexHash_;
    cfg.plexBackfillProbe = plexDetail_;
    cfg.plexCompareProbe = plexProbe_;
    cfg.plexAllowJobs = plexProcess_;
    cfg.plexRuleCodec = plexCodec_;
    cfg.plexRuleHeight = plexSize_;
    cfg.plexRuleAudio = plexAudio_;
    cfg.plexRuleSubs = plexSubs_;
    cfg.plexRuleAnime = plexAnime_;
    cfg.plexMovieHeight = std::max(0, std::min(4321, std::stoi(get(kFieldMovieHeight))));
    cfg.plexTvHeight = std::max(0, std::min(4321, std::stoi(get(kFieldTvHeight))));
    cfg.languageNoDialogueTitles = splitSemi(get(kFieldNoDialogueTitles));

    // The data folder. The field shows the resolved path, so a value equal to the
    // default (<home>\data) is stored as empty: the folder then follows the home
    // instead of being pinned to one absolute path.
    {
        std::wstring typed = get(kFieldDataDir);
        while (!typed.empty() && (typed.back() == L'\\' || typed.back() == L'/'))
            typed.pop_back();
        const std::wstring def = cfgMgr_.rootDir() + L"\\data";
        const bool isDefault = typed.empty() || iequals(typed, def);
        cfg.dataDirSetting = isDefault ? L"" : typed;
        const std::wstring resolved = isDefault ? def : typed;
        if (!iequals(resolved, dataDir_)) {
            addLocalLog(2, L"Data folder set to " + resolved
                              + L". Reports, the review queue and the decisions file are"
                              + L" written there from now on, but the inventory database and"
                              + L" the job logs stay in " + dataDir_ + L" until the program is"
                              + L" restarted - and nothing is copied for you: move"
                              + L" media_inventory.db into the new folder first, or the"
                              + L" inventory starts empty.");
        }
    }

    bool ok = cfgMgr_.save(cfg, &err);
    if (ok) ok = cfgMgr_.saveSecrets(cfg, &err);
    addLocalLog(ok ? 1 : 3, ok ? L"Settings saved." : L"Could not save settings: " + err);
    loadSettingsForm();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

// A "..." beside a folder field: the shell folder picker. Like the drive list
// editor it only changes the field; "Save Settings" is what stores it, and for the
// data folder the database itself is only opened again at the next start.
static int CALLBACK FolderBrowseCallback(HWND hwnd, UINT msg, LPARAM, LPARAM data) {
    if (msg == BFFM_INITIALIZED && data)
        SendMessageW(hwnd, BFFM_SETSELECTIONW, TRUE, data);
    return 0;
}

void MainWindow::browseFolder(int field, const wchar_t* title) {
    if (!edits_[field]) return;
    wchar_t cur[8192] = L"";
    GetWindowTextW(edits_[field], cur, 8192);

    const HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool ownCom = SUCCEEDED(hr);
    BROWSEINFOW bi{};
    bi.hwndOwner = hwnd_;
    bi.lpszTitle = title;
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE | BIF_EDITBOX;
    bi.lpfn = FolderBrowseCallback;
    bi.lParam = reinterpret_cast<LPARAM>(cur);
    std::wstring picked;
    if (const PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi)) {
        wchar_t path[4096] = L"";
        if (SHGetPathFromIDListW(pidl, path)) picked = path;
        CoTaskMemFree(pidl);
    }
    if (ownCom) CoUninitialize();

    if (picked.empty()) return;
    SetWindowTextW(edits_[field], picked.c_str());
    const wchar_t* what = field == kFieldDataDir ? L"Data folder"
                        : field == kFieldSplitOut ? L"Split encode output folder"
                                                  : L"Folder";
    addLocalLog(2, std::wstring(what) + L" set to " + picked
                      + L" - press \"Save Settings\" to store it."
                      + (field == kFieldDataDir
                             ? L" The database and job logs move at the next start."
                             : L""));
}

// A "..." beside the encoder field: a file picker, not a folder picker, because
// what is being named is one program. HandBrake's installer puts HandBrakeCLI.exe
// in its own folder, which is nowhere the picker would guess from.
void MainWindow::browseTool(int field, const wchar_t* title) {
    if (!edits_[field]) return;
    wchar_t cur[8192] = L"";
    GetWindowTextW(edits_[field], cur, 8192);

    wchar_t file[8192] = L"";
    if (cur[0]) wcscpy_s(file, cur);
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd_;
    ofn.lpstrFilter = L"Encoders (*.exe)\0*.exe\0All files (*.*)\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = 8192;
    ofn.lpstrTitle = title;
    ofn.lpstrDefExt = L"exe";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY |
                OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&ofn)) return;   // cancelled, or the shell said so

    SetWindowTextW(edits_[field], file);
    addLocalLog(2, std::wstring(L"Encoder set to ") + file
                      + L" - press \"Save Settings\" to store it.");
}


// Pencil button beside a drive-list field: modal list editor. It only edits the
// text field - nothing is written to config.json until "Save Settings".
void MainWindow::openDrivesDialog(int fieldIndex) {
    wchar_t buf[8192] = L"";
    if (edits_[fieldIndex]) GetWindowTextW(edits_[fieldIndex], buf, 8192);
    std::vector<std::wstring> drives = splitSemi(buf);
    if (DrivesDialog::edit(hwnd_, instance_, drives)) {
        std::wstring joined;
        for (size_t i = 0; i < drives.size(); ++i) {
            if (i) joined += L";";
            joined += drives[i];
        }
        if (edits_[fieldIndex]) SetWindowTextW(edits_[fieldIndex], joined.c_str());
        const std::wstring which = fieldIndex == kFieldPlexDrives    ? L"Plex drives"
                                 : fieldIndex == kFieldSplitRoots    ? L"Split-encode folders"
                                                                     : L"Source drives";
        addLocalLog(2, which + L" list edited - press \"Save Settings\" to store it.");
    }
}

// ------------------------------------------------------------- the split tab
//
// A split-file encode is one file holding two or three episodes. The detector
// records where each episode starts and ends and names one output file per
// episode; this tab answers the two questions about that plan one at a time -
// "did it find the cuts?" (one row per source file) and "what would an encode
// make?" (one row per planned episode file). Both views come out of the database,
// so the tab still says what is waiting after the program is closed and opened
// again, and both use the job's own table shape (core/SplitFiles.h) so the grid
// and the CSV report cannot drift apart.
void MainWindow::loadSplitTables() {
    splitSourceTable_.columns = splitSourceColumns();
    splitChunkTable_.columns = splitChunkColumns();
    if (!db_.isOpen()) return;

    // The source rows: the split job's own report when one has run in this
    // session (a dry run reports without staging anything, and its report is the
    // fresher answer), otherwise whatever an earlier session staged.
    if (reportScript_[TAB_SPLIT] != kSplitScript) {
        std::map<std::wstring, std::vector<SplitChunkRow>> bySource;
        for (const auto& c : db_.splitChunks())
            bySource[toLowerAscii(c.sourcePath)].push_back(c);
        splitSourceTable_.rows.clear();
        for (const auto& s : db_.splitSources()) {
            const auto it = bySource.find(toLowerAscii(s.sourcePath));
            static const std::vector<SplitChunkRow> kNone;
            splitSourceTable_.rows.push_back(
                splitSourceCells(s, it == bySource.end() ? kNone : it->second));
        }
    }

    // The episode rows are the staged plan, so they are read back rather than
    // kept in memory: that is also what makes a re-run after an interrupted
    // batch pick up where it stopped.
    splitChunkTable_.rows.clear();
    for (const auto& c : db_.splitChunks()) splitChunkTable_.rows.push_back(splitChunkCells(c));
    if (splitChunkTable_.rows.empty() && !splitChunkTable_.columns.empty()) {
        std::vector<std::wstring> row(splitChunkTable_.columns.size());
        row[0] = L"nothing staged yet: run \"Detect Split Files\" with Dry run off";
        splitChunkTable_.rows.push_back(std::move(row));
    }
}

void MainWindow::showSplitView() {
    // Three views of one tab: the plan by source file, the plan by episode file,
    // and what the last encode pass did. The first two are always available - they
    // are read out of the database - the third only while its run is the freshest
    // thing the tab knows.
    if (splitRunView_ && !splitRunTable_.rows.empty()) {
        plans_[TAB_SPLIT] = splitRunTable_;
        return;
    }
    plans_[TAB_SPLIT] = splitChunksView_ ? splitChunkTable_ : splitSourceTable_;
}

// -------------------------------------------------------------------- input

void MainWindow::onLButtonDown(POINT p) {
    // Tab strip.
    if (p.y >= 0 && p.y < Theme::kTabHeight) {
        int tx = 6;
        for (int t = 0; t < TAB_COUNT; ++t) {
            const int w = 24 + 8 * static_cast<int>(std::wcslen(tabName(t)));
            if (p.x >= tx && p.x < tx + w) {
                if (t != tab_) {
                    tab_ = t;
                    // Each tab keeps its own sort and column widths; refreshGrid
                    // resolves them for the tab that is now showing.
                    if (tab_ == TAB_SETTINGS) {
                        settingsScroll_ = 0;   // every visit starts at the top
                        loadSettingsForm();
                    }
                    showSettingsForm(tab_ == TAB_SETTINGS);
                    // Re-runs the Settings layout so the scroll limits, the edit
                    // boxes that are scrolled out of sight and the thumb all match
                    // the window that is now showing the tab.
                    if (tab_ == TAB_SETTINGS) layoutSettingsForm();
                    buildToolbar();
                    if (isPlanTab(tab_)) buildPlanTable(tab_);
                    if (tab_ == TAB_SPLIT) { loadSplitTables(); showSplitView(); }
                    refreshGrid();
                    syncPlanButtons();
                    InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return;
            }
            tx += w + 4;
        }
        return;
    }

    // Settings tab scrollbar: the thumb is dragged, a click on the track above or
    // below it pages by most a screenful. Same feel as the grid's thumb.
    if (tab_ == TAB_SETTINGS && settingsScrollMax_ > 0 &&
        settingsBar_.Width > 0 && settingsBar_.Y <= p.y &&
        p.y < settingsBar_.Y + settingsBar_.Height &&
        p.x >= settingsBar_.X && p.x < settingsBar_.X + settingsBar_.Width) {
        if (settingsThumb_.Width > 0 && settingsThumb_.Y <= p.y &&
            p.y < settingsThumb_.Y + settingsThumb_.Height) {
            draggingSettings_ = true;
            dragSettingsOff_ = p.y - settingsThumb_.Y;
        } else {
            const int step = std::max(1, (settingsBar_.Height - settingsThumb_.Height) / 2);
            setSettingsScroll(settingsScroll_ +
                              (p.y < settingsThumb_.Y ? -step : step));
        }
        return;
    }

    // Cancel button.
    if (cancelRect_.Width > 0 &&
        p.x >= cancelRect_.X && p.x < cancelRect_.X + cancelRect_.Width &&
        p.y >= cancelRect_.Y && p.y < cancelRect_.Y + cancelRect_.Height) {
        if (runner_) runner_->cancel();
        addLocalLog(2, L"Cancellation requested.");
        return;
    }

    // Buttons / checkboxes.
    for (const auto& b : buttons_) {
        if (b.enabled && b.contains(p)) {
            onCommand(static_cast<WPARAM>(b.id));
            return;
        }
    }
    for (const auto& c : checks_) {
        // A switch of the Settings block that has been scrolled out of the band is
        // not under the cursor either: its rectangle sits over the toolbars or the
        // log now, and a click there belongs to them.
        if (tab_ == TAB_SETTINGS && c.id >= ID_ADV_SPLIT_TITLES &&
            settingsOffView(c.rc))
            continue;
        if (c.contains(p)) {
            if (c.state) *c.state = !*c.state;
            if (c.id == ID_DRYRUN) {
                Config cfg = cfgMgr_.load();
                cfg.dryRun = dryRun_;
                std::wstring err;
                cfgMgr_.save(cfg, &err);
                addLocalLog(1, dryRun_ ? L"Dry run ON: jobs will not change files."
                                       : L"Dry run OFF: jobs WILL change files.");
                syncPlanButtons();
            }
            if (c.id == ID_SHOW_EXCLUDED) {
                // Ask for the withdrawn rows: they come back struck through.
                reloadPlanRows();
                buildPlanTable(tab_);
                refreshGrid();
            }
            if (c.id == ID_SHOW_SPLIT_CHUNKS || c.id == ID_SHOW_SPLIT_RUN) {
                // The same staged plan seen the other way round: one row per
                // episode file rather than one row per source file, or the report
                // of the encode pass that just ran. The three are alternatives -
                // turning one on turns the run report off, and vice versa.
                if (c.id == ID_SHOW_SPLIT_CHUNKS) splitRunView_ = false;
                else splitChunksView_ = false;
                loadSplitTables();
                showSplitView();
                refreshGrid();
            }
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
    }

    // The divider between the grid and the log: dragging it changes the height of
    // the log pane, which is kept in config.json. Checked before the Settings tab
    // guard, because the log is there on every tab, and before the grid checks,
    // because the divider belongs to neither.
    if (overLogGrip(p)) {
        draggingLog_ = true;
        dragLogStartY_ = p.y;
        // The height the divider is *drawn* at, which on the Settings tab is less
        // than the height the user set - that tab shows only what the form leaves.
        dragLogStartHeight_ = log_.rc.Height;
        setDragCapture(true);
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }

    if (tab_ == TAB_SETTINGS) return;

    // Grid header: the right border of a column resizes it, anywhere else along
    // the header sorts by that column (a second click on the same one reverses
    // it). Checked before the scrollbar and the rows, because the header sits
    // above all of them.
    const int edge = grid_.edgeColAt(p);
    if (edge >= 0) {
        grid_.beginColumnDrag(edge, p);
        setDragCapture(true);
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    const int headCol = grid_.headerColAt(p);
    if (headCol >= 0) {
        sortByColumn(headCol);
        return;
    }

    // The rows' bar, the same two gestures as the sideways bar: the thumb is
    // dragged, and the track above or below it pages the view by most of a screen.
    // Both are checked before the row hit test for the same reason - the track lies
    // over the grid, and a click in it used to select whatever row was drawn
    // underneath, which is what made the scrollbar look like it did not work.
    if (grid_.thumbContains(p)) {
        grid_.beginThumbDrag(p);
        setDragCapture(true);
        return;
    }
    if (grid_.yTrackContains(p)) {
        grid_.pageScrollY(p);
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    // The sideways bar, same two gestures: the thumb is dragged, and a click on the
    // track beside it pages the columns that way. Checked before the rows because
    // the track lies along the bottom of the grid, where a row hit test would also
    // answer.
    if (grid_.needsXScroll()) {
        if (grid_.xThumbContains(p)) {
            grid_.beginXScrollDrag(p);
            setDragCapture(true);
            return;
        }
        const gp::Rect track = grid_.xTrackRect();
        if (p.x >= track.X && p.x < track.X + track.Width && p.y >= track.Y &&
            p.y < track.Y + track.Height) {
            grid_.pageXScroll(p);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
    }
    // Grid row click (toggle checkbox or select row).
    const int row = grid_.rowAt(p);
    if (row >= 0) {
        if (grid_.showCheck) {
            const gp::Rect cb = grid_.checkRect(row);
            if (p.x >= cb.X - 2 && p.x <= cb.X + cb.Width + 2 && p.y >= cb.Y - 2 &&
                p.y <= cb.Y + cb.Height + 2) {
                // On a plan tab the check box is the review decision: tick it to
                // withdraw that change for good, untick to put it back in play.
                if (isPlanTab(tab_) && !planRows_[tab_].empty())
                    togglePlanExclusion(row);
                else
                    grid_.checked[row] = grid_.checked[row] ? 0 : 1;
            } else {
                grid_.sel = row;
                syncPlanButtons();
            }
        } else {
            grid_.sel = row;
            syncPlanButtons();
        }
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::onLButtonUp(POINT) {
    // A column that was dragged keeps its width in colWidths_ (updated during the
    // drag); the release is the moment to write it out, so one config write
    // follows one drag rather than one per mouse move.
    const bool endedColumnDrag = grid_.draggingCol;
    const bool endedLogDrag = draggingLog_;
    const bool endedAnyDrag = endedColumnDrag || endedLogDrag || grid_.draggingThumb ||
                              grid_.draggingHThumb || draggingSettings_;
    grid_.draggingThumb = false;
    grid_.draggingHThumb = false;
    grid_.draggingCol = false;
    grid_.dragCol = -1;
    draggingSettings_ = false;
    draggingLog_ = false;
    // Releasing the capture sends WM_CAPTURECHANGED, which ends a running drag: the
    // flags are already down by then, so that path cannot re-enter this one.
    if (endedAnyDrag) setDragCapture(false);
    if (endedColumnDrag) updateColumnEdgeTimer();   // stops the edge timer
    // Both dividers and both kinds of column are settings, so the release is what
    // writes them out - one config write per drag, not one per mouse move.
    if (endedLogDrag || endedColumnDrag) rememberWindowSettings();
}

void MainWindow::onLButtonDblClk(POINT p) {
    // Double-click on the grid/log divider: back to the default log height.
    if (overLogGrip(p)) {
        resetLogHeight();
        return;
    }
    // Double-click on a header border: fit that column to its content.
    const int edge = grid_.edgeColAt(p);
    if (edge >= 0) {
        fitColumnToContent(edge);
        return;
    }
    // Double-click on a grid row copies the first wide cell (the path).
    const int row = grid_.rowAt(p);
    if (row >= 0 && !grid_.rows[row].empty()) {
        if (OpenClipboard(hwnd_)) {
            EmptyClipboard();
            const std::wstring& path = grid_.rows[row][0];
            const size_t bytes = (path.size() + 1) * sizeof(wchar_t);
            HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
            if (mem) {
                memcpy(GlobalLock(mem), path.c_str(), bytes);
                GlobalUnlock(mem);
                SetClipboardData(CF_UNICODETEXT, mem);
            }
            CloseClipboard();
            addLocalLog(1, L"Copied to clipboard: " + path);
        }
    }
}

void MainWindow::onMouseMove(POINT p) {
    // Settings tab scrollbar drag.
    if (draggingSettings_) {
        const int track = std::max(1, settingsBar_.Height);
        const int thumbH = std::max(1, settingsThumb_.Height);
        const int maxTop = std::max(0, track - thumbH);
        const int top = std::clamp(static_cast<int>(p.y) - dragSettingsOff_ - settingsBar_.Y,
                                   0, maxTop);
        setSettingsScroll(maxTop == 0
                              ? 0
                              : static_cast<int>((static_cast<long long>(top) *
                                                  settingsScrollMax_) / maxTop + 0.5));
        mouse_ = p;
        return;
    }
    const bool hot = tab_ == TAB_SETTINGS && settingsThumb_.Width > 0 &&
                     p.x >= settingsThumb_.X && p.x < settingsThumb_.X + settingsThumb_.Width &&
                     p.y >= settingsThumb_.Y && p.y < settingsThumb_.Y + settingsThumb_.Height;
    if (hot != settingsThumbHot_) {
        settingsThumbHot_ = hot;
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
    // Log pane height drag.
    if (draggingLog_) {
        const int want = dragLogStartHeight_ - (p.y - dragLogStartY_);
        // On the Settings tab the divider sits where the settings form leaves room,
        // so that is the ceiling the drag answers to: a handle that looked stuck
        // while it quietly set a height only the other tabs can show would be worse
        // than a limit. A height already set on another tab is kept - the drag can
        // hold it or give room back to the form, it cannot push it past what this
        // tab shows.
        int cap = logHeightMax_;
        if (settingsLogCap_ > 0)
            cap = std::min(logHeightMax_, std::max(settingsLogCap_, dragLogStartHeight_));
        logHeight_ = std::clamp(want, Theme::kMinLogHeight, cap);
        mouse_ = p;
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    // Column width drag.
    if (grid_.draggingCol) {
        const int w = grid_.dragColumnTo(p);
        if (w > 0 && grid_.dragCol >= 0 && grid_.dragCol < (int)grid_.columns.size())
            colWidths_[{tab_, grid_.columns[grid_.dragCol].title}] = w;
        // Past the edge of the grid the drag needs steps the pointer is not going to
        // send, so the timer takes over until it comes back inside.
        updateColumnEdgeTimer();
        mouse_ = p;
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    // Thumb drag: the rows follow the pointer down the right-hand track.
    if (grid_.draggingThumb) {
        grid_.dragThumbTo(p);
        mouse_ = p;
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    // Sideways thumb drag: the columns follow the pointer along the bottom track.
    if (grid_.draggingHThumb) {
        grid_.dragXThumbTo(p);
        mouse_ = p;
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    // Hover tracking: only repaint when the hovered button changes.
    int prevHover = -1, newHover = -1;
    for (const auto& b : buttons_)
        if (b.contains(mouse_)) prevHover = b.id;
    mouse_ = p;
    for (const auto& b : buttons_)
        if (b.contains(mouse_)) newHover = b.id;
    // The header border under the mouse is drawn brighter, so the resize target
    // is visible before the drag starts; same for the log divider.
    const int edge = grid_.edgeColAt(p);
    const bool edgeChanged = edge != gridHoverEdge_;
    gridHoverEdge_ = edge;
    const bool xThumbHot = grid_.xThumbContains(p);
    const bool xThumbChanged = xThumbHot != gridXThumbHot_;
    gridXThumbHot_ = xThumbHot;
    const bool onGrip = overLogGrip(p);
    const bool gripChanged = onGrip != logGripHover_;
    logGripHover_ = onGrip;
    if (prevHover != newHover || edgeChanged || gripChanged || xThumbChanged)
        InvalidateRect(hwnd_, nullptr, FALSE);
}

// A column border dragged past the right edge of the grid: the pointer has nowhere
// left to go, so mouse messages stop and the column would freeze at the width of the
// window. While the border sits outside the view a timer supplies the same steps the
// pointer would, and it stops the moment the border comes back inside.
void MainWindow::updateColumnEdgeTimer() {
    // The steps are wanted while the dragged border sits outside the view, and only
    // while the column can still grow: one that has reached the cap needs no more,
    // and a timer that keeps firing would repaint the grid for nothing.
    const bool atCap = grid_.dragCol >= 0 && grid_.dragCol < (int)grid_.columns.size() &&
                       grid_.columns[grid_.dragCol].width >= grid_.maxColumnWidth(grid_.dragCol);
    const bool want = grid_.draggingCol && !atCap && grid_.edgeScrollWant() > 0;
    if (want == edgeTimerOn_) return;
    edgeTimerOn_ = want;
    if (want) SetTimer(hwnd_, kColumnEdgeTimer, kColumnEdgeMs, nullptr);
    else KillTimer(hwnd_, kColumnEdgeTimer);
}

// Win32 sends WM_MOUSEMOVE to a window only while the pointer is inside it, and
// WM_LBUTTONUP only to the window the pointer is over, so a drag that leaves the
// client area stops moving and may never end. Capturing the mouse for the length of
// a drag keeps both coming - in client coordinates, which is what every drag here
// already expects - and is what lets a column keep growing past the edge of the
// window instead of stopping at it.
void MainWindow::setDragCapture(bool on) {
    if (on) SetCapture(hwnd_);
    else if (GetCapture() == hwnd_) ReleaseCapture();
}

void MainWindow::onWheel(POINT p, int notches, bool shift) {
    // Shift + wheel over the grid scrolls it sideways, which is how a keyboard-free
    // mouse reaches the columns that run past the window; a wheel with a tilt sends
    // the same movement through WM_MOUSEHWHEEL.
    if (shift && tab_ != TAB_SETTINGS && overGrid(p)) {
        onWheelX(p, notches);
        return;
    }
    // The Settings tab has no grid to scroll: there the form and the Advanced block
    // are the content, and they scroll when they do not fit above the log.
    if (tab_ == TAB_SETTINGS && settingsScrollMax_ > 0 &&
        p.y >= grid_.rc.Y && p.y < log_.rc.Y) {
        setSettingsScroll(settingsScroll_ - notches * kSettingsWheelStep);
        return;
    }
    if (tab_ != TAB_SETTINGS && p.x >= grid_.rc.X && p.x <= grid_.rc.X + grid_.rc.Width &&
        p.y >= grid_.rc.Y && p.y <= grid_.rc.Y + grid_.rc.Height) {
        grid_.scrollDelta(-notches * 3);
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    if (p.y >= log_.rc.Y && p.y <= log_.rc.Y + log_.rc.Height) {
        log_.scrollDelta(notches);
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::onWheelX(POINT, int notches) {
    if (tab_ == TAB_SETTINGS || !grid_.needsXScroll()) return;
    grid_.scrollXDelta(-notches * kGridWheelStep);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::onCommand(WPARAM wParam) {
    switch (static_cast<int>(wParam)) {
    case ID_REFRESH:
        reloadPlanRows();
        if (isPlanTab(tab_)) buildPlanTable(tab_);
        refreshDashboard();
        refreshGrid();
        syncPlanButtons();
        InvalidateRect(hwnd_, nullptr, FALSE);
        break;
    case ID_APPLY_ALL:
        applyAllPlanActions();
        break;
    case ID_RELEASE_ONE:
        releaseSelectedAction();
        break;
    case ID_EXCLUDE_ONE:
        if (grid_.sel >= 0 && grid_.sel < (int)planVisible_[tab_].size())
            togglePlanExclusion(grid_.sel);
        else
            addLocalLog(2, L"Select a row of the plan first.");
        break;
    case ID_OPEN_DATA: {
        // The folder the running program actually writes to - the same one the
        // status line names - not whatever a later Settings edit configured for
        // the next start.
        const Config cfg = cfgMgr_.load();
        const std::wstring dir = dataDir_.empty() ? cfg.dataDir : dataDir_;
        ShellExecuteW(hwnd_, L"open", dir.c_str(), nullptr, nullptr, SW_SHOW);
        break;
    }
    case ID_SCAN:
        runJob(L"scan_inventory", [this](JobContext& ctx) {
            return jobScanInventory(ctx, refreshAll_);
        });
        break;
    case ID_CLEANUP:
        runJob(L"cleanup_unnecessary", [](JobContext& ctx) {
            return jobCleanupJunk(ctx);
        });
        break;
    case ID_DUPES:
        runJob(L"find_duplicates", [](JobContext& ctx) {
            return jobFindDuplicates(ctx);
        });
        break;
    case ID_TV:
        runJob(L"organize_tv", [](JobContext& ctx) {
            return jobOrganizeTv(ctx);
        });
        break;
    case ID_MOVIES:
        runJob(L"organize_movies", [](JobContext& ctx) {
            return jobOrganizeMovies(ctx);
        });
        break;
    case ID_REVIEW:
        runJob(L"review_queue", [](JobContext& ctx) {
            return jobGenerateReviewQueue(ctx);
        });
        break;
    case ID_APPLY:
        runJob(L"apply_decisions", [](JobContext& ctx) {
            return jobApplyDecisions(ctx);
        });
        break;
    case ID_QUARANTINE:
        runJob(L"quarantine", [](JobContext& ctx) {
            return jobQuarantine(ctx);
        });
        break;
    case ID_PLEX:
        runJob(L"plex_compare", [](JobContext& ctx) {
            return jobComparePlex(ctx);
        });
        break;
    case ID_PRUNE_ROWS:
        runJob(L"prune_stale_rows", [](JobContext& ctx) {
            return jobPruneStaleRows(ctx);
        });
        break;
    case ID_SPLIT_DETECT:
        runJob(kSplitScript, [](JobContext& ctx) {
            return jobSplitDetect(ctx);
        });
        break;
    case ID_SPLIT_ENCODE:
        // Hours of encoding on a library of split files, so the dry run is the
        // default: it answers how many files and how many minutes of media, and
        // only "Dry run OFF" makes them.
        runJob(kSplitEncodeScript, [](JobContext& ctx) {
            return jobSplitEncode(ctx);
        });
        break;
    case ID_SAVE_SETTINGS:
        saveSettingsForm();
        break;
    case ID_EDIT_DRIVES:
        openDrivesDialog(kFieldSourceDrives);
        break;
    case ID_EDIT_PLEX_DRIVES:
        openDrivesDialog(kFieldPlexDrives);
        break;
    case ID_EDIT_SPLIT_ROOTS:
        openDrivesDialog(kFieldSplitRoots);
        break;
    case ID_BROWSE_DATA:
        browseFolder(kFieldDataDir, L"Pick the folder for the database, logs and reports:");
        break;
    case ID_BROWSE_SPLIT_OUT:
        browseFolder(kFieldSplitOut,
                     L"Pick the folder for the episode files made from split encodes:");
        break;
    case ID_BROWSE_HANDBRAKE:
        browseTool(kFieldSplitEncoder, L"Pick the encoder to use (HandBrakeCLI.exe):");
        break;
    case ID_TEST_LLM:
    case ID_TEST_TVDB:
    case ID_TEST_TMDB:
        testIntegration(static_cast<int>(wParam));
        break;
    default:
        break;
    }
}

// ----------------------------------------------------------------- app messages

void MainWindow::onAppLog(PostedLog* m) {
    log_.append(m->level, m->text);
    delete m;
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::onAppProgress(PostedProgress* m) {
    progress_.frac = m->p.frac;
    progress_.done = m->p.done;
    progress_.total = m->p.total;
    progress_.label = m->p.label;
    delete m;
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::onAppDone(PostedDone* m) {
    lastJobScript_ = m->jobName;
    lastJobMessage_ = m->message.empty() ? (m->ok ? L"OK" : L"failed") : m->message;
    lastJobDryRun_ = m->dryRun;
    lastJobOk_ = m->ok;
    addLocalLog(m->ok ? 1 : 3, L"[" + m->jobName + L"] " + lastJobMessage_);
    applyJobPlan(m->jobName);
    const bool ok = m->ok;   // read before `m` is deleted, not after
    delete m;
    // A job that finished closes the bar at 100%, with the last counts it was given
    // rounded up to the full set, so it reads "2950 of 2950 complete" rather than
    // stopping wherever the last tick happened to land. A job that was cancelled or
    // failed keeps the counts it stopped at: a bar that fills to 100% because the
    // job was stopped is a lie about what happened.
    if (ok) {
        progress_.frac = 1.0;
        if (progress_.total > 0) progress_.done = progress_.total;
        progress_.label = L"Done";
    } else {
        progress_.label = L"Stopped";
    }
    // Whatever the job proposed is now in plan_actions: reload it so the plan
    // tabs show the proposal the moment the job finishes.
    reloadPlanRows();
    if (isPlanTab(tab_)) buildPlanTable(tab_);
    refreshDashboard();
    refreshGrid();
    setJobButtonsEnabled(true);
    syncPlanButtons();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

// ------------------------------------------------------------------- WndProc

LRESULT CALLBACK MainWindow::WndProcThunk(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    MainWindow* self = reinterpret_cast<MainWindow*>(
        GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        self = reinterpret_cast<MainWindow*>(
            reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    }
    if (!self && msg != WM_NCCREATE) return DefWindowProcW(hwnd, msg, wParam, lParam);
    return self->handleMessage(msg, wParam, lParam);
}

LRESULT MainWindow::handleMessage(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_CREATE:
        onCreate();
        return 0;
    case WM_DESTROY:
        onDestroy();
        return 0;
    case WM_GETMINMAXINFO: {
        // Small enough to stay comfortable on a laptop. The Settings tab does not
        // fit at this size - fourteen settings plus thirty-odd Advanced switches
        // need more height than that - so the log pane gives way and the tab
        // scrolls; what the minimum guarantees is a usable grid and a Settings tab
        // where every row can be scrolled into view.
        MINMAXINFO* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
        mmi->ptMinTrackSize.x = 1000;
        mmi->ptMinTrackSize.y = 740;
        return 0;
    }
    case WM_ERASEBKGND:
        return 1; // fully painted via the buffer
    case WM_SIZE:
        onSize(LOWORD(lParam), HIWORD(lParam));
        return 0;
    case WM_PAINT:
        onPaint();
        return 0;
    case WM_LBUTTONDOWN:
        onLButtonDown(POINT{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
        return 0;
    case WM_LBUTTONUP:
        onLButtonUp(POINT{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
        return 0;
    case WM_LBUTTONDBLCLK:
        onLButtonDblClk(POINT{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
        return 0;
    case WM_CAPTURECHANGED:
        // Something else took the mouse - a system shortcut, another window - so no
        // WM_LBUTTONUP is coming. End any drag that was running: leaving one live
        // would mean a column still growing with no button held down.
        if (grid_.draggingCol || grid_.draggingThumb || grid_.draggingHThumb ||
            draggingLog_ || draggingSettings_)
            onLButtonUp(mouse_);   // the point is not used; the drag is what ends
        return 0;
    case WM_MOUSEMOVE:
        onMouseMove(POINT{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
        return 0;
    case WM_SETCURSOR: {
        // Over the border between two grid headers the cursor turns into the
        // resize arrow, so the draggable edge is findable; over the grid/log
        // divider it turns into the vertical one; over the sideways thumb it turns
        // into the horizontal one, because that thumb is what moves the columns.
        POINT pt{GET_X_LPARAM(GetMessagePos()), GET_Y_LPARAM(GetMessagePos())};
        ScreenToClient(hwnd_, &pt);
        if (overLogGrip(pt)) {
            SetCursor(LoadCursorW(nullptr, IDC_SIZENS));
            return TRUE;
        }
        if (tab_ != TAB_SETTINGS && grid_.xThumbContains(pt)) {
            SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
            return TRUE;
        }
        // The rows' thumb drags up and down, so it asks for the vertical arrow -
        // the hint that the track is a scrollbar and not another column.
        if (tab_ != TAB_SETTINGS && grid_.thumbContains(pt)) {
            SetCursor(LoadCursorW(nullptr, IDC_SIZENS));
            return TRUE;
        }
        if (tab_ != TAB_SETTINGS && grid_.edgeColAt(pt) >= 0) {
            SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
            return TRUE;
        }
        return DefWindowProcW(hwnd_, msg, wParam, lParam);
    }
    case WM_TIMER:
        if (wParam == kColumnEdgeTimer && grid_.draggingCol) {
            // One more step of a column being dragged wider than the grid, with the
            // pointer held at its edge.
            const int w = grid_.dragColumnTo(mouse_);
            if (w > 0 && grid_.dragCol >= 0 && grid_.dragCol < (int)grid_.columns.size())
                colWidths_[{tab_, grid_.columns[grid_.dragCol].title}] = w;
            InvalidateRect(hwnd_, nullptr, FALSE);
            // Re-read the answer: a column that has reached the cap needs no further
            // steps, and a parked pointer sends no mouse message that would notice.
            updateColumnEdgeTimer();
            return 0;
        }
        return DefWindowProcW(hwnd_, msg, wParam, lParam);
    case WM_MOUSEWHEEL: {
        POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        ScreenToClient(hwnd_, &pt);
        onWheel(pt, GET_WHEEL_DELTA_WPARAM(wParam) / WHEEL_DELTA,
                (GET_KEYSTATE_WPARAM(wParam) & MK_SHIFT) != 0);
        return 0;
    }
    case WM_MOUSEHWHEEL: {
        // A wheel with a tilt, or a trackpad's two-finger sideways swipe.
        POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        ScreenToClient(hwnd_, &pt);
        onWheelX(pt, GET_WHEEL_DELTA_WPARAM(wParam) / WHEEL_DELTA);
        return 0;
    }
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORSTATIC: {
        HDC dc = reinterpret_cast<HDC>(wParam);
        SetTextColor(dc, RGB(0xDC, 0xDC, 0xDC));
        SetBkColor(dc, RGB(0x25, 0x25, 0x26));
        return reinterpret_cast<LRESULT>(editBrush_);
    }
    case WM_APP_LOG:
        onAppLog(reinterpret_cast<PostedLog*>(lParam));
        return 0;
    case WM_APP_PROGRESS:
        onAppProgress(reinterpret_cast<PostedProgress*>(lParam));
        return 0;
    case WM_APP_DONE:
        onAppDone(reinterpret_cast<PostedDone*>(lParam));
        return 0;
    default:
        return DefWindowProcW(hwnd_, msg, wParam, lParam);
    }
}

} // namespace mo


