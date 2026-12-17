#pragma once
// MainWindow.h - the single application window: tab strip, per-tab toolbars,
// a shared grid + activity log + progress bar, and a native-control
// Settings form. All custom painting is double-buffered (GDI+).
#include <map>
#include <memory>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "core/Config.h"
#include "core/Database.h"
#include "core/Reports.h"
#include "gui/JobRunner.h"
#include "gui/SettingsDialog.h"   // the File > Settings dialogs and their host
#include "gui/Widgets.h"

namespace mo {

class MainWindow {
public:
    static bool create(HINSTANCE instance, int showCmd);

    LRESULT handleMessage(UINT msg, WPARAM wParam, LPARAM lParam);

private:
    explicit MainWindow(HINSTANCE instance);

    // --- tabs ---------------------------------------------------------------
    enum Tab {
        TAB_DASHBOARD = 0, TAB_INVENTORY, TAB_CLEANUP, TAB_DUPES, TAB_TV,
        TAB_MOVIES, TAB_REVIEW, TAB_APPLY, TAB_QUARANTINE, TAB_PLEX,
        TAB_SPLIT, TAB_COUNT,
    };
    static const wchar_t* tabName(int tab);
    static std::wstring viewKey(int tab);  // this tab's key in config.json

    // --- button ids ----------------------------------------------------------
    enum Id {
        ID_SCAN = 1, ID_CLEANUP, ID_DUPES, ID_TV, ID_MOVIES, ID_REVIEW,
        ID_APPLY, ID_OPEN_DATA, ID_REFRESH, ID_CANCEL, ID_DRYRUN, ID_REFRESH_ALL,
        ID_QUARANTINE, ID_PLEX, ID_PRUNE_ROWS, ID_SPLIT_DETECT,
        // The other half of the Split Files tab: HandBrakeCLI turns the staged
        // plan into one file per episode (core/SplitEncode.h).
        ID_SPLIT_ENCODE,
        // The split tab lists one row per source file; this checkbox swaps in
        // the per-episode rows instead (core/SplitFiles.h). A third view shows
        // what the last encode pass did, which is what its button leaves in the
        // grid when it finishes (core/SplitEncode.h).
        ID_SHOW_SPLIT_CHUNKS, ID_SHOW_SPLIT_RUN,
        // The staged plan (0.8): release one action, withdraw one, apply all.
        ID_APPLY_ALL, ID_RELEASE_ONE, ID_EXCLUDE_ONE, ID_SHOW_EXCLUDED,
    };

    // --- message handlers -----------------------------------------------------
    void onCreate();
    void onDestroy();
    void onPaint();
    void onSize(int cx, int cy);
    void onLButtonDown(POINT p);
    void onLButtonUp(POINT p);
    void onLButtonDblClk(POINT p);
    void onMouseMove(POINT p);
    void onWheel(POINT p, int notches, bool shift);
    void onWheelX(POINT p, int notches);
    void onCommand(WPARAM wParam);
    void onAppLog(PostedLog* m);
    void onAppProgress(PostedProgress* m);
    void onAppDone(PostedDone* m);

