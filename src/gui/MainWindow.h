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
#include "gui/SettingsLayout.h"   // the Settings form / log pane height split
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
        TAB_SPLIT, TAB_SETTINGS, TAB_COUNT,
    };
    static const wchar_t* tabName(int tab);
    static std::wstring viewKey(int tab);  // this tab's key in config.json

    // --- button ids ----------------------------------------------------------
    enum Id {
        ID_SCAN = 1, ID_CLEANUP, ID_DUPES, ID_TV, ID_MOVIES, ID_REVIEW,
        ID_APPLY, ID_OPEN_DATA, ID_REFRESH, ID_SAVE_SETTINGS, ID_TEST_LLM,
        ID_TEST_TVDB, ID_TEST_TMDB, ID_CANCEL, ID_DRYRUN, ID_REFRESH_ALL, ID_LLMFALLBACK,
        ID_EDIT_DRIVES, ID_EDIT_PLEX_DRIVES, ID_BROWSE_DATA,
        ID_QUARANTINE, ID_PLEX, ID_PRUNE_ROWS, ID_SPLIT_DETECT,
        // The other half of the Split Files tab: HandBrakeCLI turns the staged
        // plan into one file per episode (core/SplitEncode.h).
        ID_SPLIT_ENCODE,
        // The split tab lists one row per source file; this checkbox swaps in
        // the per-episode rows instead (core/SplitFiles.h). A third view shows
        // what the last encode pass did, which is what its button leaves in the
        // grid when it finishes (core/SplitEncode.h).
        ID_SHOW_SPLIT_CHUNKS, ID_SHOW_SPLIT_RUN,
        // Pencil button beside the split-encode folders field, the "..." folder
        // picker beside the folder its episode files are written to, and the
        // "..." file picker for the encoder itself.
        ID_EDIT_SPLIT_ROOTS, ID_BROWSE_SPLIT_OUT, ID_BROWSE_HANDBRAKE,
        // The staged plan (0.8): release one action, withdraw one, apply all.
        ID_APPLY_ALL, ID_RELEASE_ONE, ID_EXCLUDE_ONE, ID_SHOW_EXCLUDED,
        // Settings > Advanced (the "advanced" block of config.json)
        ID_ADV_SPLIT_TITLES, ID_ADV_FOLDER_SERIES, ID_ADV_RAW_FIRST,
        ID_ADV_DUPES_SERIES, ID_ADV_FOLDER_SEASONS, ID_ADV_MOVIE_FOLDERS,
        ID_ADV_LOOSE_DIRS, ID_ADV_TV_RETRY, ID_ADV_REMOVE_EMPTY,
        ID_ADV_PARTIAL_SEASONS, ID_ADV_NORMALIZE, ID_ADV_REVIEW_PLAN, ID_ADV_PRUNE_ROWS,
        // Settings > Advanced, quarantine rules
        ID_ADV_QUAR_UNUSABLE, ID_ADV_QUAR_UNRECOGNIZED, ID_ADV_QUAR_NAMES,
        ID_ADV_QUAR_LOWCONF, ID_ADV_QUAR_VERIFY,
        // Settings > Advanced, the language rule
        ID_ADV_LANG, ID_ADV_LANG_SUBS, ID_ADV_LANG_UNKNOWN_AUDIO,
        ID_ADV_LANG_UNKNOWN_SUBS, ID_ADV_LANG_ALIASES, ID_ADV_LANG_NO_DIALOGUE,
        // Settings > Advanced, files that hold two or three episodes in one file
        ID_ADV_SPLIT_MULTI, ID_ADV_SPLIT_CUTS, ID_ADV_SPLIT_TVDB, ID_ADV_SPLIT_EST,
        ID_ADV_SPLIT_ENC_FLAG,
        // Settings > Advanced, the Plex library
        ID_ADV_PLEX_MARK, ID_ADV_PLEX_HASH, ID_ADV_PLEX_DETAIL,
        ID_ADV_PLEX_PROBE, ID_ADV_PLEX_PROCESS,
        ID_ADV_PLEX_CODEC, ID_ADV_PLEX_SIZE, ID_ADV_PLEX_AUDIO,
        ID_ADV_PLEX_SUBS, ID_ADV_PLEX_ANIME,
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
    void layoutSettingsForm();           // position native edits
    void showSettingsForm(bool visible);
    void loadSettingsForm();
    void saveSettingsForm();
    void openDrivesDialog(int fieldIndex);
    // The Split Files tab: both views of the staged plan, read out of the
    // database, and the one the grid is showing right now.
    void loadSplitTables();
    void showSplitView();
    void browseFolder(int field, const wchar_t* title);
    void browseTool(int field, const wchar_t* title);
    void runJob(const wchar_t* script, std::function<JobOutcome(JobContext&)> fn);
    void setJobButtonsEnabled(bool enabled);
    void testIntegration(int id);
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
    HBRUSH editBrush_ = nullptr;
    HFONT uiFont_ = nullptr;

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
    bool llmFallback_ = true;
    bool refreshAll_ = false;
    // Settings > Advanced
    bool splitTitles_ = true;
    bool folderSeries_ = true;
    bool rawTitleFirst_ = false;
    bool dupesSeries_ = true;
    bool folderSeasons_ = true;
    bool movieFolders_ = true;      // "Encode HD"/"Movies" decides the type, not the name
    bool looseDirs_ = true;
    bool tvRetry_ = false;
    bool removeEmptyDirs_ = true;
    bool partialSeasons_ = false;
    bool normalizePaths_ = true;   // one canonical spelling per library path
    bool reviewPlan_ = true;       // a job's plan waits for review before anything moves
    bool pruneRows_ = false;       // forget inventory rows for a source that is gone
    // Settings > Advanced: the quarantine job's rules
    bool quarUnusable_ = true;      // ffprobe could not read the file
    bool quarUnrecognized_ = false; // exotic containers, if ffprobe also fails
    bool quarNames_ = true;         // "Unparseable filename"
    bool quarLowConf_ = true;       // "Low-confidence parse"
    bool quarVerify_ = true;        // re-probe before moving anything
    // Settings > Advanced: the language rule (off by default)
    bool langRule_ = false;         // audio in no preferred language, no subs
    bool langSubs_ = true;          // a preferred-language subtitle track rescues it
    bool langUnknownAudio_ = false; // rows whose audio carries no language tag
    bool langUnknownSubs_ = true;   // untagged subtitles count as no subtitles
    bool langAliases_ = true;       // fre/fra, ger/deu, chi/zho are the same tag
    bool langNoDialogue_ = true;    // silent / zxx / listed titles are exempt
    // Settings > Advanced: files that hold two or three episodes in one file
    bool splitMulti_ = true;        // S01E29E30 is left to the Split Files tab
    bool splitCuts_ = true;         // the black-frame search finds where they end
    bool splitTvdb_ = true;         // TVDB lengths guide where the seams are
    bool splitEst_ = true;          // a proportional cut is allowed, and flagged
    bool splitEncFlag_ = false;     // ... and encoded only if you say so
    // Settings > Advanced: the Plex library (curated content)
    bool plexMark_ = true;          // rows under the Plex drives are marked curated
    bool plexHash_ = true;          // they are hashed like any other file
    bool plexDetail_ = true;        // re-probe rows without codec/track detail once
    bool plexProbe_ = true;         // the comparison re-probes when detail is missing
    bool plexProcess_ = false;      // organize/quarantine jobs may touch Plex rows
    // Settings > Advanced: what makes one copy of a title better than another
    bool plexCodec_ = true;         // H.264 High profile at level 4.1 wins
    bool plexSize_ = true;          // 1080p movies, 720p TV episodes
    bool plexAudio_ = true;         // a preferred-language audio track
    bool plexSubs_ = true;          // English subtitles, incl. an anime signs/songs track
    bool plexAnime_ = true;         // TMDB decides whether a title is animation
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
    // On the Settings tab the form comes first, so the pane is drawn shorter than
    // logHeight_ whenever the form needs the room: this is the most the form leaves
    // it (0 off that tab), and the drag honours that so the handle cannot quietly
    // set a height the tab in front of you cannot show.
    int settingsLogCap_ = 0;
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

    // settings form
    static const int kFieldCount = 36;
    static const int kFieldSourceDrives = 0;   // the two drive lists each get a
    static const int kFieldPlexDrives = 16;    //   pencil button beside their row
    static const int kFieldNoDialogueTitles = 12; // the no-dialogue title list
    static const int kFieldDataDir = 19;       // where the database and logs live
    // The folders that hold split-file encodes (one file, two or three
    // episodes). Not source drives: these files are left where they are and
    // copied out of, one episode per output file. See core/SplitFiles.h.
    static const int kFieldSplitRoots = 25;
    // Where the per-episode files of those sources go. Empty means beside the
    // source, in a "<split folder> - Output" sibling; anything else is that folder,
    // with the source's path under its split root mirrored inside it.
    static const int kFieldSplitOut = 31;
    // The ten Advanced numbers live in the Advanced columns, not beside their own
    // labels, and stack in this order under the column they belong to. They have no
    // row of their own on the form: fieldRow() would put one past the last row, and
    // the label loop and the edit layout both skip numeric fields instead.
    static const int kNumFieldCount = 17;
    static const int* numericFields();  // folder levels, share %, silent year,
                                        // Plex movie height, Plex TV height, the
                                        // five numbers the probe allowance is built
                                        // from (floor, local MB/s, share MB/s,
                                        // margin %, spin-up s), and the six that
                                        // say how a split file is found, cut and
                                        // encoded
    static bool isNumericField(int field); // ... and whether an index is one
    // Which Advanced column a number stacks under, once the block's column count
    // is known. The layout pass and the vertical budget both come here.
    static int numericColumn(int index, int columns);
    static const int kFieldFolderLevels = 13;
    static const int kFieldQuarantineShare = 14;
    static const int kFieldSilentYear = 15;
    static const int kFieldMovieHeight = 17;
    static const int kFieldTvHeight = 18;
    static const int kFieldProbeTimeout = 20;
    static const int kFieldProbeLocalMB = 21;
    static const int kFieldProbeShareMB = 22;
    static const int kFieldProbeMargin = 23;
    static const int kFieldProbeSpinUp = 24;
    // The split-file cut search: how long a black run has to be to count as a
    // seam (the only fractional number on the form), how black a frame has to
    // be, how much of the file gets scanned, how long one scan may take, and
    // how many episodes one file is ever split into.
    static const int kFieldSplitBlackSeconds = 26;
    static const int kFieldSplitBlackPixels = 27;
    static const int kFieldSplitWindow = 28;
    static const int kFieldSplitTimeout = 29;
    static const int kFieldSplitMaxParts = 30;
    // The encoder itself: HandBrakeCLI's path (empty = find it) and the name of
    // one of the presets in the user's own HandBrake GUI preset list. Both are
    // rows of their own, because both are things a person picks once and forgets.
    static const int kFieldSplitEncoder = 32;
    static const int kFieldSplitPreset = 33;
    // The two encode numbers, stacked with the split switches that use them: how
    // long one chunk may take, and how many times the batch goes back over the
    // chunks that failed.
    static const int kFieldSplitEncodeTimeout = 34;
    static const int kFieldSplitEncodePasses = 35;

    // Screen row of a field. The Plex drives list is the first thing on the
    // form - it says where the curated library is before anything says where
    // the uncurated files are - and the data folder comes next, so the two
    // "where are my files" settings sit together at the top. Both were appended
    // to the field list, so their array index and their row differ.
    static int fieldRow(int field) {
        if (field == kFieldPlexDrives) return 0;
        if (field == kFieldDataDir) return 1;
        // The split-encode settings close the form: the folders the files are read
        // from, the folder their episode files go to, and the encoder that makes
        // them. They keep the rows after the last older field rather than the ones
        // their indexes would give them.
        if (field == kFieldSplitRoots) return kFieldNoDialogueTitles + 1 + 2;
        if (field == kFieldSplitOut) return kFieldNoDialogueTitles + 1 + 3;
        if (field == kFieldSplitEncoder) return kFieldNoDialogueTitles + 1 + 4;
        if (field == kFieldSplitPreset) return kFieldNoDialogueTitles + 1 + 5;
        return field + 2;
    }
    // The form's labels and edits step down from the top of the content area by
    // formPitch_, which tightens when the window - or a tall log pane - leaves less
    // than kFormPitch for them. settingsSplit() works that out; see
    // gui/SettingsLayout.h.
    int formPitch_ = kFormPitch;
    HWND edits_[kFieldCount] = {};
    static const wchar_t* const* fieldLabels();
    gp::Rect advOrigin_{0, 0, 0, 0}; // Advanced heading anchor (Settings tab)
    int advWidth_ = 280;             // one Advanced column, from advLabelWidth()
    int advCol2X_ = 0;               // x of the second column (= advX if one)
    int advCol3X_ = 0;               // x of the third column (= advCol2X_ if two)
    int advColumns_ = 1;             // 1 (stacked), 2 or 3 columns
    int advNumX_[kNumFieldCount] = {}; // x/y of each numeric Advanced field
    int advNumY_[kNumFieldCount] = {};
    int advEditOff_ = 182;           // label width before a numeric field
    int advLabelWidth();             // widest Advanced checkbox label, in pixels
    static int advColumn(int id, int columns); // which Advanced column a switch sits in
    static const wchar_t* subCaption(int id, int columns); // group caption, if any
    // What each Advanced column holds once the column count is known: switches,
    // captions and the numbers stacked under them. The layout pass and the vertical
    // budget both ask for this, so neither can measure a different block.
    void advancedCounts(int columns, AdvancedRows cols[3]) const;
    // Group captions inside a column ("Audio language rule", "Plex library"),
    // positioned by layoutSettingsForm and drawn by onPaint.
    std::vector<std::pair<gp::Rect, std::wstring>> advCaptions_;

    // --- Settings tab scrolling -------------------------------------------
    // The form and the Advanced block together are taller than a short window:
    // the log pane gives way first, and what still does not fit is scrolled. The
    // whole tab - labels, checkboxes, captions, edit boxes - moves by
    // settingsScroll_ pixels, which layoutSettingsForm clamps to
    // settingsScrollMax_.
    int settingsScroll_ = 0;
    int settingsScrollMax_ = 0;
    int settingsContentBottom_ = 0;  // where the tab's content ends, unscrolled
    int formY0_ = 0;                 // first form row, scroll offset applied
    gp::Rect settingsBar_{0, 0, 0, 0};    // the strip with the thumb
    gp::Rect settingsThumb_{0, 0, 0, 0};
    bool settingsThumbHot_ = false;       // mouse over the thumb
    bool draggingSettings_ = false;
    int dragSettingsOff_ = 0;             // where in the thumb it was grabbed
    // The band the Settings tab paints in: below the status line, above the log.
    gp::Rect settingsBand() const;
    void setSettingsScroll(int to);
    // A checkbox scrolled out of that band is not clickable either.
    bool settingsOffView(const gp::Rect& rc) const;
};

} // namespace mo
