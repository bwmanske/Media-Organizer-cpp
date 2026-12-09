// src/core/PlanActions.h - review-then-apply: staging a job's proposals and
// releasing them one at a time or all at once.
//
// Before 0.8 a job in APPLY mode moved files while it built its report, so the
// grid showed what had already happened and the only way to review was a dry run
// followed by an all-or-nothing second run. Now an APPLY-mode job *stages* its
// proposals (core plan_actions) and nothing on disk changes until an action is
// executed here - one row at a time from the GUI, or every pending action with
// `--cli apply-plan` / the dashboard's Apply All.
//
// A change the user excluded (plan_exclusions) is never staged again, so the
// decision survives a re-run of the job.
#pragma once

#include "core/Database.h"
#include "core/Jobs.h"

#include <optional>
#include <string>
#include <vector>

namespace mo {

// Action kinds a staged plan can hold.
namespace planaction {
constexpr const wchar_t* MOVE        = L"MOVE";
constexpr const wchar_t* QUARANTINE  = L"QUARANTINE";
constexpr const wchar_t* RENAME_DIR  = L"RENAME_DIR";
constexpr const wchar_t* DELETE_FILE = L"DELETE";
}

// Status values of plan_actions.status. `excluded` is not stored: an excluded
// change is not in plan_actions at all, it lives in plan_exclusions.
namespace planstatus {
constexpr const wchar_t* PENDING = L"pending";
constexpr const wchar_t* DONE    = L"done";
constexpr const wchar_t* FAILED  = L"failed";
}

// Stages one job's whole plan. Actions whose (action, source_path) pair is
// excluded are dropped and returned in *suppressedOut so the caller can say how
// many decisions it honoured. Rows already `done` keep that status.
bool stagePlanActions(Database& db, const std::wstring& script,
                      const std::vector<PlanAction>& actions,
                      std::vector<PlanAction>* suppressedOut,
                      std::wstring* errorOut);

// Executes one staged action. `id` or (script, sourcePath) selects it; dryRun
// refuses everything, which is what keeps the Dry run switch meaningful.
// A DELETE proposal is deliberately never executed here - deletion stays with the
// Apply Decisions job, where each delete has to be confirmed by hand.
PlanActionRunResult executePlanAction(Database& db, Logger& log, long long id,
                                      const Config& cfg, bool dryRun);
PlanActionRunResult executePlanAction(Database& db, Logger& log,
                                      const std::wstring& script,
                                      const std::wstring& sourcePath,
                                      const Config& cfg, bool dryRun);
// The same worker with the row already in hand - what applyStagedPlan uses.
PlanActionRunResult executePlanAction(Database& db, Logger& log,
                                      const PlanAction& action,
                                      const Config& cfg, bool dryRun);

// Executes every pending action, optionally only one script's. Stops early when
// cancel is set. The counts also land in ctx.stats/ctx.plan so the GUI can show
// what it just did.
JobOutcome applyStagedPlan(JobContext& ctx, const std::wstring& scriptFilter);

// Exclusion bookkeeping, shared by GUI and CLI.
void excludePlanAction(Database& db, const std::wstring& action,
                       const std::wstring& sourcePath, const std::wstring& script,
                       const std::wstring& note);
void restorePlanAction(Database& db, const std::wstring& action,
                       const std::wstring& sourcePath);

// Serialises the inventory columns a staged action should write back, in the same
// form executePlanAction reads them (a JSON object of column -> value).
std::wstring planFieldsJson(
    const std::vector<std::pair<std::string, SqlValue>>& fields);

// The configured destination root a path sits under (tv/movie/quarantine), or an
// empty string when none of them matches. Used to record the inventory row's
// drive_root after a release, and to group the GUI's summary bars.
std::wstring planRootForDestination(const std::wstring& path, const Config& cfg);

} // namespace mo