    // --- UI plumbing ------------------------------------------------------------
    void buildToolbar();                 // buttons_/checks_ for current tab
    void refreshGrid();                  // copy plans_[tab_] into grid_
    void sortByColumn(int col);          // grid header click: sort, or flip the order
    void fitColumnToContent(int col);    // grid header border double-click
    void sortTableRows(std::vector<std::vector<std::wstring>>& rows, int col, bool asc,
                       std::vector<int>* aux, int pinnedTail = 0) const; // re-order rows
    int sortIndexFor(int tab, const std::vector<std::wstring>& columns) const;
    int columnWidth(int tab, const std::wstring& name);  // saved width, or the default
    static int pinnedTailRows(int tab);  // rows that never move (the Dashboard TOTAL)
    void applyWindowSettings(const Config& cfg);   // log height + grid views from config
    void rememberWindowSettings();       // ... and back to config.json
    void resetLogHeight();               // double-click on the log divider
    bool overLogGrip(POINT p) const;     // the divider's eight-pixel hit band
    bool overGrid(POINT p) const;       // anywhere inside the grid, header included
    void layoutWidgets(RECT client);     // assign all widget rects
    // The Split Files tab: both views of the staged plan, read out of the
    // database, and the one the grid is showing right now.
    void loadSplitTables();
    void showSplitView();
    void runJob(const wchar_t* script, std::function<JobOutcome(JobContext&)> fn);
    void setJobButtonsEnabled(bool enabled);
    // --- the settings dialogs (File > Settings) ------------------------------
    // One dialog per page, each reading and writing only its own keys. `name` is
    // the page's name in gui/SettingsPages.h; `menuId` is the File > Settings id.
    void runTest(const std::wstring& name);
    SettingsDialog::Host settingsHost();
    void openSettingsPage(int menuId);
    void refreshDashboard();
    void applyJobPlan(const std::wstring& script);
    // --- the staged plan (0.8: review the proposal, then release it) ---------
    static bool isPlanTab(int tab);            // a tab that can hold staged actions
    static const wchar_t* planScript(int tab); // which job's actions this tab shows
    static int planTabForScript(const std::wstring& script); // the other way round
    void reloadPlanRows();                     // plan_actions + plan_exclusions -> planRows_
    void buildPlanTable(int tab);              // one tab's rows, waiting ones first
    // What one row of a report table stands for, said out loud in the summary
    // strip. The organize and duplicate tabs really do show two different tables -
    // a dry run describes a series or a duplicate group, the staged plan describes
    // one file change - so the strip names the one on screen rather than letting
    // the headers change without a word of explanation. Empty for the tabs whose
    // report and plan are the same table.
    static const wchar_t* reportRowSubject(int tab);
    void releaseSelectedAction();              // the selected row, on its own
    void togglePlanExclusion(int row);         // the grid checkbox of a plan row
    void applyAllPlanActions();                // dashboard: release everything pending
    void syncPlanButtons();                    // enable/disable the plan buttons
    void drawPlanSummary(gp::Graphics& g, const gp::Font& ui,
                         const gp::Font& bold);  // the strip above the grid
    std::wstring statusLine();
    void addLocalLog(int level, const std::wstring& text);
    void updateColumnEdgeTimer();    // keeps a border dragged to the grid's edge growing
    void setDragCapture(bool on);    // keeps a drag's mouse messages coming off-window
    double visibleFrac() const;

    static LRESULT CALLBACK WndProcThunk(HWND, UINT, WPARAM, LPARAM);
    static const wchar_t* kClassName;

    HINSTANCE instance_;
    HWND hwnd_ = nullptr;

    // Resolved once, before the config is ever read: the home folder
    // (%APPDATA%\MediaOrganizer by default), plus what had to be done to get it.
    ConfigManager::HomeSetup homeSetup_;
    ConfigManager cfgMgr_;
    Database db_;
    std::unique_ptr<JobRunner> runner_;

    // state
    int tab_ = TAB_DASHBOARD;
    std::wstring dataDir_;    // shown in the status line, from the loaded config
    bool dryRun_ = true;
    bool refreshAll_ = false;
    bool reviewPlan_ = true;       // a job's plan waits for review before anything moves
    POINT mouse_{-1, -1};
    std::wstring lastJobMessage_;
    std::wstring lastJobScript_;
    bool lastJobDryRun_ = false;   // the mode that last run actually used
    // Whether that run finished. The plan band's advice line depends on it: "switch
    // Dry run off and run it again" is wrong after a run that errored out.
    bool lastJobOk_ = true;

    PlanTable plans_[TAB_COUNT]; // last plan table per tab (grid source)

    // The Split Files tab shows the staged plan three ways: one row per
    // multi-episode source file (where the cuts were found), one row per
    // planned episode file (what an encode pass makes), and the report of the
    // encode pass that just ran. The first two come out of the split_sources /
    // split_chunks tables, so the tab still says what is waiting after the
    // program is closed and opened again; the third only lasts a session, which
    // is why it is kept here rather than in plans_[].
    PlanTable splitSourceTable_;
    PlanTable splitChunkTable_;
    PlanTable splitRunTable_;

