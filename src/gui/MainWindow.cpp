#include "gui/MainWindow.h"

#include <windowsx.h>

#include <shellapi.h>

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <filesystem>
#include <iomanip>
#include <map>
#include <sstream>

#include "core/LlmClient.h"
#include "core/BuildInfo.h"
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
#include "gui/AboutDialog.h"
#include "gui/AppArt.h"
#include "gui/AppMenu.h"
#include "gui/ColumnTitles.h"
#include "gui/DrivesDialog.h"
#include "gui/SettingsDialog.h"
#include "gui/SettingsPages.h"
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
    // The embedded artwork is the icon too (assets/app.png, see gui/AppArt.h), so
    // the taskbar and Alt+Tab show the same picture as Help > About.
    wc.hIcon = AppArt::icon(32);
    wc.hIconSm = AppArt::icon(16);
    wc.lpszClassName = kClassName;
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        return false;

    auto* self = new MainWindow(instance);
    // The version comes from CMakeLists.txt and the build time from this compile
    // (core/BuildInfo.h), so the title bar cannot disagree with Help > About.
    const std::wstring title = BuildInfo::title();
    // 1400 x 820 is the starting size, not a limit: a wider grid shows more of each
    // row, and the size a window is dragged to is remembered per tab.
    HWND hwnd = CreateWindowExW(
        0, kClassName, title.c_str(), WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
        1400, 820, nullptr, nullptr, instance, self);
    if (!hwnd) {
        delete self;
        return false;
    }
    // File / UseCase / Help. The client area shrinks by the menu bar's height,
    // which the layout pass already accounts for: it works from GetClientRect.
    SetMenu(hwnd, buildMenuBar());
    ShowWindow(hwnd, showCmd);
    UpdateWindow(hwnd);
    return true;
}

const wchar_t* MainWindow::tabName(int tab) {
    static const wchar_t* names[TAB_COUNT] = {L"Dashboard", L"Inventory", L"Cleanup",
                                              L"Duplicates", L"TV",        L"Movies",
                                              L"Review",     L"Apply",     L"Quarantine",
                                              L"Plex",       L"Split Files"};
    return names[tab];
}

// ------------------------------------------------------------------ lifecycle

void MainWindow::onCreate() {
    // Create the worker first so Cancel/progress messages route cleanly.
    runner_ = std::make_unique<JobRunner>(hwnd_, cfgMgr_, db_);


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
    dataDir_ = cfg.dataDir;
    applyWindowSettings(cfg);   // the log height and every tab's grid view
    for (const auto& note : homeSetup_.notes) addLocalLog(2, note);
    addLocalLog(1, L"Database: " + cfg.dbPath);
    addLocalLog(1, L"Config: " + cfgMgr_.configPath());

    refreshDashboard();
    reloadPlanRows();
    if (isPlanTab(tab_)) buildPlanTable(tab_);
    refreshGrid();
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
        // The inventory outlives the source list: a share that leaves the list under
        // File > Settings leaves its rows behind. This forgets those rows, never
        // the files.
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
    }
    // The plan tabs review a staged proposal row by row: one row is released or
    // withdrawn at a time with these, the checkbox adds back what you withdrew.
    if (isPlanTab(tab_)) {
        btn(ID_RELEASE_ONE, L"Release Selected", true);
        btn(ID_EXCLUDE_ONE, L"Exclude Selected");
        chk(ID_SHOW_EXCLUDED, L"Show excluded", &showExcluded_);
    }
    // Shared state indicators (drawn after the tab buttons).
    chk(ID_DRYRUN, L"Dry run", &dryRun_);

    if (runner_ && runner_->busy()) setJobButtonsEnabled(false);
}

