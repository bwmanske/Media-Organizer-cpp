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
        TAB_MOVIES, TAB_REVIEW, TAB_APPLY, TAB_SETTINGS, TAB_COUNT,
    };
    static const wchar_t* tabName(int tab);

    // --- button ids ----------------------------------------------------------
    enum Id {
        ID_SCAN = 1, ID_CLEANUP, ID_DUPES, ID_TV, ID_MOVIES, ID_REVIEW,
        ID_APPLY, ID_OPEN_DATA, ID_REFRESH, ID_SAVE_SETTINGS, ID_TEST_LLM,
        ID_TEST_TVDB, ID_CANCEL, ID_DRYRUN, ID_REFRESH_ALL, ID_LLMFALLBACK,
        ID_EDIT_DRIVES,
        // Settings > Advanced (the "advanced" block of config.json)
        ID_ADV_SPLIT_TITLES, ID_ADV_FOLDER_SERIES, ID_ADV_RAW_FIRST,
        ID_ADV_DUPES_SERIES, ID_ADV_FOLDER_SEASONS, ID_ADV_REMOVE_EMPTY,
        ID_ADV_PARTIAL_SEASONS,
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
    void openDrivesDialog();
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

    ConfigManager cfgMgr_;
    Database db_;
    std::unique_ptr<JobRunner> runner_;

    // state
    int tab_ = TAB_DASHBOARD;
    bool dryRun_ = true;
    bool llmFallback_ = true;
    bool refreshAll_ = false;
    // Settings > Advanced
    bool splitTitles_ = true;
    bool folderSeries_ = true;
    bool rawTitleFirst_ = false;
    bool dupesSeries_ = true;
    bool folderSeasons_ = true;
    bool removeEmptyDirs_ = true;
    bool partialSeasons_ = false;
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
    static const int kFieldCount = 13;
    static const int kFieldFolderLevels = 12; // lives in the Advanced column
    HWND edits_[kFieldCount] = {};
    static const wchar_t* const* fieldLabels();
    gp::Rect advOrigin_{0, 0, 0, 0}; // Advanced column anchor (Settings tab)
    int advFieldY_ = 0;              // y of the folder-levels field
    int advWidth_ = 280;             // Advanced column width, from advLabelWidth()
    int advLabelWidth();             // widest Advanced checkbox label, in pixels
};

} // namespace mo
