#include "gui/JobRunner.h"

#include "core/Logger.h"
#include "core/PathIdentity.h"

namespace mo {

bool JobRunner::start(const std::wstring& scriptName,
                      std::function<JobOutcome(JobContext&)> fn) {
    if (running_.load()) return false;
    join(); // reap the previous worker
    cancelFlag_ = std::make_shared<std::atomic<bool>>(false);
    running_.store(true);
    worker_ = std::thread([this, scriptName, fn] { run(scriptName, fn); });
    return true;
}

// Worker thread body. Touches the shared Database only while the UI thread is
// idle waiting on this job (jobs are serialized one at a time).
void JobRunner::run(const std::wstring& scriptName,
                    const std::function<JobOutcome(JobContext&)>& fn) {
    JobOutcome outcome;
    bool ranDry = false;
    try {
        const Config cfg = cfgMgr_.load();
        Logger logger(cfg.logDirectory, scriptName, /*alsoConsole=*/false);
        logger.setUiCallback([this](const std::wstring& line) {
            int level = 1;
            const size_t pos = line.find(L'[');
            if (pos != std::wstring::npos && pos + 1 < line.size()) {
                switch (line[pos + 1]) {
                case L'D': level = 0; break;
                case L'W': level = 2; break;
                case L'E': level = 3; break;
                default: break;
                }
            }
            auto* msg = new PostedLog{level, line};
            if (!PostMessageW(hwnd_, WM_APP_LOG, 0, reinterpret_cast<LPARAM>(msg)))
                delete msg;
        });
        logger.info(L"=== " + scriptName + L" started ===");

        JobContext ctx;
        ctx.cfg = cfg;
        // Same as the CLI: roots are canonicalized and stored paths re-keyed to
        // one spelling before the job looks at a path (core/PathIdentity.h).
        applyPathIdentity(ctx.cfg, db_, logger);
        ctx.db = &db_;
        ctx.log = &logger;
        ctx.mode = cfg.dryRun ? runmode::DRY_RUN : runmode::APPLY;
        ranDry = ctx.mode == runmode::DRY_RUN;
        std::atomic<bool> cancelLocal(false);
        ctx.cancel = cancelFlag_.get() ? cancelFlag_.get() : &cancelLocal;
        long long lastDone = -1, lastTotal = -1;
        std::wstring lastLabel;
        ctx.progress = [this, &lastDone, &lastTotal, &lastLabel](const JobProgress& p) {
            // Jobs report as often as per file; the bar only needs to move when what
            // it prints would change - the counts, or the phase name beside them. A
            // TV season boundary keeps the counts as they are and changes only the
            // name, and that is exactly the tick worth posting.
            if (p.done == lastDone && p.total == lastTotal && p.label == lastLabel) return;
            lastDone = p.done;
            lastTotal = p.total;
            lastLabel = p.label;
            auto* msg = new PostedProgress{p};
            if (!PostMessageW(hwnd_, WM_APP_PROGRESS, 0, reinterpret_cast<LPARAM>(msg)))
                delete msg;
        };

        outcome = fn(ctx);
        lastScript = scriptName;
        lastPlan = std::move(ctx.plan);
        if (outcome.ok) logger.info(L"=== " + scriptName + L" finished ===");
        else logger.error(L"=== " + scriptName + L" failed: " + outcome.message + L" ===");
    } catch (const std::exception& e) {
        outcome.ok = false;
        outcome.message = wideFromUtf8(std::string(e.what()));
    } catch (...) {
        outcome.ok = false;
        outcome.message = L"Unknown error in job worker.";
    }

    running_.store(false);
    auto* done = new PostedDone{scriptName, outcome.ok, outcome.message, ranDry};
    if (!PostMessageW(hwnd_, WM_APP_DONE, 0, reinterpret_cast<LPARAM>(done))) delete done;
}

} // namespace mo
