#include "core/Quarantine.h"

#include "core/FileOps.h"
#include "core/PathSafety.h"

#include <algorithm>
#include <map>

namespace mo {

const wchar_t* const kQuarantineCatProbeFailed   = L"Probe failed";
const wchar_t* const kQuarantineCatUnrecognized  = L"Unrecognized format";
const wchar_t* const kQuarantineCatUnparseable   = L"Unparseable filename";
const wchar_t* const kQuarantineCatLowConfidence = L"Low-confidence parse";

namespace {

// The reasons the scan writes when a probe fails, and the reason it writes for
// a container it does not recognize.
constexpr const wchar_t* kReasonProbeError = L"ffprobe error";
constexpr const wchar_t* kReasonCorrupt    = L"File Corrupt";
constexpr const wchar_t* kReasonUnrecognized = L"Not a recognized file format";
constexpr const wchar_t* kReasonUnresolved = L"Unresolved";

std::wstring normPath(std::wstring p) {
    // Drop the extended-length prefix, unify separators, ignore case.
    if (p.rfind(L"\\\\?\\", 0) == 0) p = p.substr(4);
    std::transform(p.begin(), p.end(), p.begin(),
                   [](wchar_t c) { return c == L'/' ? L'\\' : c; });
    return toLowerAscii(p);
}

std::wstring normRoot(std::wstring r) {
    r = normPath(std::move(r));
    while (!r.empty() && r.back() == L'\\') r.pop_back();
    return r;
}

} // namespace

bool pathUnderAny(const std::wstring& path, const std::vector<std::wstring>& roots) {
    const std::wstring p = normPath(path);
    for (const auto& raw : roots) {
        if (raw.empty()) continue;
        const std::wstring r = normRoot(raw);
        if (p == r) return true;
        if (p.size() > r.size() && p.compare(0, r.size(), r) == 0 && p[r.size()] == L'\\')
            return true;
    }
    return false;
}

bool shareCapExceeded(long long moving, long long totalRows, int maxSharePercent) {
    if (maxSharePercent <= 0) return false;
    if (totalRows <= 0) return false;
    // Integer math: moving*100 > percent*total, without overflowing on big
    // libraries (both sides fit easily in long long).
    return moving * 100 > static_cast<long long>(maxSharePercent) * totalRows;
}

ProbeVerdict classifyProbeFailure(const ProbeResult& probe) {
    if (probe.ok) return ProbeVerdict::Usable;
    // Tool-side failures: ffprobe could not run at all, or the read never
    // completed. Neither says anything about the file.
    static const std::vector<std::wstring> toolFailures = {
        L"not found", L"CreatePipe", L"launch failed", L"timed out" };
    const std::wstring err = toLowerAscii(probe.error);
    for (const auto& needle : toolFailures)
        if (err.find(toLowerAscii(needle)) != std::wstring::npos)
            return ProbeVerdict::ToolUnavailable;
    return ProbeVerdict::Unusable;
}

std::vector<QuarantineCandidate> selectQuarantineCandidates(
    const std::vector<MediaFile>& rows, const Config& cfg) {
    std::vector<QuarantineCandidate> out;

    // Never touch what has already been dealt with, or anything that already
    // lives in a tree the user controls (quarantine, destinations, staging).
    const std::vector<std::wstring> skipRoots = {
        cfg.quarantineDir, cfg.tvDestinationRoot, cfg.movieDestinationRoot, cfg.tmpWorkDir };

    for (const auto& r : rows) {
        if (r.status == status::QUARANTINED || r.status == status::MOVED ||
            r.status == status::RESOLVED)
            continue;
        if (pathUnderAny(r.filePath, skipRoots)) continue;

        QuarantineCandidate c;
        c.id = r.id;
        c.filePath = r.filePath;
        c.mediaType = r.mediaType;
        c.fileSize = r.fileSize;

        // 1. Unusable: the scan already recorded a probe failure, or the row
        //    carries no probe data at all (a probe that never produced a
        //    single field is a probe that failed).
        const bool recordedProbeFailure =
            r.quarantineReason == kReasonProbeError || r.quarantineReason == kReasonCorrupt;
        const bool noProbeData =
            r.quarantineReason.empty() && r.videoHeight == 0 && r.bitrate == 0 && r.duration == 0;
        if (cfg.quarantineUnusable && (recordedProbeFailure || noProbeData)) {
            c.category = kQuarantineCatProbeFailed;
            c.quarantineReason = cfg.isQuarantineReason(r.quarantineReason)
                                     ? r.quarantineReason : kReasonCorrupt;
            c.verify = cfg.verifyProbeBeforeQuarantine;
            out.push_back(std::move(c));
            continue;
        }

        // 2. Unusable containers the scan refused before probing (.vob,
        //    .rmvb, ...). ffprobe often reads these fine, which is exactly
        //    what the verify pass decides.
        if (cfg.quarantineUnrecognized &&
            r.quarantineReason == kReasonUnrecognized) {
            c.category = kQuarantineCatUnrecognized;
            c.quarantineReason = kReasonUnrecognized;
            c.verify = cfg.verifyProbeBeforeQuarantine;
            out.push_back(std::move(c));
            continue;
        }

        // 3/4. Ambiguous: the name never produced a title we can file by.
        if (r.status == status::NEEDS_REVIEW) {
            const bool unparseable = r.reviewReason == kQuarantineCatUnparseable;
            const bool lowConfidence = r.reviewReason == kQuarantineCatLowConfidence;
            if ((cfg.quarantineUnparseable && unparseable) ||
                (cfg.quarantineLowConfidence && lowConfidence)) {
                c.category = unparseable ? kQuarantineCatUnparseable : kQuarantineCatLowConfidence;
                c.quarantineReason = kReasonUnresolved;
                out.push_back(std::move(c));
            }
        }
    }

    std::sort(out.begin(), out.end(), [](const QuarantineCandidate& a,
                                         const QuarantineCandidate& b) {
        return a.filePath < b.filePath;
    });
    return out;
}

// ---------------------------------------------------------------------------
// The job
// ---------------------------------------------------------------------------
namespace {

// A row the re-probe rescued: put the metadata back, clear the quarantine
// flag and give it the status a fresh scan would have given it, so the
// organize jobs can see it.
void restoreRescuedRow(Database& db, long long id, const MediaFile& row,
                       const ProbeResult& probe, const Config& cfg) {
    const bool parses = row.mediaType != L"UNKNOWN" && !row.parsedTitle.empty() &&
                        row.parseSource != L"NONE";
    std::vector<std::pair<std::string, SqlValue>> fields = {
        { "video_height", SqlValue::of(static_cast<long long>(probe.height)) },
        { "bitrate", SqlValue::of(probe.bitrate) },
        { "duration", SqlValue::of(probe.duration) },
        { "video_codec", SqlValue::of(probe.videoCodec) },
        { "audio_langs", SqlValue::of(joinWith(probe.audio, L",")) },
        { "sub_langs", SqlValue::of(joinWith(probe.subs, L",")) },
        { "quality_score", SqlValue::of(calculateQualityScore(probe, cfg)) },
        { "quarantine_reason", SqlValue::null() },
        { "status", SqlValue::of(std::wstring(parses ? status::PARSED : status::NEEDS_REVIEW)) },
    };
    if (!parses) {
        fields.emplace_back("review_reason", SqlValue::of(std::wstring(kQuarantineCatUnparseable)));
        fields.emplace_back("target_path",
                            SqlValue::of(reviewContextJson(L"ffprobe", probeContextJson(probe))));
    }
    db.updateFile(id, fields);
}

} // namespace

JobOutcome jobQuarantine(JobContext& ctx) {
    const Config& cfg = ctx.cfg;
    Database& db = *ctx.db;
    Logger& log = *ctx.log;
    const std::wstring script = L"quarantine";

    if (!cfg.quarantineUnusable && !cfg.quarantineUnrecognized &&
        !cfg.quarantineUnparseable && !cfg.quarantineLowConfidence) {
        const std::wstring msg =
            L"All four quarantine rules are switched off (Settings > Advanced).";
        log.warning(L"[QUARANTINE] " + msg);
        return { false, msg };
    }

    auto rows = db.getFiles("status IN (?, ?, ?, ?, ?)", {
        SqlValue::of(std::wstring(status::SCANNED)),
        SqlValue::of(std::wstring(status::PARSED)),
        SqlValue::of(std::wstring(status::NEEDS_REVIEW)),
        SqlValue::of(std::wstring(status::PLANNED)),
        SqlValue::of(std::wstring(status::FAILED)),
    });
    auto candidates = selectQuarantineCandidates(rows, cfg);
    log.info(L"[QUARANTINE] " + std::to_wstring(candidates.size()) +
             L" candidate(s) from " + std::to_wstring(rows.size()) + L" row(s).");
    if (candidates.empty()) {
        ctx.summary = L"Nothing to quarantine.";
        log.info(ctx.summary);
        return { true, ctx.summary };
    }

    // Verification needs a working ffprobe. Without it the job would move
    // files on the strength of a scan-time failure it cannot confirm.
    bool anyVerify = false;
    for (const auto& c : candidates)
        if (c.verify) { anyVerify = true; break; }
    if (anyVerify && !ffprobeAvailable()) {
        const std::wstring msg =
            L"ffprobe not found on PATH - cannot verify unusable files. "
            L"Install ffprobe, or switch off 'Re-probe before quarantine'.";
        log.error(L"[QUARANTINE] " + msg);
        return { false, msg };
    }

    std::vector<QuarantineCandidate> targets;
    std::map<long long, MediaFile> rowById;
    for (const auto& r : rows) rowById[r.id] = r;
    int rescued = 0, missing = 0;

    for (auto& c : candidates) {
        if (ctx.cancelRequested()) return { false, L"Quarantine cancelled" };
        if (!pathExists(c.filePath)) {
            log.warning(L"[QUARANTINE] gone, skipping: " + c.filePath);
            ++missing;
            continue;
        }
        if (c.verify) {
            const ProbeResult probe = ffprobeInspect(c.filePath);
            const ProbeVerdict verdict = classifyProbeFailure(probe);
            if (verdict == ProbeVerdict::ToolUnavailable) {
                const std::wstring msg = L"ffprobe could not run (" + probe.error +
                                         L") - nothing was quarantined.";
                log.error(L"[QUARANTINE] " + msg);
                return { false, msg };
            }
            const long long size = fileSizeOf(c.filePath).value_or(c.fileSize);
            if (verdict == ProbeVerdict::Usable && size >= cfg.minValidFileSize) {
                auto it = rowById.find(c.id);
                if (it != rowById.end() && ctx.mode == runmode::APPLY)
                    restoreRescuedRow(db, c.id, it->second, probe, cfg);
                ++rescued;
                log.info(L"[QUARANTINE] probe OK now, keeping: " + c.filePath +
                         (ctx.mode == runmode::APPLY ? L"" : L" (dry run: inventory not touched)"));
                continue;
            }
            // Still unusable - refresh the reason from this probe so the
            // quarantine sub-folder matches what ffprobe actually said.
            if (c.category != kQuarantineCatUnrecognized)
                c.quarantineReason = probe.error.find(L"ffprobe") != std::wstring::npos
                                         ? kReasonProbeError : kReasonCorrupt;
            log.info(L"[QUARANTINE] probe still failing: " + c.filePath +
                     L" (" + probe.error + L")");
        }
        targets.push_back(c);
    }

    ctx.plan.columns = { L"id", L"file_path", L"size", L"media_type", L"reason",
                         L"action", L"quarantine_reason", L"to" };
    for (const auto& c : targets) {
        ctx.plan.rows.push_back({
            std::to_wstring(c.id), c.filePath, std::to_wstring(c.fileSize), c.mediaType,
            c.category, L"quarantine", c.quarantineReason,
            joinPath(cfg.quarantineDir, quarantineDirFor(c.mediaType, c.quarantineReason)) });
        log.info(L"[QUARANTINE] " + c.category + L": " + c.filePath +
                 L" -> quarantine/" + quarantineDirFor(c.mediaType, c.quarantineReason));
    }

    if (ctx.plan.rows.empty()) {
        ctx.stats.emplace_back(L"verified usable, kept", rescued);
        ctx.summary = L"Quarantine: " + std::to_wstring(rescued) +
                      L" row(s) probed fine on the second try, nothing to move.";
        log.info(ctx.summary);
        return { true, ctx.summary };
    }

    const auto [csvPath, jsonPath] = writePlan(cfg, script, L"quarantine", ctx.plan);
    log.info(L"Plan written: " + csvPath);
    log.info(L"              " + jsonPath);

    // Guard rail. A plan is always written; only APPLY can be refused, so the
    // CSV is still there to inspect after a refusal.
    const long long total = db.countFiles();
    if (shareCapExceeded(static_cast<long long>(targets.size()), total,
                         cfg.quarantineMaxSharePercent)) {
        std::wstring msg = L"Quarantine cap reached: " + std::to_wstring(targets.size()) +
                           L" of " + std::to_wstring(total) + L" rows (" +
                           std::to_wstring(targets.size() * 100 / std::max<long long>(1, total)) +
                           L"%) is more than the " +
                           std::to_wstring(cfg.quarantineMaxSharePercent) +
                           L"% limit (advanced.quarantine_max_share_percent, 0 disables it).";
        if (ctx.mode == runmode::APPLY) {
            log.error(L"[QUARANTINE] " + msg);
            return { false, msg };
        }
        msg += L" Dry run only - the plan was written.";
        log.warning(L"[QUARANTINE] " + msg);
    }

    ctx.stats.emplace_back(L"candidates", static_cast<long long>(candidates.size()));
    ctx.stats.emplace_back(L"probed usable, kept", rescued);
    ctx.stats.emplace_back(L"missing, skipped", missing);
    ctx.stats.emplace_back(L"to quarantine", static_cast<long long>(targets.size()));

    if (ctx.mode != runmode::APPLY) {
        ctx.summary = L"DRY RUN: " + std::to_wstring(targets.size()) +
                      L" file(s) would be quarantined, nothing was moved.";
        log.info(ctx.summary);
        return { true, ctx.summary };
    }

    int moved = 0, failed = 0;
    for (const auto& c : targets) {
        if (ctx.cancelRequested()) break;
        const auto result = moveToQuarantine(db, log, script, ctx.mode, c.filePath,
                                             c.mediaType, c.quarantineReason, cfg, c.id);
        if (result.ok) {
            ++moved;
            // The row has left the review queue by definition.
            db.updateFile(c.id, { { "review_reason", SqlValue::null() } });
        } else {
            ++failed;
            db.updateFile(c.id, { { "status", SqlValue::of(std::wstring(status::FAILED)) } });
        }
        ctx.report(-1.0, L"Quarantined " + std::to_wstring(moved));
    }
    removeEmptyDirs(cfg, log);

    ctx.summary = L"Applied: " + std::to_wstring(moved) + L" quarantined, " +
                  std::to_wstring(failed) + L" failed, " +
                  std::to_wstring(rescued) + L" rescued by re-probe.";
    log.info(ctx.summary);
    return { true, ctx.summary };
}

} // namespace mo
