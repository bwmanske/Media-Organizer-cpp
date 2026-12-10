#pragma once
// Runs one core job at a time on a worker thread and marshals log lines,
// progress, and completion back to the owner window with PostMessage.
#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <thread>

#include "core/Config.h"
#include "core/Database.h"
#include "core/Jobs.h"

namespace mo {

// Messages posted to the owner window. The struct pointers are heap owned;
// the window procedure must delete them after handling.
constexpr UINT WM_APP_LOG = WM_APP + 1;      // lParam = PostedLog*
constexpr UINT WM_APP_PROGRESS = WM_APP + 2; // lParam = PostedProgress*
constexpr UINT WM_APP_DONE = WM_APP + 3;     // lParam = PostedDone*

struct PostedLog {
    int level; // 0 debug, 1 info, 2 warning, 3 error
    std::wstring text;
};
struct PostedDone {
    std::wstring jobName;
    bool ok;
    std::wstring message;
    // The mode the job actually ran in. The window cannot know it later: the
    // "Dry run" switch may have been flipped while the job was running, and the
    // plan summary has to say what that run did, not what the switch says now.
    bool dryRun = false;
};
// A progress tick, straight from JobProgress: the counts as well as the fraction,
// because the bar prints "x of y complete" rather than a bare percentage.
struct PostedProgress {
    JobProgress p;
};

class JobRunner {
public:
    // The Database must outlive the runner; the runner stays on the UI
    // thread and only hands the worker a pointer (jobs are serialized).
    JobRunner(HWND hwnd, const ConfigManager& cfgMgr, Database& db)
        : hwnd_(hwnd), cfgMgr_(cfgMgr), db_(db) {}
    ~JobRunner() { join(); }

    JobRunner(const JobRunner&) = delete;
    JobRunner& operator=(const JobRunner&) = delete;

    bool busy() const { return running_.load(); }

    // Loads a fresh Config, opens a per-job log file, builds a JobContext,
    // then invokes fn. Returns false when a job is already running.
    bool start(const std::wstring& scriptName,
               std::function<JobOutcome(JobContext&)> fn);

    void cancel() {
        if (cancelFlag_) cancelFlag_->store(true);
    }

    void join() {
        if (worker_.joinable()) worker_.join();
    }

    // Filled by the worker before WM_APP_DONE is posted; the UI thread may
    // read them after handling that message.
    std::wstring lastScript;
    PlanTable lastPlan;

private:
    void run(const std::wstring& scriptName, const std::function<JobOutcome(JobContext&)>& fn);

    HWND hwnd_;
    const ConfigManager& cfgMgr_;
    Database& db_;
    std::thread worker_;
    std::atomic<bool> running_{false};
    std::shared_ptr<std::atomic<bool>> cancelFlag_;
};

} // namespace mo
