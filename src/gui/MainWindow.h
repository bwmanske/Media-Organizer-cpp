#pragma once
// MainWindow.h - the single application window: tab strip, per-tab toolbars,
// a shared grid + activity log + progress bar, and a native-control
// Settings form. All custom painting is double-buffered (GDI+).
#include <memory>
#include <string>
#include <vector>

#include "core/Config.h"
#include "core/Database.h"
#include "core/Reports.h"
#include "gui/JobRunner.h"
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
        TAB_SETTINGS, TAB_COUNT,
    };
    static const wchar_t* tabName(int tab);

    // --- button ids ----------------------------------------------------------
    enum Id {
        ID_SCAN = 1, ID_CLEANUP, ID_DUPES, ID_TV, ID_MOVIES, ID_REVIEW,
        ID_APPLY, ID_OPEN_DATA, ID_REFRESH, ID_SAVE_SETTINGS, ID_TEST_LLM,
        ID_TEST_TVDB, ID_CANCEL, ID_DRYRUN, ID_REFRESH_ALL, ID_LLMFALLBACK,
        ID_EDIT_DRIVES, ID_EDIT_PLEX_DRIVES, ID_BROWSE_DATA,
        ID_QUARANTINE, ID_PLEX,
        // Settings > Advanced (the "advanced" block of config.json)
        ID_ADV_SPLIT_TITLES, ID_ADV_FOLDER_SERIES, ID_ADV_RAW_FIRST,
        ID_ADV_DUPES_SERIES, ID_ADV_FOLDER_SEASONS, ID_ADV_LOOSE_DIRS, ID_ADV_TV_RETRY, ID_ADV_REMOVE_EMPTY,
        ID_ADV_PARTIAL_SEASONS, ID_ADV_NORMALIZE,
        // Settings > Advanced, quarantine rules
        ID_ADV_QUAR_UNUSABLE, ID_ADV_QUAR_UNRECOGNIZED, ID_ADV_QUAR_NAMES,
        ID_ADV_QUAR_LOWCONF, ID_ADV_QUAR_VERIFY,
        // Settings > Advanced, the language rule
        ID_ADV_LANG, ID_ADV_LANG_SUBS, ID_ADV_LANG_UNKNOWN_AUDIO,
        ID_ADV_LANG_UNKNOWN_SUBS, ID_ADV_LANG_ALIASES, ID_ADV_LANG_NO_DIALOGUE,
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
    void onWheel(POINT p, int notches);
    void onCommand(WPARAM wParam);
    void onAppLog(PostedLog* m);
    void onAppDone(PostedDone* m);

    // --- UI plumbing ------------------------------------------------------------
    void buildToolbar();                 // buttons_/checks_ for current tab
    void refreshGrid();                  // copy plans_[tab_] into grid_
    void layoutWidgets(RECT client);     // assign all widget rects
    void layoutSettingsForm();           // position native edits
    void showSettingsForm(bool visible);
    void loadSettingsForm();
    void saveSettingsForm();
    void openDrivesDialog(int fieldIndex);
    void browseDataDir();
    void runJob(const wchar_t* script, std::function<JobOutcome(JobContext&)> fn);
    void setJobButtonsEnabled(bool enabled);
    void testIntegration(int id);
    void refreshDashboard();
    void applyJobPlan(const std::wstring& script);
    std::wstring statusLine();
    void addLocalLog(int level, const std::wstring& text);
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
    bool looseDirs_ = true;
    bool tvRetry_ = false;
    bool removeEmptyDirs_ = true;
    bool partialSeasons_ = false;
    bool normalizePaths_ = true;   // one canonical spelling per library path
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

    PlanTable plans_[TAB_COUNT]; // last plan table per tab (grid source)

    // widgets
    std::vector<Button> buttons_;
    std::vector<CheckBox> checks_;
    Grid grid_;
    LogView log_;
    ProgressBar progress_;
    gp::Rect tabStripRc_{0, 0, 0, 0};
    gp::Rect statusRc_{0, 0, 0, 0};
    gp::Rect cancelRect_{0, 0, 0, 0};

    // settings form
    static const int kFieldCount = 20;
    static const int kFieldSourceDrives = 0;   // the two drive lists each get a
    static const int kFieldPlexDrives = 16;    //   pencil button beside their row
    static const int kFieldNoDialogueTitles = 12; // the no-dialogue title list
    static const int kFieldDataDir = 19;       // where the database and logs live
    // The five Advanced numbers live in the Advanced columns, not beside their
    // own labels, and stack in this order under the column they belong to.
    static const int kNumFieldCount = 5;
    static const int* numericFields();  // folder levels, share %, silent year,
                                        // Plex movie height, Plex TV height
    static bool isNumericField(int field); // ... and whether an index is one
    static const int kFieldFolderLevels = 13;
    static const int kFieldQuarantineShare = 14;
    static const int kFieldSilentYear = 15;
    static const int kFieldMovieHeight = 17;
    static const int kFieldTvHeight = 18;

    // Screen row of a field. The Plex drives list is the first thing on the
    // form - it says where the curated library is before anything says where
    // the uncurated files are - and the data folder comes next, so the two
    // "where are my files" settings sit together at the top. Both were appended
    // to the field list, so their array index and their row differ.
    static int fieldRow(int field) {
        if (field == kFieldPlexDrives) return 0;
        if (field == kFieldDataDir) return 1;
        return field + 2;
    }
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
    // Group captions inside a column ("Audio language rule", "Plex library"),
    // positioned by layoutSettingsForm and drawn by onPaint.
    std::vector<std::pair<gp::Rect, std::wstring>> advCaptions_;
};

} // namespace mo