    // The staged plan (0.8). A planning job records the changes it proposes in
    // plan_actions and touches nothing on disk; an action only runs when it is
    // released. The plan tabs show those rows, and a change the user withdrew
    // stays visible but struck through. Row i of plans_[tab] is planRows_[tab][i].
    struct PlanRow {
        long long id = 0;              // plan_actions.id, 0 for an exclusion entry
        long long fileId = 0;          // media_files.id, the id the job's report showed
        std::wstring action;           // MOVE | QUARANTINE | RENAME_DIR
        std::wstring sourcePath;
        std::wstring dest;             // where it would go (directory + name)
        std::wstring destRoot;         // that, folded to the configured root it lands in
        std::wstring note;             // the job's reason, or the failure text
        std::wstring stagedAt;         // when that plan was written
        // What the job knew about the file itself, carried from the report so the
        // staged grid can show the same row the report showed (0.19).
        std::wstring mediaType;        // TV | MOVIE | UNKNOWN
        std::wstring finding;          // which rule fired, and what it saw
        long long bytes = 0;
        bool excluded = false;         // withdrawn by the user: never re-planned
        bool failed = false;           // released once and failed
    };
    std::vector<PlanRow> planRows_[TAB_COUNT];
    // A plan tab's staged columns, and one staged row's cells for them. The
    // quarantine and junk tabs stage exactly the files their report listed, so
    // their staged rows carry that report's columns and the tab shows one table
    // whichever half of the job is on screen (see core/ReportColumns.h). The
    // organize and duplicate tabs really are two tables - a dry run describes a
    // series or a duplicate group, the staged plan describes one file change - so
    // those keep the review columns and the strip says which one is in front.
    static std::vector<std::wstring> planColumnsFor(int tab);
    static std::vector<std::wstring> planCellsFor(int tab, const PlanRow& row);
    // Which job's *report* a plan tab is showing (see showsRunReport). A dry run
    // writes a report and stages nothing, so the grid keeps the table that run
    // produced instead of going blank; this says when the report, not a staged
    // plan, is what is on screen. Cleared once the tab has staged rows of its own.
    std::wstring reportScript_[TAB_COUNT];
    bool showsRunReport(int tab) const;
    // Grid row -> index in planRows_[tab], so a click can find its action again.
    std::vector<int> planVisible_[TAB_COUNT];
    // The numbers behind the summary strip, refreshed with buildPlanTable.
    struct PlanSummary {
        long long pending = 0;               // waiting to be released
        long long failed = 0;                // released once, did not work
        long long excluded = 0;              // withdrawn, never planned again
        long long bytes = 0;                 // pending bytes
        std::vector<std::tuple<std::wstring, long long, long long>> actions; // kind/count/bytes
        std::vector<std::pair<std::wstring, long long>> destinations;         // root/bytes
    };
    PlanSummary planSummary_[TAB_COUNT];
    long long pendingTotal_ = 0;       // pending actions, every job together
    long long pendingBytes_ = 0;
    bool showExcluded_ = false;        // plan tabs: also list the withdrawn rows
    // The Split Files tab: one row per source file, or one row per planned
    // episode file, or the report of the encode pass that just ran. The first two
    // checkboxes switch between the pair; the encode report replaces them until one
    // of the two is switched on again.
    bool splitChunksView_ = false;
    bool splitRunView_ = false;

    // widgets
    std::vector<Button> buttons_;
    std::vector<CheckBox> checks_;
    Grid grid_;
    // Column widths the user dragged, keyed by (tab, column title): a column made
    // wider on the TV tab stays wider there, and other tabs keep their own.
    // Seeded from config.json and written back when it changes.
    std::map<std::pair<int, std::wstring>, int> colWidths_;
    // Which column each tab's grid is sorted by, and in which direction: the
    // tabs have different columns, so the sort belongs to the tab. Stored by
    // column *name* (and in config.json), so it survives a column being renamed.
    std::map<int, std::pair<std::wstring, bool>> tabSort_;
    int gridHoverEdge_ = -1;           // header border under the mouse, for the cursor
    bool gridXThumbHot_ = false;       // sideways thumb under the mouse
    bool edgeTimerOn_ = false;         // timer growing a column dragged to the grid's edge
    LogView log_;
    // The log pane's height is the user's: the divider between grid and log
    // drags it, and it is kept in config.json (`log_height`).
    int logHeight_ = Theme::kLogHeight;
    int logHeightMax_ = 400;           // what this window can give the log
    gp::Rect logGrip_{0, 0, 0, 0};     // the draggable divider, above the log
    bool draggingLog_ = false;
    int dragLogStartY_ = 0;
    int dragLogStartHeight_ = 0;
    bool logGripHover_ = false;        // for the cursor and the highlighted divider
    ProgressBar progress_;
    gp::Rect tabStripRc_{0, 0, 0, 0};
    gp::Rect statusRc_{0, 0, 0, 0};
    gp::Rect summaryRc_{0, 0, 0, 0};   // the plan summary strip, above the grid
    gp::Rect cancelRect_{0, 0, 0, 0};

};

} // namespace mo
