#include "gui/MainWindow.h"

#include <windowsx.h>

#include <shellapi.h>

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <filesystem>
#include <sstream>

#include "core/LlmClient.h"
#include "core/Quarantine.h"
#include "core/TvdbClient.h"
#include "gui/DrivesDialog.h"
#include "gui/Theme.h"
#include "gui/Widgets.h"

namespace mo {

namespace fs = std::filesystem;

const wchar_t* MainWindow::kClassName = L"MediaOrganizerMainWindow";

MainWindow::MainWindow(HINSTANCE instance)
    : instance_(instance),
      cfgMgr_([] {
          wchar_t buf[32768];
          GetModuleFileNameW(nullptr, buf, 32768);
          return fs::path(buf).parent_path().wstring();
      }()) {}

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
    HWND hwnd = CreateWindowExW(
        0, kClassName, title, WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
        1200, 780, nullptr, nullptr, instance, self);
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
        L"Max share moved %", L"Silent year <"};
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
    const Config cfg = cfgMgr_.load();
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
    addLocalLog(1, L"Database: " + cfg.dbPath);
    addLocalLog(1, L"Config: " + cfgMgr_.configPath());

    refreshDashboard();
    refreshGrid();
    loadSettingsForm();
    buildToolbar();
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
        break;
    case TAB_INVENTORY:
        btn(ID_SCAN, L"Scan Inventory", true);
        chk(ID_REFRESH_ALL, L"Re-scan existing rows", &refreshAll_);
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
    case TAB_SETTINGS:
        btn(ID_SAVE_SETTINGS, L"Save Settings", true);
        btn(ID_TEST_LLM, L"Test LLM");
        btn(ID_TEST_TVDB, L"Test TVDB");
        break;
    }
    // Pencil button next to the "Source drives" field (positioned by
    // layoutSettingsForm, drawn/hit-tested with the toolbar buttons).
    if (tab_ == TAB_SETTINGS) {
        btn(ID_EDIT_DRIVES, L"");
        buttons_.back().icon = Button::kIconPencil;
        // Advanced switches: drawn in the form body, positioned by
        // layoutSettingsForm, saved by "Save Settings".
        chk(ID_ADV_SPLIT_TITLES, L"Split 'Show - Episode' titles", &splitTitles_);
        chk(ID_ADV_FOLDER_SERIES, L"Use folder name as series", &folderSeries_);
        chk(ID_ADV_RAW_FIRST, L"Query raw title first", &rawTitleFirst_);
        chk(ID_ADV_DUPES_SERIES, L"Duplicates key = series", &dupesSeries_);
        chk(ID_ADV_FOLDER_SEASONS, L"Season from season folders", &folderSeasons_);
        chk(ID_ADV_LOOSE_DIRS, L"Loose season folder names", &looseDirs_);
        chk(ID_ADV_TV_RETRY, L"Retry unmatched TV rows", &tvRetry_);
        chk(ID_ADV_REMOVE_EMPTY, L"Remove empty source dirs", &removeEmptyDirs_);
        chk(ID_ADV_PARTIAL_SEASONS, L"Organize partial seasons", &partialSeasons_);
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
                            b.id == ID_APPLY || b.id == ID_QUARANTINE ||
                            b.id == ID_TEST_LLM || b.id == ID_TEST_TVDB ||
                            b.id == ID_SAVE_SETTINGS;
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
    const int rightLimit = W - 120; // reserve space for the dry-run checkbox
    for (auto& b : buttons_) {
        const int w = 20 + 8 * static_cast<int>(b.label.size());
        if (x + w > rightLimit) { x = 10; ++row; }
        b.rc = gp::Rect(x, Theme::kTabHeight + 6 + row * Theme::kToolbarHeight, w, 28);
        x += w + 8;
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
    // Inventory's refresh-all checkbox follows its button.
    for (auto& c : checks_) {
        if (c.id == ID_REFRESH_ALL && tab_ == TAB_INVENTORY) {
            for (const auto& b : buttons_) {
                if (b.id == ID_SCAN) {
                    const int w = 34 + 8 * static_cast<int>(c.label.size());
                    c.rc = gp::Rect(b.rc.X + b.rc.Width + 16, b.rc.Y, w, 28);
                }
            }
        }
    }

    const int contentTop = Theme::kTabHeight + 6 + toolbarRows * Theme::kToolbarHeight;
    statusRc_ = gp::Rect(client.left, contentTop, W, Theme::kStatusHeight);
    const int bottom = H - Theme::kProgressHeight - Theme::kLogHeight;
    grid_.rc = gp::Rect(client.left + 8, contentTop + Theme::kStatusHeight + 6,
                        W - 16, std::max(80, bottom - (contentTop + Theme::kStatusHeight + 12)));
    log_.rc = gp::Rect(client.left, bottom, W, Theme::kLogHeight);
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
        for (const auto& c : checks_) c.draw(g, mouse_);

        // Status line.
        drawText(g, statusRc_, statusLine(), *fUi, Theme::kTextDim);

        // Grid or Settings form.
        if (tab_ == TAB_SETTINGS) {
            const wchar_t* const* labels = fieldLabels();
            for (int i = 0; i < kFieldCount; ++i) {
                // The three Advanced numbers carry their own labels.
                if (i == kFieldFolderLevels || i == kFieldQuarantineShare ||
                    i == kFieldSilentYear) continue;
                const int y = grid_.rc.Y + i * 32;
                const gp::Rect lr(grid_.rc.X + 4, y, 220, 24);
                drawText(g, lr, labels[i], *fUi, Theme::kText);
            }
            // Advanced section: heading and column captions; layoutSettingsForm
            // positions the widgets themselves.
            const int advSpan = advColumns_ == 2 ? 2 * advWidth_ + 24 : advWidth_;
            drawText(g, gp::Rect(advOrigin_.X, advOrigin_.Y, advSpan, 22), L"Advanced",
                     *fBold, Theme::kText);
            gp::Pen sep(Theme::kGridline);
            const int ruleEnd = std::min(advOrigin_.X + std::max(advSpan, 320) - 4, w - 8);
            g.DrawLine(&sep, advOrigin_.X, advOrigin_.Y + 22, ruleEnd, advOrigin_.Y + 22);
            const int capW = advColumns_ == 2 ? advWidth_ : std::max(advSpan, 320);
            drawText(g, gp::Rect(advOrigin_.X, advOrigin_.Y + 25, capW, 20),
                     L"Matching & general", *fUi, Theme::kTextDim);
            if (advColumns_ == 2)
                drawText(g, gp::Rect(advCol2X_, advOrigin_.Y + 25, capW, 20),
                         L"Quarantine rules", *fUi, Theme::kTextDim);
            if (advSubCaption_.Width > 0)
                drawText(g, advSubCaption_, L"Audio language rule", *fUi, Theme::kTextDim);
            drawText(g, gp::Rect(advOrigin_.X + 4, advFieldY_, advEditOff_ - 8, 24),
                     labels[kFieldFolderLevels], *fUi, Theme::kText);
            drawText(g, gp::Rect(advCol2X_ + 4, advField2Y_, advEditOff_ - 8, 24),
                     labels[kFieldQuarantineShare], *fUi, Theme::kText);
            drawText(g, gp::Rect(advCol2X_ + 4, advField3Y_, advEditOff_ - 8, 24),
                     labels[kFieldSilentYear], *fUi, Theme::kText);
        } else {
            grid_.draw(g, mouse_, *fUi, *fBold);
        }

        // Log + progress + cancel.
        log_.draw(g, *fMono);
        progress_.draw(g);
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
    if (!lastJobScript_.empty())
        out << L"   Last job: " << lastJobScript_ << L" - " << lastJobMessage_;
    return out.str();
}

void MainWindow::addLocalLog(int level, const std::wstring& text) {
    log_.append(level, text);
    if (IsWindow(hwnd_)) InvalidateRect(hwnd_, nullptr, FALSE);
}

// ------------------------------------------------------------------ grid data

void MainWindow::refreshGrid() {
    const PlanTable& p = plans_[tab_];
    grid_.columns.clear();
    auto widthFor = [](const std::wstring& name) {
        if (name == L"id") return 60;
        if (name == L"path" || name == L"file_path" || name == L"from" ||
            name == L"to" || name == L"reason" || name == L"keep" ||
            name == L"quarantine" || name == L"files" || name == L"have")
            return 420;
        return 140;
    };
    for (const auto& c : p.columns)
        grid_.columns.push_back(Grid::Column{c, widthFor(c)});
    grid_.setRows(p.rows);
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
    if (tab >= 0 && !runner_->lastPlan.columns.empty()) plans_[tab] = runner_->lastPlan;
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
    progress_.pct = 0;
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

    // Advanced: two captioned columns - how series names are matched, and what
    // a job may move. They sit to the right of the path/key edits whenever the
    // window is wide enough for both, otherwise the whole area stacks below
    // them. advOrigin_ also anchors the heading onPaint draws, so both places
    // stay in sync.
    const int advW = advLabelWidth();
    const int advAll = 2 * advW + 24;                       // both columns
    const bool sideBySide =
        grid_.rc.Width >= 820 && formW - 230 - 40 - advW >= 220;
    const bool twoCols =
        grid_.rc.Width >= 820 && formW - 230 - 40 - advAll >= 220;
    int w = std::min(std::min(560, formW), formW - 230); // never past the right edge
    if (sideBySide)
        w = std::max(220, std::min(w, formW - 230 - 40 - (twoCols ? advAll : advW)));
    const int advX = sideBySide ? editX + w + 40 : grid_.rc.X + 4;
    // Stacked: below the last visible form row (the Advanced numbers do not
    // occupy a row of their own).
    const int advY = sideBySide ? grid_.rc.Y
                                : grid_.rc.Y + kFieldNoDialogueTitles * 32 + 40;
    advWidth_ = advW;
    advColumns_ = twoCols ? 2 : 1;
    advCol2X_ = twoCols ? advX + advW + 24 : advX;

    // Field 0 (source drives) leaves room on its right for the pencil button.
    const int drivesW = std::max(120, w - 36);
    for (int i = 0; i < kFieldCount; ++i) {
        // The three Advanced numbers follow their column instead of this grid.
        if (!edits_[i] || i == kFieldFolderLevels || i == kFieldQuarantineShare ||
            i == kFieldSilentYear)
            continue;
        MoveWindow(edits_[i], editX, grid_.rc.Y + i * 32, i == 0 ? drivesW : w, 26, TRUE);
    }
    for (auto& b : buttons_) {
        if (b.id == ID_EDIT_DRIVES)
            b.rc = gp::Rect(editX + drivesW + 6, grid_.rc.Y - 1, 30, 28);
    }

    advOrigin_ = gp::Rect(advX, advY, 0, 0);
    int y[2] = { advY + 52, advY + 52 };              // heading + column caption
    advSubCaption_ = gp::Rect(0, 0, 0, 0);
    for (auto& c : checks_) {
        if (c.id < ID_ADV_SPLIT_TITLES) continue;     // toolbar checkboxes stay put
        const int col = advColumns_ == 2 ? advColumn(c.id) : 0;
        const int x = col ? advCol2X_ : advX;
        if (c.id == ID_ADV_LANG) {
            // The language rule has its own switches under the quarantine ones:
            // give the group a caption so "Preferred subs count" is readable.
            advSubCaption_ = gp::Rect(x, y[col], advW, 16);
            y[col] += 22;
        }
        c.rc = gp::Rect(x, y[col],
                        std::min(advW, grid_.rc.X + grid_.rc.Width - x - 4), 24);
        y[col] += 26;
    }
    // Each column's numeric field follows its checkboxes, label to the left.
    advEditOff_ = std::max(96, std::min(182, advW - 64));
    advFieldY_ = y[0] + 6;
    advField2Y_ = advColumns_ == 2 ? y[1] + 6 : advFieldY_ + 32;
    advField3Y_ = advColumns_ == 2 ? advField2Y_ + 32 : advFieldY_ + 64;
    const int col2X = advColumns_ == 2 ? advCol2X_ : advX;
    if (edits_[kFieldFolderLevels])
        MoveWindow(edits_[kFieldFolderLevels], advX + advEditOff_, advFieldY_, 56, 26, TRUE);
    if (edits_[kFieldQuarantineShare])
        MoveWindow(edits_[kFieldQuarantineShare], col2X + advEditOff_, advField2Y_, 56, 26, TRUE);
    if (edits_[kFieldSilentYear])
        MoveWindow(edits_[kFieldSilentYear], col2X + advEditOff_, advField3Y_, 56, 26, TRUE);
}

// Which Advanced column a switch belongs to: 0 = how names are matched and the
// general organizing flags, 1 = what a job is allowed to move. The language
// switches follow the rule they configure, so the caption above a column stays
// true for everything under it.
// static
int MainWindow::advColumn(int id) {
    switch (id) {
    case ID_ADV_REMOVE_EMPTY:
    case ID_ADV_PARTIAL_SEASONS:
        return 0;
    case ID_ADV_QUAR_UNUSABLE:
    case ID_ADV_QUAR_UNRECOGNIZED:
    case ID_ADV_QUAR_NAMES:
    case ID_ADV_QUAR_LOWCONF:
    case ID_ADV_QUAR_VERIFY:
    case ID_ADV_LANG:
    case ID_ADV_LANG_SUBS:
    case ID_ADV_LANG_UNKNOWN_AUDIO:
    case ID_ADV_LANG_UNKNOWN_SUBS:
    case ID_ADV_LANG_ALIASES:
    case ID_ADV_LANG_NO_DIALOGUE:
        return 1;
    default:
        return 0;
    }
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
    std::wstring drives;
    for (size_t i = 0; i < cfg.sourceDrives.size(); ++i) {
        if (i) drives += L";";
        drives += cfg.sourceDrives[i];
    }
    set(0, drives);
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
    looseDirs_ = cfg.looseSeasonDirs;
    tvRetry_ = cfg.tvRetryUnmatched;
    removeEmptyDirs_ = cfg.removeEmptySourceDirs;
    partialSeasons_ = cfg.organizePartialSeasons;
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
    cfg.sourceDrives = splitSemi(get(0));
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
    } catch (...) {
        addLocalLog(3, L"Max path/name, folder levels, quarantine share and silent year must be numbers.");
        return;
    }
    cfg.dryRun = dryRun_;
    cfg.useLlmFallback = llmFallback_;
    cfg.matchSplitTitles = splitTitles_;
    cfg.matchFolderSeries = folderSeries_;
    cfg.matchRawTitleFirst = rawTitleFirst_;
    cfg.dupesUseSeriesName = dupesSeries_;
    cfg.parseFolderSeasons = folderSeasons_;
    cfg.looseSeasonDirs = looseDirs_;
    cfg.tvRetryUnmatched = tvRetry_;
    cfg.removeEmptySourceDirs = removeEmptyDirs_;
    cfg.organizePartialSeasons = partialSeasons_;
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
    cfg.languageNoDialogueTitles = splitSemi(get(kFieldNoDialogueTitles));
    bool ok = cfgMgr_.save(cfg, &err);
    if (ok) ok = cfgMgr_.saveSecrets(cfg, &err);
    addLocalLog(ok ? 1 : 3, ok ? L"Settings saved." : L"Could not save settings: " + err);
    loadSettingsForm();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

// Pencil button next to the source drives field: modal list editor.
void MainWindow::openDrivesDialog() {
    wchar_t buf[8192] = L"";
    if (edits_[0]) GetWindowTextW(edits_[0], buf, 8192);
    std::vector<std::wstring> drives = splitSemi(buf);
    if (DrivesDialog::edit(hwnd_, instance_, drives)) {
        std::wstring joined;
        for (size_t i = 0; i < drives.size(); ++i) {
            if (i) joined += L";";
            joined += drives[i];
        }
        if (edits_[0]) SetWindowTextW(edits_[0], joined.c_str());
        addLocalLog(2, L"Source drives list edited - press \"Save Settings\" to store it.");
    }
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
                    if (tab_ == TAB_SETTINGS) loadSettingsForm();
                    showSettingsForm(tab_ == TAB_SETTINGS);
                    buildToolbar();
                    refreshGrid();
                    InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return;
            }
            tx += w + 4;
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
        if (c.contains(p)) {
            if (c.state) *c.state = !*c.state;
            if (c.id == ID_DRYRUN) {
                Config cfg = cfgMgr_.load();
                cfg.dryRun = dryRun_;
                std::wstring err;
                cfgMgr_.save(cfg, &err);
                addLocalLog(1, dryRun_ ? L"Dry run ON: jobs will not change files."
                                       : L"Dry run OFF: jobs WILL change files.");
            }
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
    }

    if (tab_ == TAB_SETTINGS) return;

    // Grid scrollbar thumb drag.
    if ((int)grid_.rows.size() > grid_.visibleRows()) {
        const gp::Rect thumb = grid_.thumbRect();
        if (p.x >= thumb.X && p.x <= thumb.X + thumb.Width && p.y >= thumb.Y &&
            p.y <= thumb.Y + thumb.Height) {
            grid_.draggingThumb = true;
            grid_.dragOffset = p.y - thumb.Y;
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
                grid_.checked[row] = grid_.checked[row] ? 0 : 1;
            } else {
                grid_.sel = row;
            }
        } else {
            grid_.sel = row;
        }
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::onLButtonUp(POINT) {
    grid_.draggingThumb = false;
}

void MainWindow::onLButtonDblClk(POINT p) {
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
    // Thumb drag.
    if (grid_.draggingThumb) {
        const int trackTop = grid_.rc.Y + Theme::kHeaderRowHeight;
        const int trackH = grid_.bodyHeight();
        const int thumbH = std::max(24, (int)(trackH * visibleFrac()));
        const int maxTop = trackH - thumbH;
        int top = std::clamp<int>(static_cast<int>(p.y) - grid_.dragOffset - trackTop,
                                  0, maxTop);
        const int maxFirst = std::max(1, (int)grid_.rows.size() - grid_.visibleRows());
        grid_.firstVisible =
            maxTop == 0 ? 0 : (int)((double)top / maxTop * maxFirst + 0.5);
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
    if (prevHover != newHover) InvalidateRect(hwnd_, nullptr, FALSE);
}

double MainWindow::visibleFrac() const {
    if (grid_.rows.empty()) return 1.0;
    return std::min(1.0, (double)grid_.visibleRows() / (double)grid_.rows.size());
}

void MainWindow::onWheel(POINT p, int notches) {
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

void MainWindow::onCommand(WPARAM wParam) {
    switch (static_cast<int>(wParam)) {
    case ID_REFRESH:
        refreshDashboard();
        refreshGrid();
        InvalidateRect(hwnd_, nullptr, FALSE);
        break;
    case ID_OPEN_DATA: {
        const Config cfg = cfgMgr_.load();
        ShellExecuteW(hwnd_, L"open", cfg.dataDir.c_str(), nullptr, nullptr, SW_SHOW);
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
    case ID_SAVE_SETTINGS:
        saveSettingsForm();
        break;
    case ID_EDIT_DRIVES:
        openDrivesDialog();
        break;
    case ID_TEST_LLM:
    case ID_TEST_TVDB:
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

void MainWindow::onAppDone(PostedDone* m) {
    lastJobScript_ = m->jobName;
    lastJobMessage_ = m->message.empty() ? (m->ok ? L"OK" : L"failed") : m->message;
    addLocalLog(m->ok ? 1 : 3, L"[" + m->jobName + L"] " + lastJobMessage_);
    applyJobPlan(m->jobName);
    delete m;
    progress_.pct = 100;
    refreshDashboard();
    refreshGrid();
    setJobButtonsEnabled(true);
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
        // Small enough to stay comfortable on a laptop, large enough that the
        // Settings tab (14 fields + the Advanced block) is never clipped.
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
    case WM_MOUSEMOVE:
        onMouseMove(POINT{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
        return 0;
    case WM_MOUSEWHEEL: {
        POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        ScreenToClient(hwnd_, &pt);
        onWheel(pt, GET_WHEEL_DELTA_WPARAM(wParam) / WHEEL_DELTA);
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
        progress_.pct = static_cast<int>(static_cast<int>(wParam));
        InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;
    case WM_APP_DONE:
        onAppDone(reinterpret_cast<PostedDone*>(lParam));
        return 0;
    default:
        return DefWindowProcW(hwnd_, msg, wParam, lParam);
    }
}

} // namespace mo