void MainWindow::setJobButtonsEnabled(bool enabled) {
    for (auto& b : buttons_) {
        const bool jobBtn = b.id == ID_SCAN || b.id == ID_CLEANUP || b.id == ID_DUPES ||
                            b.id == ID_TV || b.id == ID_MOVIES || b.id == ID_REVIEW ||
                            b.id == ID_APPLY || b.id == ID_QUARANTINE || b.id == ID_PLEX ||
                            b.id == ID_PRUNE_ROWS || b.id == ID_SPLIT_DETECT ||
                            b.id == ID_SPLIT_ENCODE ||
                            b.id == ID_APPLY_ALL ||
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
    const int bottom = H - Theme::kProgressHeight - logHeight_;
    grid_.rc = gp::Rect(client.left + 8, gridTop, W - 16,
                        std::max(Theme::kMinGridHeight,
                                 bottom - Theme::kLogGripHeight - (gridTop + 6)));
    // Widths come from what the user set for this tab, not from the last window's
    // fit: dragging a `file` column wide and then widening the window shows the
    // wide column again instead of keeping the shrunken one. A narrower window no
    // longer squeezes them either - the grid scrolls sideways - so the only thing
    // the layout has to do is keep the scroll position inside the new range.
    for (auto& c : grid_.columns) c.width = columnWidth(tab_, c.title);
    grid_.clampScrollX();
    logGrip_ = gp::Rect(client.left + 8, bottom - Theme::kLogGripHeight, W - 16,
                        Theme::kLogGripHeight);
    log_.rc = gp::Rect(client.left, bottom, W, logHeight_);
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
        for (const auto& c : checks_) c.draw(g, mouse_);

        // Status line.
        drawText(g, statusRc_, statusLine(), *fUi, Theme::kTextDim);

        // The grid. On a plan tab the summary band (counts, action chips,
        // destination bars) sits above it, so it is painted first.
        if (isPlanTab(tab_)) drawPlanSummary(g, *fUi, *fBold);
        grid_.draw(g, mouse_, *fUi, *fBold);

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
                                          L" (File > Settings > Job limits) to review"
                                          L" changes first."));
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

// One endpoint check, by name. The Connections dialog calls this from its Test
// buttons after storing its own settings, because the worker reads the config
// file again - a test that used the screen's text without saving would be
// checking what was there before the edit.
void MainWindow::runTest(const std::wstring& name) {
    if (name == L"llm") {
        runJob(L"test_llm", [](JobContext& ctx) {
            LlmClient llm(ctx.cfg);
            const bool ok = llm.available();
            return JobOutcome{ok, ok ? L"LLM endpoint reachable"
                                     : L"LLM unavailable: " + llm.lastError()};
        });
    } else if (name == L"tvdb") {
        runJob(L"test_tvdb", [this](JobContext& ctx) {
            TvdbClient tvdb(ctx.cfg, db_);
            const bool ok = tvdb.loginOk();
            return JobOutcome{ok, ok ? L"TVDB login OK"
                                     : L"TVDB login failed: " + tvdb.lastError()};
        });
    } else if (name == L"tmdb") {
        runJob(L"test_tmdb", [](JobContext& ctx) {
            TmdbClient tmdb(ctx.cfg);
            std::wstring detail;
            const bool ok = tmdb.ping(&detail);
            return JobOutcome{ok, ok ? detail : L"TMDB test failed: " + detail};
        });
    }
}

// Which page a File > Settings menu id opens.
namespace {
const wchar_t* pageNameForMenuId(int id) {
    switch (id) {
    case IDM_SETTINGS_PATHS:      return L"paths";
    case IDM_SETTINGS_CONNECTIONS: return L"connections";
    case IDM_SETTINGS_ENCODING:   return L"encoding";
    case IDM_SETTINGS_NAMES:      return L"names";
    case IDM_SETTINGS_LIMITS:     return L"limits";
    case IDM_SETTINGS_QUARANTINE: return L"quarantine";
    case IDM_SETTINGS_PLEX:       return L"plex";
    case IDM_SETTINGS_PROBE:      return L"probe";
    default:                      return L"";
    }
}
} // namespace

// The window a page needs: the same config manager, the same log, the same job
// runner and the same list editor the rest of the program uses.
SettingsDialog::Host MainWindow::settingsHost() {
    SettingsDialog::Host host;
    host.load = [this] { return cfgMgr_.load(); };
    host.save = [this](const Config& cfg, std::wstring& err) {
        return cfgMgr_.save(cfg, &err);
    };
    host.saveSecrets = [this](const Config& cfg, std::wstring& err) {
        return cfgMgr_.saveSecrets(cfg, &err);
    };
    host.log = [this](int level, const std::wstring& text) {
        addLocalLog(level, text);
    };
    host.runAction = [this](const std::wstring& name) { runTest(name); };
    host.editList = [this](const std::vector<std::wstring>& current,
                           const std::wstring& title) {
        std::vector<std::wstring> list = current;
        if (!DrivesDialog::edit(hwnd_, instance_, list, title.c_str())) return current;
        return list;
    };
    return host;
}

