#include "core/PlanActions.h"

#include "core/FileOps.h"
#include "core/PathSafety.h"
#include "core/common.h"

#include <nlohmann/json.hpp>

#include <cwctype>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

namespace mo {

namespace fs = std::filesystem;

// Columns a staged action may write back to media_files. Deliberately a small
// allow-list: the names are pasted into an UPDATE, so nothing that is not listed
// here can reach the SQL at all.
static const std::set<std::string> kWritableColumns = {
    "status", "file_path", "target_path", "drive_root", "media_type", "parsed_title",
    "season", "episode", "year", "official_name", "official_year",
    "episode_name", "tvdb_id", "tmdb_id", "quarantine_reason", "review_reason",
    "quality_score",
};

// Case-insensitive Windows prefix test, with the separator boundary respected.
static bool underRoot(const std::wstring& path, const std::wstring& root) {
    if (root.empty() || path.size() < root.size()) return false;
    for (size_t i = 0; i < root.size(); ++i) {
        wchar_t a = path[i], b = root[i];
        if (a == L'\\') a = L'/';
        if (b == L'\\') b = L'/';
        if (std::towlower(a) != std::towlower(b)) return false;
    }
    return path.size() == root.size() || path[root.size()] == L'\\' ||
           path[root.size()] == L'/';
}

// The inventory's drive_root for a file that has just been released into `path`:
// the configured root it now sits under, which is what the scan would record.
// Empty means "leave the row's root alone": nothing configured matches it.
// The GUI groups its summary bars by the same value.
std::wstring planRootForDestination(const std::wstring& path, const Config& cfg) {
    for (const std::wstring* root : { &cfg.tvDestinationRoot, &cfg.movieDestinationRoot,
                                      &cfg.quarantineDir })
        if (underRoot(path, *root)) return *root;
    return {};
}

bool stagePlanActions(Database& db, const std::wstring& script,
                      const std::vector<PlanAction>& actions,
                      std::vector<PlanAction>* suppressedOut,
                      std::wstring* errorOut) {
    std::vector<PlanAction> kept;
    kept.reserve(actions.size());
    const std::vector<std::wstring> excludedKeys = db.planExclusionKeys();
    const std::set<std::wstring> skip(excludedKeys.begin(), excludedKeys.end());
    for (const auto& a : actions) {
        const std::wstring key = a.action + L"\x1f" + a.sourcePath;
        if (skip.count(key)) {
            PlanAction e = a;
            e.excluded = true;
            if (suppressedOut) suppressedOut->push_back(std::move(e));
            continue;
        }
        kept.push_back(a);
    }
    // replacePlanActions drops the excluded keys as well, so a caller that hands
    // us a list it already filtered still cannot stage an excluded change.
    return db.replacePlanActions(script, kept, errorOut);
}

std::wstring planFieldsJson(const std::vector<std::pair<std::string, SqlValue>>& fields) {
    nlohmann::json j = nlohmann::json::object();
    for (const auto& [name, value] : fields) {
        if (!kWritableColumns.count(name)) continue;
        switch (value.kind) {
        case SqlValue::Kind::Null: j[name] = nullptr; break;
        case SqlValue::Kind::Int:  j[name] = value.i; break;
        case SqlValue::Kind::Real: j[name] = value.r; break;
        case SqlValue::Kind::Text: j[name] = utf8FromWide(value.s); break;
        }
    }
    if (j.empty()) return {};
    return wideFromUtf8(j.dump());
}

void excludePlanAction(Database& db, const std::wstring& action,
                       const std::wstring& sourcePath, const std::wstring& script,
                       const std::wstring& note) {
    db.addPlanExclusion(action, sourcePath, script, note);
    // The proposal is withdrawn now, not only at the next planning run - in every
    // job's plan, since the exclusion itself is not tied to one job.
    db.deletePlanActionByKey(action, sourcePath);
}

void restorePlanAction(Database& db, const std::wstring& action,
                       const std::wstring& sourcePath) {
    db.clearPlanExclusion(action, sourcePath);
}

PlanActionRunResult executePlanAction(Database& db, Logger& log, long long id,
                                      const Config& cfg, bool dryRun) {
    PlanActionRunResult res;
    if (dryRun) {
        res.message = L"Dry run is on - nothing is applied.";
        return res;
    }
    PlanAction action;
    if (!db.planActionById(id, action)) {
        res.message = L"No staged action with id " + std::to_wstring(id) + L".";
        return res;
    }
    return executePlanAction(db, log, action, cfg, dryRun);
}

PlanActionRunResult executePlanAction(Database& db, Logger& log,
                                      const std::wstring& script,
                                      const std::wstring& sourcePath,
                                      const Config& cfg, bool dryRun) {
    const long long id = db.findPlanActionByPath(script, sourcePath);
    if (id < 0) {
        PlanActionRunResult res;
        res.message = L"Nothing staged for " + sourcePath + L" in " + script + L".";
        return res;
    }
    return executePlanAction(db, log, id, cfg, dryRun);
}

// The worker: takes the staged row itself, so both entry points share one path.
PlanActionRunResult executePlanAction(Database& db, Logger& log,
                                      const PlanAction& action,
                                      const Config& cfg, bool dryRun) {
    PlanActionRunResult res;
    res.id = action.id;
    res.action = action.action;
    res.sourcePath = action.sourcePath;

    if (dryRun) {
        res.message = L"Dry run is on - nothing is applied.";
        return res;
    }
    if (action.status != planstatus::PENDING) {
        res.message = action.action + L" " + action.sourcePath + L" is already " +
                      action.status + L".";
        return res;
    }
    if (action.action == planaction::DELETE_FILE) {
        res.message = L"Deletions are not released from a plan - use Apply Decisions,"
                      L" where each delete has to be confirmed.";
        db.setPlanActionDetail(action.id, L"refused: delete needs Apply Decisions");
        return res;
    }
    MediaFile row;
    bool haveRow = false;
    if (action.fileId > 0) haveRow = db.getFileById(action.fileId, row);
    if (!haveRow) {
        const std::optional<long long> byPath = db.findFileByPath(action.sourcePath);
        if (byPath) haveRow = db.getFileById(*byPath, row);
    }
    std::wstring sourcePath = action.sourcePath;
    if (!pathExists(sourcePath) && action.action != planaction::RENAME_DIR && haveRow &&
        !row.filePath.empty() && row.filePath != sourcePath && pathExists(row.filePath)) {
        // The file has moved since the plan was staged - typically a season
        // directory that an earlier action of the same plan just renamed. The
        // plan follows the row; the exclusion key stays the staged path.
        log.info(L"[PLAN] " + sourcePath + L" is no longer there, following the inventory"
                 L" row at " + row.filePath);
        sourcePath = row.filePath;
    }
    if (!pathExists(sourcePath)) {
        res.message = L"The file is no longer there: " + action.sourcePath;
        res.ok = false;
        db.setPlanActionStatus(action.id, planstatus::FAILED, res.message);
        db.logAction(action.script, runmode::APPLY, L"PLAN_" + action.action + L"_FAILED",
                     action.sourcePath, res.message, false);
        return res;
    }

    // Whatever the job had decided about this row (official title, ids, ...).
    std::vector<std::pair<std::string, SqlValue>> fields;
    if (!action.fieldsJson.empty()) {
        auto parsed = nlohmann::json::parse(utf8FromWide(action.fieldsJson), nullptr, false);
        if (!parsed.is_discarded() && parsed.is_object()) {
            for (auto it = parsed.begin(); it != parsed.end(); ++it) {
                if (!kWritableColumns.count(it.key())) continue;
                if (it.value().is_null())
                    fields.emplace_back(it.key(), SqlValue::null());
                else if (it.value().is_number_integer())
                    fields.emplace_back(it.key(), SqlValue::of(it.value().get<long long>()));
                else if (it.value().is_number())
                    fields.emplace_back(it.key(), SqlValue::of(it.value().get<double>()));
                else if (it.value().is_string())
                    fields.emplace_back(it.key(),
                                        SqlValue::of(wideFromUtf8(it.value().get<std::string>())));
            }
        }
    }

    const std::wstring mode = runmode::APPLY;
    if (action.action == planaction::RENAME_DIR) {
        if (action.destDir.empty() || isDirectory(action.destDir)) {
            res.message = L"The new directory name is missing or already exists.";
            db.setPlanActionStatus(action.id, planstatus::FAILED, res.message);
            return res;
        }
        // The corrected name may nest one level deeper than the old directory,
        // and MoveFileEx will not create the parent for us.
        createDirectories(fs::path(action.destDir).parent_path().wstring());
        if (!renameDirectory(action.sourcePath, action.destDir, cfg)) {
            res.message = L"Directory rename failed: " + action.destDir;
            db.setPlanActionStatus(action.id, planstatus::FAILED, res.message);
            db.logAction(action.script, mode, L"RENAME_DIR_FAILED", action.sourcePath,
                         res.message, false);
            return res;
        }
        const long long rewritten = db.rebasePaths(action.sourcePath, action.destDir);
        res.ok = true;
        res.finalPath = action.destDir;
        res.message = L"Renamed directory, " + std::to_wstring(rewritten) +
                      L" row(s) followed it.";
        db.logAction(action.script, mode, L"RENAME_DIR", action.sourcePath,
                     L"-> " + action.destDir, true);
        db.deletePlanAction(action.id);
        log.info(L"[PLAN] " + action.sourcePath + L" -> " + action.destDir + L" (" +
                 std::to_wstring(rewritten) + L" rows re-pathed)");
        return res;
    }

    MoveResult move;
    if (action.action == planaction::QUARANTINE) {
        const std::wstring reason = action.reason.empty() ? L"Unresolved" : action.reason;
        if (!cfg.isQuarantineReason(reason)) {
            res.message = L"Unknown quarantine reason: " + reason;
            db.setPlanActionStatus(action.id, planstatus::FAILED, res.message);
            return res;
        }
        move = moveToQuarantine(db, log, action.script, mode, sourcePath,
                                row.mediaType, reason, cfg,
                                haveRow ? std::optional<long long>(row.id) : std::nullopt);
        if (move.ok && haveRow) {
            std::vector<std::pair<std::string, SqlValue>> after = {
                { "target_path", SqlValue::of(move.finalPath) } };
            const std::wstring root = planRootForDestination(move.finalPath, cfg);
            if (!root.empty()) after.emplace_back("drive_root", SqlValue::of(root));
            db.updateFile(row.id, after);
        }
    } else if (action.action == planaction::MOVE) {
        if (action.destDir.empty() || action.newName.empty()) {
            res.message = L"The staged move has no destination.";
            db.setPlanActionStatus(action.id, planstatus::FAILED, res.message);
            return res;
        }
        move = safeMove(db, log, action.script, mode, sourcePath, action.destDir,
                        action.newName, cfg,
                        haveRow ? std::optional<long long>(row.id) : std::nullopt);
        if (move.ok && haveRow) {
            fields.emplace_back("file_path", SqlValue::of(move.finalPath));
            fields.emplace_back("target_path", SqlValue::of(move.finalPath));
            // The row now belongs to the destination root, not the share it was
            // scanned from; that is what the Inventory tab groups by.
            const std::wstring root = planRootForDestination(move.finalPath, cfg);
            if (!root.empty()) fields.emplace_back("drive_root", SqlValue::of(root));
        }
    } else {
        res.message = L"Unknown staged action: " + action.action;
        db.setPlanActionStatus(action.id, planstatus::FAILED, res.message);
        return res;
    }

    if (!move.ok) {
        res.message = L"The move failed";
        if (!move.notes.empty()) res.message += L": " + joinWith(move.notes, L"; ");
        db.setPlanActionStatus(action.id, planstatus::FAILED, res.message);
        if (haveRow)
            db.updateFile(row.id, { { "status", SqlValue::of(std::wstring(status::FAILED)) } });
        return res;
    }

    if (haveRow && !fields.empty()) db.updateFile(row.id, fields);
    db.deletePlanAction(action.id);
    res.ok = true;
    res.finalPath = move.finalPath;
    res.message = sourcePath + L" -> " + move.finalPath;
    log.info(L"[PLAN] released " + res.message);
    return res;
}

JobOutcome applyStagedPlan(JobContext& ctx, const std::wstring& scriptFilter) {
    auto& db = *ctx.db;
    auto& log = *ctx.log;
    const std::wstring script = L"apply_plan";
    const bool dryRun = ctx.mode == runmode::APPLY ? false : true;

    auto pending = db.planActions(scriptFilter, planstatus::PENDING);
    if (pending.empty())
        return { true, L"Nothing staged to apply." };
    if (dryRun) {
        std::wstring msg = L"Staged: " + std::to_wstring(pending.size()) +
                           L" action(s). Turn off Dry run to release them.";
        log.info(L"[PLAN] " + msg);
        return { false, msg };
    }

    ctx.plan.columns = { L"id", L"script", L"action", L"file_path", L"result" };
    int applied = 0, failed = 0, refused = 0;
    for (size_t i = 0; i < pending.size(); ++i) {
        if (ctx.cancelRequested())
            return { false, L"Apply plan cancelled after " + std::to_wstring(applied) +
                            L" action(s)." };
        const PlanAction& a = pending[i];
        ctx.report(static_cast<double>(i) / pending.size(),
                   L"Releasing " + std::to_wstring(pending.size() - i) + L" action(s)");
        if (a.action == planaction::DELETE_FILE) {
            ++refused;
            ctx.plan.rows.push_back({ std::to_wstring(a.id), a.script, a.action,
                                      a.sourcePath, L"REFUSED (use Apply Decisions)" });
            continue;
        }
        const PlanActionRunResult r = executePlanAction(db, log, a, ctx.cfg, false);
        if (r.ok) {
            ++applied;
            ctx.plan.rows.push_back({ std::to_wstring(a.id), a.script, a.action,
                                      a.sourcePath, r.finalPath });
        } else {
            ++failed;
            ctx.plan.rows.push_back({ std::to_wstring(a.id), a.script, a.action,
                                      a.sourcePath, r.message });
        }
    }

    if (applied > 0) removeEmptyDirs(ctx.cfg, log);
    ctx.stats = {
        { L"released", applied },
        { L"failed", failed },
        { L"refused (delete)", refused },
        { L"still pending", db.planActionCount(planstatus::PENDING) },
    };
    ctx.summary = std::to_wstring(applied) + L" released, " + std::to_wstring(failed) +
                  L" failed, " + std::to_wstring(refused) + L" refused.";
    log.info(L"[PLAN] " + ctx.summary);
    return { failed == 0, ctx.summary };
}

} // namespace mo
