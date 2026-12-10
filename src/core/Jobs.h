// src/core/Jobs.h - the seven operations (one per Python script), GUI/CLI-neutral.
// The eighth job, quarantine, has no Python counterpart and lives in
// core/Quarantine.h.
#pragma once

#include "core/Config.h"
#include "core/Database.h"
#include "core/Ffprobe.h"
#include "core/Logger.h"
#include "core/NameParse.h"
#include "core/Reports.h"

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace mo {

// One progress tick. The counts are the point: a bar that only knows a percentage
// cannot say what it is a percentage *of*, and the GUI prints "x of y complete".
//   total > 0  -> frac is done/total, and both counts are worth printing.
//   total == 0 -> the job has no idea how far along it is (a crawl that discovers
//                 its files as it goes); frac is -1 and only `label` can be shown.
struct JobProgress {
    double frac = -1.0;
    long long done = 0;
    long long total = 0;
    std::wstring label; // what the job is counting, e.g. L"Looking up series on TVDB"
};

struct JobContext {
    Config cfg;
    Database* db = nullptr;
    Logger* log = nullptr;
    std::wstring mode;                       // DRY_RUN | APPLY
    std::atomic<bool>* cancel = nullptr;
    std::function<void(const JobProgress&)> progress;

    PlanTable plan;                          // result table for GUI grids
    std::vector<std::pair<std::wstring, long long>> stats;
    std::wstring summary;                    // one-line human summary

    bool cancelRequested() const { return cancel && cancel->load(); }
    // Every job reports the same way: how many things it has done, and how many
    // there are to do. A job that cannot know the second (the two tree crawls,
    // before they have counted the tree) passes total = 0.
    void report(long long done, long long total,
                const std::wstring& label = std::wstring()) const {
        if (!progress) return;
        double frac = -1.0;
        if (total > 0 && done >= 0) {
            frac = static_cast<double>(done) / static_cast<double>(total);
            if (frac > 1.0) frac = 1.0; // a count that overshoots a stale total
        }
        progress(JobProgress{frac, done, total, label});
    }
};

struct JobOutcome {
    bool ok = false;
    std::wstring message; // error or human-readable result
};

// The seven jobs, mirroring scan_inventory.py, cleanup_unnecessary.py,
// find_duplicates.py, organize_tv.py, organize_movies.py, review_queue.py
// and apply_decisions.py.
JobOutcome jobScanInventory(JobContext& ctx, bool refreshAll);
JobOutcome jobCleanupJunk(JobContext& ctx);
JobOutcome jobFindDuplicates(JobContext& ctx);
JobOutcome jobOrganizeTv(JobContext& ctx);
JobOutcome jobOrganizeMovies(JobContext& ctx);
JobOutcome jobGenerateReviewQueue(JobContext& ctx);
JobOutcome jobApplyDecisions(JobContext& ctx);

// The 0.8 review step: execute the actions a planning job staged in plan_actions.
// scriptFilter empty = every script's pending actions, otherwise just that job's.
// This is the only path that turns a plan into file-system changes from the GUI.
JobOutcome jobApplyPlan(JobContext& ctx, const std::wstring& scriptFilter = std::wstring());

// Called by a planning job after it stages its plan. Does nothing while
// cfg.reviewPlannedChanges is on (the default): with it off, the job releases what
// it just staged, which is the pre-0.8 behaviour of an apply run. Appends what
// happened to ctx.summary.
void releasePlanWithoutReview(JobContext& ctx, const std::wstring& script);

// ---------------------------------------------------------------------------
// Exposed pieces (also used by tests)
// ---------------------------------------------------------------------------
// Junk classification for one filename; returns the reason or "".
std::wstring classifyJunk(const std::wstring& filename, long long size,
                          const Config& cfg);

struct DupGroup {
    std::wstring kind; // HASH | TV | MOVIE
    std::wstring key;
    std::vector<MediaFile> files;
};
std::vector<DupGroup> buildDuplicateGroups(const std::vector<MediaFile>& rows,
                                          const Config& cfg);
// true when a ranks strictly better (kept) than b: score desc, size desc, path asc.
bool dupRankLess(const MediaFile& a, const MediaFile& b);

// The tv job's row selection: the `where` clause and parameters for
// Database::getFiles. A row parked in review is only considered when this job
// can fix the reason it got there; `retryUnmatched` decides whether the two
// metadata failures ("No metadata match", "Ambiguous metadata match") count as
// fixable, which is what lets a parser improvement reach rows already queued.
std::pair<std::string, std::vector<SqlValue>> tvRowSelection(bool retryUnmatched);

// SQL fragment appended to every job's row selection. A row scanned from a Plex
// drive is part of the library that is already curated: it sits where it
// belongs, so by default no job may move, rename or quarantine it. Switching
// advanced.plex_allow_jobs on lets the jobs act on those rows too.
std::string plexRowFilter(const Config& cfg);

// true when a freshly parsed name should replace what a row already stores.
// A re-parse may never lose information (an LLM-resolved row must not fall
// back to UNKNOWN just because the fallback was switched off).
bool adoptReparse(const ParsedName& parsed, const MediaFile& row);

// Quality score from probe metadata (config weights).
double calculateQualityScore(const ProbeResult& meta, const Config& cfg);

// Wrap a JSON value under a context key, e.g. key="ffprobe" -> {"ffprobe": <valueJson>}
std::wstring reviewContextJson(const std::wstring& key, const std::wstring& valueJson);

// The ffprobe part of a review context: {"height":..,"bitrate":..,...}.
std::wstring probeContextJson(const ProbeResult& meta);

// A single decision from decisions.json.
struct Decision {
    long long id = 0;
    std::wstring action;         // rename|move|quarantine|delete|keep
    std::wstring newTitle;
    std::optional<int> season, episode, year;
    std::wstring mediaType;      // optional override
    std::wstring targetPath;     // for move/rename
    std::wstring quarantineReason;
    bool confirmDelete = false;
    std::wstring note;
    bool valid = false;
};
std::vector<Decision> loadDecisions(const std::wstring& path, std::wstring* errorOut);
std::wstring deriveDecisionName(const Decision& d, const MediaFile& row,
                                const std::wstring& ext);

} // namespace mo