void MainWindow::openSettingsPage(int menuId) {
    const std::wstring name = pageNameForMenuId(menuId);
    const std::vector<SettingItem> items = settingsPage(name);
    if (items.empty()) {
        addLocalLog(3, L"No such settings page: " + name);
        return;
    }
    const std::wstring caption = L"Settings - " + settingsPageTitle(name);
    SettingsDialog::show(hwnd_, instance_, caption, settingsPageTitle(name), items,
                         settingsHost(), pageWritesSecrets(name));
    // A page may have moved the log's subject (a new data folder is named in its
    // own note), and the status line shows the data folder in use, so redraw once
    // the dialog is gone.
    InvalidateRect(hwnd_, nullptr, FALSE);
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
    // the log pane, which is kept in config.json. Checked before the grid checks,
    // because the divider belongs to neither.
    if (overLogGrip(p)) {
        draggingLog_ = true;
        dragLogStartY_ = p.y;
        // The height the divider is drawn at, which is what the drag works from -
        // a window too short for the height in the config file clamps it (see
        // layoutWidgets), and the drag should not snap to the unseen number.
        dragLogStartHeight_ = log_.rc.Height;
        setDragCapture(true);
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }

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
                              grid_.draggingHThumb;
    grid_.draggingThumb = false;
    grid_.draggingHThumb = false;
    grid_.draggingCol = false;
    grid_.dragCol = -1;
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
    // Log pane height drag.
    if (draggingLog_) {
        const int want = dragLogStartHeight_ - (p.y - dragLogStartY_);
        logHeight_ = std::clamp(want, Theme::kMinLogHeight, logHeightMax_);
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
    if (shift && overGrid(p)) {
        onWheelX(p, notches);
        return;
    }
    if (p.x >= grid_.rc.X && p.x <= grid_.rc.X + grid_.rc.Width &&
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
    if (!grid_.needsXScroll()) return;
    grid_.scrollXDelta(-notches * kGridWheelStep);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::onCommand(WPARAM wParam) {
    // The menu bar's commands arrive through the same message as the drawn
    // toolbar buttons do. Their ids (gui/AppMenu.h) start well above the button
    // ids, so they are handled here, once, before the toolbar switch.
    switch (static_cast<int>(wParam)) {
    case IDM_SETTINGS_PATHS:
    case IDM_SETTINGS_CONNECTIONS:
    case IDM_SETTINGS_ENCODING:
    case IDM_SETTINGS_NAMES:
    case IDM_SETTINGS_LIMITS:
    case IDM_SETTINGS_QUARANTINE:
    case IDM_SETTINGS_PLEX:
    case IDM_SETTINGS_PROBE:
        openSettingsPage(static_cast<int>(wParam));
        return;
    case IDM_EXIT:
        // The same path as the close box, so the window's own teardown runs.
        DestroyWindow(hwnd_);
        return;
    case IDM_ABOUT:
        AboutDialog::show(hwnd_, instance_);
        return;
    default:
        break;
    }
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
        // status line names - not whatever a settings dialog configured for the
        // next start.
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
    case WM_COMMAND:
        // The menu bar's commands (gui/AppMenu.h) and any child control's
        // notification arrive here. The toolbar buttons are drawn, not real
        // controls, so they reach onCommand through the click handler instead;
        // the ids do not overlap, and the same function handles both.
        onCommand(wParam);
        return 0;
    case WM_GETMINMAXINFO: {
        // The floor the layout is designed for. Width: the eleven tabs need 946 px
        // of client (each is 24 plus 8 per character, 4 apart, starting at 6) and a
        // window's frame costs 16, so 980 keeps the whole strip on one line. Height:
        // the tab strip, two rows of toolbar buttons, the status line, a plan tab's
        // summary band, the grid and the log at their minimum, and the progress bar
        // come to a little over 400 px of client; 600 leaves room for a dozen grid
        // rows on top of that. What the window cannot fit, layoutWidgets gives back
        // to the grid by clamping the log pane's height.
        MINMAXINFO* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
        mmi->ptMinTrackSize.x = 980;
        mmi->ptMinTrackSize.y = 600;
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
            draggingLog_)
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
        if (grid_.xThumbContains(pt)) {
            SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
            return TRUE;
        }
        // The rows' thumb drags up and down, so it asks for the vertical arrow -
        // the hint that the track is a scrollbar and not another column.
        if (grid_.thumbContains(pt)) {
            SetCursor(LoadCursorW(nullptr, IDC_SIZENS));
            return TRUE;
        }
        if (grid_.edgeColAt(pt) >= 0) {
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


