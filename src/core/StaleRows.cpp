// src/core/StaleRows.cpp - see StaleRows.h
#include "core/StaleRows.h"

#include "core/Config.h"
#include "core/Jobs.h"
#include "core/Logger.h"
#include "core/PathSafety.h"
#include "core/Quarantine.h"
#include "core/Reports.h"

#include <algorithm>
#include <iomanip>
#include <map>
#include <sstream>

namespace mo {

std::vector<std::wstring> libraryRoots(const Config& cfg) {
    std::vector<std::wstring> roots = cfg.sourceDrives;
    for (const auto& r : cfg.plexDrives) roots.push_back(r);
    // Rows the organizing jobs moved are stored under where they went, so those
    // roots own rows too.
    for (const auto* dest : { &cfg.tvDestinationRoot, &cfg.movieDestinationRoot,
                              &cfg.quarantineDir, &cfg.tmpWorkDir })
        if (!dest->empty()) roots.push_back(*dest);
    return roots;
}

namespace {

// Is one root the same place as, inside, or a parent of any known root? The
// comparison is the one Quarantine already uses and tests: case-insensitive,
// separators folded, a "\\?\" prefix and a trailing separator ignored.
bool rootKnown(const std::wstring& root, const std::vector<std::wstring>& known) {
    for (const auto& k : known) {
        if (k.empty()) continue;
        // The row's root inside a known root, or a known root deeper into the
        // row's root: either way the crawl still reaches these files.
        if (pathUnderAny(root, { k }) || pathUnderAny(k, { root })) return true;
    }
    return false;
}

// The root a row should be judged by. drive_root is written by the scan and kept
// up to date by a move, but a row with none recorded is judged by the folder its
// own path names.
std::wstring rowRoot(const Database::PathRow& row) {
    return row.root.empty() ? dirNameOf(row.path) : row.root;
}

// "1400 MB" / "52.4 GB" / "5.4 TB": the totals here run to terabytes, so a plain
// byte count in the log is unreadable.
std::wstring describeBytes(long long bytes) {
    auto digits = [](double v) {
        std::wostringstream os;
        os << std::fixed << std::setprecision(1) << v;
        std::wstring s = os.str();
        if (s.size() > 2 && s.find(L'.') != std::wstring::npos && s.back() == L'0')
            s.erase(s.end() - 2);   // "4.0 TB" -> "4 TB"
        return s;
    };
    const double mb = static_cast<double>(bytes) / (1024.0 * 1024.0);
    if (mb < 1024.0) return digits(mb) + L" MB";
    const double gb = mb / 1024.0;
    if (gb < 1024.0) return digits(gb) + L" GB";
    return digits(gb / 1024.0) + L" TB";
}

} // namespace

std::vector<Database::PathRow> stalePathRows(const std::vector<Database::PathRow>& rows,
                                             const std::vector<std::wstring>& roots) {
    std::vector<Database::PathRow> out;
    if (roots.empty()) return out;  // nothing configured: nothing may be dropped

    // The roots are worth checking once each, not once per row: a library of
    // 80,000 rows is crawled from a handful of them.
    std::map<std::wstring, bool> decided;
    out.reserve(rows.size() / 8);
    for (const auto& row : rows) {
        const std::wstring root = rowRoot(row);
        if (root.empty()) continue;
        auto it = decided.find(toLowerAscii(root));
        if (it == decided.end())
            it = decided.emplace(toLowerAscii(root), rootKnown(root, roots)).first;
        if (!it->second) out.push_back(row);
    }
    std::sort(out.begin(), out.end(), [](const Database::PathRow& a,
                                        const Database::PathRow& b) {
        return a.path < b.path;
    });
    return out;
}

std::vector<StaleRoot> staleRootCounts(const std::vector<Database::PathRow>& stale) {
    std::map<std::wstring, StaleRoot> byRoot;
    for (const auto& row : stale) {
        StaleRoot& entry = byRoot[rowRoot(row)];
        entry.root = rowRoot(row);
        ++entry.rows;
        entry.bytes += row.size;
    }
    std::vector<StaleRoot> out;
    out.reserve(byRoot.size());
    for (const auto& entry : byRoot) out.push_back(entry.second);
    std::sort(out.begin(), out.end(), [](const StaleRoot& a, const StaleRoot& b) {
        if (a.rows != b.rows) return a.rows > b.rows;
        return a.root < b.root;
    });
    return out;
}

JobOutcome jobPruneStaleRows(JobContext& ctx) {
    const Config& cfg = ctx.cfg;
    Database& db = *ctx.db;
    Logger& log = *ctx.log;
    const std::wstring script = L"prune_stale_rows";

    if (!cfg.pruneMissingSourceRows) {
        const std::wstring msg =
            L"Removing rows for missing sources is switched off (File > Settings > Job limits).";
        log.warning(L"[PRUNE] " + msg);
        return { false, msg };
    }

    const std::vector<std::wstring> roots = libraryRoots(cfg);
    if (roots.empty()) {
        // An empty source list would make every row stale, and deleting an whole
        // inventory on the strength of a broken config is not what a cleanup is
        // for. Nothing is offered and nothing is deleted.
        const std::wstring msg =
            L"No source, Plex or destination root is configured - no rows are stale.";
        log.warning(L"[PRUNE] " + msg);
        return { false, msg };
    }

    const std::vector<Database::PathRow> all = db.allPathRows();
    const std::vector<Database::PathRow> stale = stalePathRows(all, roots);
    const std::vector<StaleRoot> byRoot = staleRootCounts(stale);
    log.info(L"[PRUNE] " + std::to_wstring(stale.size()) + L" row(s) of " +
             std::to_wstring(all.size()) + L" belong to a root the config no longer names.");
    for (const auto& group : byRoot) {
        log.info(L"[PRUNE]   " + group.root + L": " + std::to_wstring(group.rows) +
                 L" row(s), " + describeBytes(group.bytes));
    }

    ctx.plan.columns = { L"id", L"file_path", L"drive_root", L"status", L"size" };
    ctx.plan.rows.reserve(stale.size());
    for (const auto& row : stale) {
        ctx.plan.rows.push_back({ std::to_wstring(row.id), row.path, row.root,
                                  row.status, std::to_wstring(row.size) });
    }
    const std::pair<std::wstring, std::wstring> written =
        writePlan(cfg, script, L"stale", ctx.plan);
    log.info(L"[PRUNE] List written: " + written.first);
    log.info(L"[PRUNE]             " + written.second);

    ctx.stats.emplace_back(L"rows checked", static_cast<long long>(all.size()));
    ctx.stats.emplace_back(L"rows for missing roots", static_cast<long long>(stale.size()));
    ctx.stats.emplace_back(L"missing roots", static_cast<long long>(byRoot.size()));

    if (stale.empty()) {
        ctx.summary = L"Every inventory row belongs to a source the config still names.";
        log.info(L"[PRUNE] " + ctx.summary);
        return { true, ctx.summary };
    }

    if (ctx.mode != runmode::APPLY) {
        ctx.summary =
            L"DRY RUN: " + std::to_wstring(stale.size()) +
            L" inventory row(s) under " + std::to_wstring(byRoot.size()) +
            L" root(s) the source list no longer names would be forgotten; no row was "
            L"deleted and no file was touched. Switch off dry run to remove them.";
        log.info(L"[PRUNE] " + ctx.summary);
        // Nothing was dropped, so nothing is recorded as dropped: the run is
        // recorded, which is what tells the next run that this was looked at.
        db.logAction(script, ctx.mode, L"REPORT", L"", ctx.summary, true);
        return { true, ctx.summary };
    }

    // Rows only - the files are never part of this job. Each deletion is written
    // to actions_log, so the row can be found again by path if it was wrong.
    db.exec("BEGIN");
    long long dropped = 0, failed = 0;
    const long long total = static_cast<long long>(stale.size());
    long long done = 0;
    for (const auto& row : stale) {
        if (ctx.cancelRequested()) break;
        ++done;
        if (done % 256 == 0 || done == total) ctx.report(done, total, L"Forgetting rows");
        if (db.deleteFileRow(row.id)) {
            ++dropped;
            db.logAction(script, ctx.mode, L"DROP_ROW", row.path,
                         L"crawled from a root no longer configured: " + rowRoot(row),
                         true);
        } else {
            ++failed;
            db.logAction(script, ctx.mode, L"DROP_ROW", row.path,
                         L"the row could not be deleted", false);
            log.error(L"[PRUNE] could not remove row " + std::to_wstring(row.id) +
                      L": " + row.path);
        }
    }
    db.exec("COMMIT");
    ctx.report(total, total, L"Forgetting rows");

    std::wstring summary = std::to_wstring(dropped) + L" inventory row(s) forgotten from " +
                           std::to_wstring(byRoot.size()) +
                           L" root(s) the source list no longer names.";
    if (failed)
        summary += L" " + std::to_wstring(failed) + L" row(s) could not be removed.";
    if (dropped + failed < total)
        summary += L" Cancelled: the rest are still in the inventory.";
    ctx.summary = summary;
    log.info(L"[PRUNE] " + summary + L" The files themselves were not touched.");
    return { failed == 0, ctx.summary };
}

} // namespace mo
