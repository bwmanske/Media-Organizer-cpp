#include "core/Jobs.h"
#include "core/FileOps.h"
#include "core/Hashing.h"
#include "core/LlmClient.h"
#include "core/NameParse.h"
#include "core/PathSafety.h"
#include "core/PlanActions.h"
#include "core/ReportColumns.h"
#include "core/SplitFiles.h"
#include "core/TmdbClient.h"
#include "core/TextMatch.h"
#include "core/TvdbClient.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <tuple>

namespace mo {

namespace fs = std::filesystem;

using nlohmann::json;

// What a job does with the changes it just proposed. A dry run leaves them in the
// report only; an apply run stages them in the database so they can be reviewed,
// excluded row by row, and released one at a time or all at once (nothing on disk
// changes here). Returns how many proposals were staged.
static int stageJobActions(JobContext& ctx, const std::wstring& script,
                           const std::vector<PlanAction>& actions) {
    if (ctx.mode == runmode::DRY_RUN) return 0;
    std::vector<PlanAction> suppressed;
    std::wstring err;
    if (!stagePlanActions(*ctx.db, script, actions, &suppressed, &err)) {
        ctx.log->error(L"[PLAN] Could not stage the plan: " + err);
        return 0;
    }
    ctx.log->info(L"[PLAN] Staged " + std::to_wstring(actions.size() - suppressed.size()) +
                  L" action(s) in " + script + L"; nothing has been changed on disk yet.");
    if (!suppressed.empty())
        ctx.log->info(L"[PLAN] " + std::to_wstring(suppressed.size()) +
                      L" proposed change(s) were skipped because you excluded them.");
    return static_cast<int>(actions.size() - suppressed.size());
}

// "Review before applying" (File > Settings > Job limits) switched off: the job
// releases the plan it just staged, which is how an apply run behaved before 0.8.
// Only an apply run gets here - a dry run still writes nothing - and a staged
// delete is still refused, because a delete has to be confirmed on the Apply
// Decisions tab.
void releasePlanWithoutReview(JobContext& ctx, const std::wstring& script) {
    if (ctx.mode != runmode::APPLY || ctx.cfg.reviewPlannedChanges) return;
    ctx.log->info(L"[PLAN] Review before applying is switched off: releasing what " +
                  script + L" just staged.");
    applyStagedPlan(ctx, script);   // the release outcome becomes the job's summary
}

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------
// Depth-first walk invoking onFile(fullPath); onFile returns false to abort.
void walkFiles(const std::wstring& root, const std::function<bool(const std::wstring&)>& onFile) {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::recursive_directory_iterator it(
        fs::path(root), fs::directory_options::skip_permission_denied, ec);
    if (ec) return;
    const fs::recursive_directory_iterator end;
    for (; it != end; it.increment(ec)) {
        if (ec) break;
        std::error_code isEc;
        if (it->is_regular_file(isEc) && !isEc) {
            if (!onFile(it->path().wstring())) return;
        }
    }
}

// How many files one of the two crawls is about to walk. A crawl discovers its work
// as it goes, so without this pass it has no total and the progress bar can only
// count up; with it, the bar knows how far along the crawl is. Enumeration only -
// no stat, no probe, no database - so it costs one extra directory pass and
// nothing else. `cfg` non-null counts only what the scan would look at (its per-file
// test is the media extension); `cfg` null counts every file, which is what the
// cleanup crawl judges. Cancellation is honored: a Cancel pressed during the count
// pass stops the job rather than making it wait for the count to finish.
long long countCrawlTargets(const JobContext& ctx, const std::wstring& root,
                            const Config* cfg, bool* cancelledOut) {
    long long n = 0;
    walkFiles(root, [&](const std::wstring& fullPath) -> bool {
        if (ctx.cancel && ctx.cancel->load()) {
            *cancelledOut = true;
            return false;
        }
        if (!cfg || cfg->isKnownMediaExtension(extLowerOf(fullPath))) {
            ++n;
            // The count is a crawl of its own and can take a while on a network
            // share, so it says so: no total to divide by yet, but the label names
            // what it is doing and the count keeps the bar's stripes moving.
            if (n % 200 == 0)
                ctx.report(n, 0, L"Counting files under " + root);
        }
        return true;
    });
    return n;
}

double calculateQualityScore(const ProbeResult& meta, const Config& cfg) {
    double score = 0.0;
    score += meta.height * cfg.scoreWeightHeight;
    score += (static_cast<double>(meta.bitrate) / 1000000.0) * cfg.scoreWeightBitrateMbps;
    for (const auto& lang : meta.audio)
        if (cfg.preferredLanguages.count(lang)) { score += cfg.scoreBonusPreferredAudio; break; }
    for (const auto& lang : meta.subs)
        if (cfg.preferredLanguages.count(lang)) { score += cfg.scoreBonusPreferredSubs; break; }
    return std::round(score * 100.0) / 100.0;
}

std::wstring reviewContextJson(const std::wstring& key, const std::wstring& valueJson) {
    json root = json::object();
    try {
        root[utf8FromWide(key)] = json::parse(utf8FromWide(valueJson));
    } catch (const json::exception&) {
        root[utf8FromWide(key)] = utf8FromWide(valueJson);
    }
    return wideFromUtf8(root.dump());
}

static std::wstring wstr(double v) {
    std::wstring s = std::to_wstring(v);
    // Trim trailing zeros for readability.
    if (s.find(L'.') != std::wstring::npos) {
        while (!s.empty() && s.back() == L'0') s.pop_back();
        if (!s.empty() && s.back() == L'.') s.pop_back();
    }
    return s;
}

std::wstring probeContextJson(const ProbeResult& meta) {
    json j;
    j["height"] = meta.height;
    j["bitrate"] = meta.bitrate;
    j["duration"] = meta.duration;
    j["video_codec"] = utf8FromWide(meta.videoCodec);
    j["audio"] = json::array();
    for (const auto& a : meta.audio) j["audio"].push_back(utf8FromWide(a));
    j["subs"] = json::array();
    for (const auto& s : meta.subs) j["subs"].push_back(utf8FromWide(s));
    return wideFromUtf8(j.dump());
}

// ---------------------------------------------------------------------------
// Scan inventory (scan_inventory.py)
// ---------------------------------------------------------------------------

// True when the stored parse is unusable, so re-parsing under a stronger
// pipeline (an LLM that has just been switched on) is worth the time.
// Maps the "advanced" config switches onto the parser-side options.
static SeriesNameOptions seriesOptions(const Config& cfg) {
    SeriesNameOptions o;
    o.splitTitles = cfg.matchSplitTitles;
    o.folderLookup = cfg.matchFolderSeries;
    o.folderLevels = std::max(0, std::min(5, cfg.matchFolderLevels));
    o.rawTitleFirst = cfg.matchRawTitleFirst;
    return o;
}

// The name a row would be looked up by: the official name once metadata has
// been applied, otherwise what the file name says.
static std::wstring rowLookupTitle(const MediaFile& f) {
    return f.officialName.empty() ? f.parsedTitle : f.officialName;
}

static bool parseIsStale(const MediaFile& f) {
    return f.mediaType == L"UNKNOWN" || f.parseSource == L"NONE" ||
           f.parseConfidence < 0.5;
}

// How much of the identity of a file a parse recovered, most important first:
// a known type, an episode number, no review flag, a year.
static std::tuple<int, int, int, int> parseRank(const std::wstring& mediaType,
                                                bool hasSeasonEpisode,
                                                bool needsReview, bool hasYear) {
    return { mediaType != L"UNKNOWN" ? 1 : 0, hasSeasonEpisode ? 1 : 0,
             needsReview ? 0 : 1, hasYear ? 1 : 0 };
}

// Names are re-parsed on every scan, but a re-parse must never lose what is
// already known: with the LLM fallback switched back off, the rules alone
// cannot reproduce 620 rows the fallback resolved (measured on the real
// library), and dropping them would send files that used to organize back to
// the review queue. So the better parse of the two wins.
bool adoptReparse(const ParsedName& parsed, const MediaFile& row) {
    return parseRank(parsed.mediaType, parsed.season && parsed.episode,
                     parsed.needsReview, parsed.year.has_value()) >=
           parseRank(row.mediaType, row.season && row.episode,
                     row.status == status::NEEDS_REVIEW, row.year.has_value());
}

// Only rows that have not been through a plan/apply cycle may be re-parsed:
// re-parsing a PLANNED/MOVED/QUARANTINED row would push it back into the queue.
static bool reparseCandidate(const MediaFile& f) {
    return f.status == status::SCANNED || f.status == status::PARSED ||
           f.status == status::NEEDS_REVIEW;
}

// True when a row carries the 0.5 probe detail (codec profile/level, HDR and
// the per-track language lists) that the Plex comparison needs. Rows written by
// an older scan do not, and the scan re-probes those once - the alternative is
// asking anyone to run --refresh over 9,000 files by hand. The scan always
// writes a video_profile ("-" when ffprobe reports none), so an empty one means
// "never deep-probed" rather than "this file has no profile".
static bool hasProbeDetail(const MediaFile& f) {
    return !f.videoProfile.empty();
}

// Re-run only the name-parsing stage for a row that already has probe data.
// Turning on the LLM fallback must not force a full ffprobe re-scan.
static bool reparseExisting(Database& db, Logger& log, const Config& cfg,
                            LlmClient* llm, const MediaFile& f) {
    const ParsedName parsed = parseFilename(db, llm, f.filePath, cfg);
    if (!adoptReparse(parsed, f))
        return false; // the row already knows more than the rules do now
    if (parsed.mediaType == f.mediaType && parsed.title == f.parsedTitle &&
        parsed.season == f.season && parsed.episode == f.episode &&
        parsed.year == f.year && !parseIsStale(f))
        return false; // nothing learned - keep the row as it was

    const std::wstring statusStr =
        parsed.needsReview ? std::wstring(status::NEEDS_REVIEW)
                           : std::wstring(status::PARSED);
    const std::wstring reason =
        parsed.needsReview
            ? (parsed.source == L"NONE" ? L"Unparseable filename"
                                        : L"Low-confidence parse")
            : std::wstring();
    std::vector<std::pair<std::string, SqlValue>> fields = {
        { "media_type",       SqlValue::fromStr(parsed.mediaType) },
        { "parsed_title",     SqlValue::fromStr(parsed.title) },
        { "season",           SqlValue::fromOptInt(parsed.season) },
        { "episode",          SqlValue::fromOptInt(parsed.episode) },
        { "year",             SqlValue::fromOptInt(parsed.year) },
        { "parse_source",     SqlValue::fromStr(parsed.source) },
        { "parse_confidence", SqlValue::of(parsed.confidence) },
        { "status",           SqlValue::of(statusStr) },
        { "review_reason",    SqlValue::fromStr(reason) },
    };
    if (!parsed.needsReview)
        fields.emplace_back("target_path", SqlValue::null()); // drop review context
    db.updateFile(f.id, fields);

    log.info(L"[SCAN] RE-PARSED: " + f.filePath + L" (type=" + parsed.mediaType +
             L", title='" + parsed.title + L"'" +
             (parsed.season ? L", S" + std::to_wstring(*parsed.season) : L"") +
             (parsed.episode ? L"E" + std::to_wstring(*parsed.episode) : L"") +
             L", source=" + (parsed.source.empty() ? L"NONE" : parsed.source) + L")");
    return true;
}

JobOutcome jobScanInventory(JobContext& ctx, bool refreshAll) {
    const Config& cfg = ctx.cfg;
    Database& db = *ctx.db;
    Logger& log = *ctx.log;

    if (!ffprobeAvailable()) {
        log.error(L"ffprobe was not found on the PATH. Install FFmpeg "
                  L"(winget install Gyan.FFmpeg), restart, and retry.");
        return { false, L"ffprobe not found on PATH" };
    }
    std::unique_ptr<LlmClient> llm;
    if (cfg.useLlmFallback) {
        llm = std::make_unique<LlmClient>(cfg);
        if (!llm->available())
            log.warning(L"LLM fallback is enabled but not reachable: " + llm->lastError() +
                        L" - ambiguous filenames go straight to the review queue.");
    }

    ctx.plan.columns = { L"path", L"media_type", L"status", L"title" };
    int scanned = 0, skipped = 0, reparsed = 0, backfilled = 0;

    // Both lists are crawled the same way; the only difference is the
    // provenance written with the row (media_files.source_kind), which the Plex
    // comparison uses to tell the curated library from the uncurated piles.
    std::vector<std::pair<std::wstring, std::wstring>> roots;
    for (const auto& root : cfg.sourceDrives) roots.push_back({ root, L"source" });
    for (const auto& root : cfg.plexDrives)   roots.push_back({ root, L"plex" });

    // The progress counts run across all the roots: `crawlDone` is the number of
    // media files looked at so far and `crawlTotal` the number that will be, both
    // established by the counting pass below.
    long long crawlDone = 0, crawlTotal = 0;

    for (const auto& [rootDir, rootKind] : roots) {
        const bool isPlexRoot = rootKind == L"plex" && cfg.plexMarkCurated;
        if (!isDirectory(rootDir)) {
            log.warning(L"[SCAN] Path not found, skipping: " + rootDir);
            continue;
        }
        bool countCancelled = false;
        const long long rootTotal = countCrawlTargets(ctx, rootDir, &cfg, &countCancelled);
        if (countCancelled)
            return { false, L"Scan cancelled while counting files under " + rootDir };
        crawlTotal += rootTotal;
        // The count is in, so the bar switches from stripes to a real percentage
        // here rather than at the first file that happens to be probed.
        ctx.report(crawlDone, crawlTotal, L"Scanning " + rootDir);
        log.info(L"[SCAN] Crawling " + rootDir + L" (" + std::to_wstring(rootTotal) +
                 L" media file(s)" + (isPlexRoot ? L", Plex library" : L"") + L") ...");
        long long visitedHere = 0;
        walkFiles(rootDir, [&](const std::wstring& fullPath) -> bool {
            if (ctx.cancelRequested()) return false;
            const std::wstring filename = baseNameOf(fullPath);
            const std::wstring ext = extLowerOf(fullPath);
            if (!cfg.isKnownMediaExtension(ext)) return true;
            // Every file with a known media extension is one of the counted ones,
            // whether it is then probed, re-parsed or skipped as unchanged.
            ++visitedHere;
            ++crawlDone;
            if (visitedHere % 10 == 0 || visitedHere == rootTotal)
                ctx.report(crawlDone, crawlTotal, L"Scanning " + rootDir);

            auto existingRows = db.getFiles("file_path = ?", { SqlValue::of(fullPath) });
            const MediaFile* existing = existingRows.empty() ? nullptr : &existingRows[0];

            const auto sizeOpt = fileSizeOf(fullPath);
            const auto mtimeOpt = fileMtimeOf(fullPath);
            if (!sizeOpt || !mtimeOpt) {
                log.warning(L"[SCAN] Cannot stat " + fullPath);
                return true;
            }
            const long long size = *sizeOpt;
            const double mtime = *mtimeOpt;

            // Unrecognized media-like extensions: UNKNOWN + quarantine flag, no probe.
            if (cfg.unrecognizedMediaExtensions.count(ext)) {
                if (existing && !refreshAll) { ++skipped; return true; }
                long long id = 0;
                if (existing) {
                    db.updateFile(existing->id, {
                        { "file_size", SqlValue::of(size) },
                        { "file_mtime", SqlValue::of(mtime) } });
                    id = existing->id;
                } else {
                    ScanRecord rec;
                    rec.driveRoot = rootDir;
                    rec.filePath = fullPath;
                    rec.fileSize = size;
                    rec.fileMtime = mtime;
                    rec.mediaType = L"UNKNOWN";
                    rec.status = status::SCANNED;
                    rec.quarantineReason = L"Not a recognized file format";
                    rec.sourceKind = isPlexRoot ? L"plex" : L"source";
                    id = db.upsertScannedFile(rec);
                }
                log.info(L"[SCAN] Unrecognized format: " + fullPath);
                ctx.plan.rows.push_back({ fullPath, L"UNKNOWN", status::SCANNED, L"" });
                ++scanned;
                static_cast<void>(id);
                return true;
            }

            const bool detailMissing =
                cfg.plexBackfillProbe && existing && !hasProbeDetail(*existing);
            if (existing && !refreshAll && !detailMissing && existing->fileSize == size &&
                std::fabs((existing->fileMtime ? existing->fileMtime : 0.0) - mtime) < 1.0) {
                // Unchanged file: no ffprobe/hash pass, but the name is
                // re-parsed every scan. It is pure string work, and it is how
                // parser improvements (and the LLM fallback) reach an existing
                // inventory without --refresh. Rows that already went through
                // a plan/apply cycle keep their recorded state.
                if (reparseCandidate(*existing) &&
                    reparseExisting(db, log, cfg, llm.get(), *existing))
                    ++reparsed;
                else
                    ++skipped;
                return true;
            }

            const ProbeResult meta = ffprobeInspect(fullPath, cfg);
            const double score = calculateQualityScore(meta, cfg);
            if (detailMissing) ++backfilled;

            std::wstring qhash;
            if (meta.ok && size >= cfg.minValidFileSize &&
                (!isPlexRoot || cfg.plexHashFiles)) {
                qhash = wideFromUtf8(quickHash(fullPath));
                if (qhash.empty())
                    log.warning(L"[SCAN] Could not hash " + fullPath);
            }

            const ParsedName parsed = parseFilename(db, llm.get(), fullPath, cfg);

            std::wstring statusStr = status::SCANNED;
            std::wstring quarantineReason;
            if (!meta.ok) {
                quarantineReason = meta.error.find(L"ffprobe") != std::wstring::npos
                                       ? L"ffprobe error" : L"File Corrupt";
            } else if (size < cfg.minValidFileSize) {
                quarantineReason = L"File Corrupt";
            } else if (parsed.needsReview) {
                statusStr = status::NEEDS_REVIEW;
            } else {
                statusStr = status::PARSED;
            }

            ScanRecord rec;
            rec.driveRoot = rootDir;
            rec.filePath = fullPath;
            rec.fileSize = size;
            rec.fileMtime = mtime;
            rec.mediaType = parsed.mediaType;
            rec.parsedTitle = parsed.title;
            rec.season = parsed.season;
            rec.episode = parsed.episode;
            rec.year = parsed.year;
            rec.videoHeight = meta.height;
            rec.bitrate = meta.bitrate;
            rec.duration = meta.duration;
            rec.videoCodec = meta.videoCodec;
            rec.audioLangs = joinWith(meta.audio, L",");
            rec.subLangs = joinWith(meta.subs, L",");
            rec.qualityScore = score;
            rec.quickHash = qhash;
            rec.parseSource = parsed.source;
            rec.parseConfidence = parsed.confidence;
            rec.status = statusStr;
            rec.quarantineReason = quarantineReason;
            rec.sourceKind = isPlexRoot ? L"plex" : L"source";
            // Deep probe detail for the Plex comparison. A probe that reports
            // no profile still stores "-", so an empty video_profile always
            // means "never deep-probed" and the row is picked up once by the
            // backfill rather than on every scan.
            rec.videoProfile = meta.videoProfile.empty() ? L"-" : meta.videoProfile;
            rec.videoLevel = meta.videoLevel;
            rec.videoHdr = meta.hdr;
            rec.audioTracks = serializeAudioTracks(meta.audioTracks);
            rec.subTracks = serializeSubTracks(meta.subTracks);
            rec.videoPixFmt = meta.pixFmt;
            const long long fileId = db.upsertScannedFile(rec);

            if (statusStr == status::NEEDS_REVIEW) {
                std::wstring reason = parsed.source == L"NONE"
                                          ? L"Unparseable filename"
                                          : L"Low-confidence parse";
                std::vector<std::pair<std::string, SqlValue>> fields = {
                    { "status", SqlValue::of(std::wstring(status::NEEDS_REVIEW)) },
                    { "review_reason", SqlValue::of(reason) },
                    { "target_path", SqlValue::of(reviewContextJson(L"ffprobe", probeContextJson(meta))) },
                };
                db.updateFile(fileId, fields);
            }

            const std::wstring tag = statusStr == status::PARSED ? L"OK" : statusStr;
            log.info(L"[SCAN] " + tag + L": " + fullPath +
                     L" (type=" + parsed.mediaType +
                     L", title=" + (parsed.title.empty() ? L"None" : L"'" + parsed.title + L"'") +
                     L", S" + (parsed.season ? std::to_wstring(*parsed.season) : L"") +
                     L"E" + (parsed.episode ? std::to_wstring(*parsed.episode) : L"") +
                     L", source=" + parsed.source + L")");
            ctx.plan.rows.push_back({ fullPath, parsed.mediaType, statusStr, parsed.title });
            ++scanned;
            return true;
        });
        if (ctx.cancelRequested())
            return { false, L"Scan cancelled after " + std::to_wstring(scanned) + L" files" };
    }

    for (const auto& [key, count] : db.summaryByTypeAndStatus())
        ctx.stats.emplace_back(key, count);
    const long long total = db.countFiles();
    ctx.summary = L"Scan complete: " + std::to_wstring(scanned) + L" processed, " +
                  std::to_wstring(reparsed) + L" re-parsed, " +
                  std::to_wstring(skipped) + L" skipped (unchanged), " +
                  std::to_wstring(total) + L" total in inventory.";
    log.info(ctx.summary);
    for (const auto& [key, count] : ctx.stats)
        log.info(L"  " + key + L": " + std::to_wstring(count));
    return { true, ctx.summary };
}

// ---------------------------------------------------------------------------
// Cleanup junk (cleanup_unnecessary.py)
// ---------------------------------------------------------------------------
std::wstring classifyJunk(const std::wstring& filename, long long size, const Config& cfg) {
    const std::wstring lower = toLowerAscii(filename);
    const std::wstring ext = extLowerOf(lower);
    const std::wstring stem = lower.substr(0, lower.size() - ext.size());

    if (cfg.junkExtensions.count(ext))
        return L"temp/partial/backup extension (" + ext + L")";
    if (cfg.junkFilenames.count(lower))
        return L"OS/application junk file";
    for (const auto& pattern : cfg.junkNamePatterns)
        if (wordContains(stem, toLowerAscii(pattern)))
            return L"junk name pattern ('" + pattern + L"')";
    if (cfg.isKnownMediaExtension(ext) && size < cfg.minValidFileSize)
        return L"media file smaller than " + std::to_wstring(cfg.minValidFileSize) + L" bytes";
    return L"";
}

JobOutcome jobCleanupJunk(JobContext& ctx) {
    const Config& cfg = ctx.cfg;
    Database& db = *ctx.db;
    Logger& log = *ctx.log;

    // The same seven columns the Quarantine tab draws, and for the same reason:
    // this job's actions land in the same review list, so a tab that showed one
    // table's headers before the run and another's after it was the same
    // complaint (0.19). See core/ReportColumns.h.
    ctx.plan.columns = quarantinedFileColumns();
    struct JunkHit {
        std::wstring path;
        std::wstring mediaType;
        std::wstring qReason;
        std::wstring finding;   // which junk rule fired, in words
        long long fileId = 0;
    };
    std::vector<JunkHit> hits;

    long long crawlDone = 0, crawlTotal = 0;
    for (const auto& rootDir : cfg.sourceDrives) {
        if (!isDirectory(rootDir)) {
            log.warning(L"[CLEAN] Path not found, skipping: " + rootDir);
            continue;
        }
        bool countCancelled = false;
        const long long rootTotal = countCrawlTargets(ctx, rootDir, nullptr, &countCancelled);
        if (countCancelled)
            return { false, L"Cleanup cancelled while counting files under " + rootDir };
        crawlTotal += rootTotal;
        ctx.report(crawlDone, crawlTotal, L"Checking " + rootDir);
        log.info(L"[CLEAN] Scanning " + rootDir + L" (" + std::to_wstring(rootTotal) +
                 L" file(s)) ...");
        long long visitedHere = 0;
        walkFiles(rootDir, [&](const std::wstring& fullPath) -> bool {
            if (ctx.cancelRequested()) return false;
            ++visitedHere;
            ++crawlDone;
            if (visitedHere % 25 == 0 || visitedHere == rootTotal)
                ctx.report(crawlDone, crawlTotal, L"Checking " + rootDir);
            const std::wstring filename = baseNameOf(fullPath);
            const auto sizeOpt = fileSizeOf(fullPath);
            if (!sizeOpt) {
                log.warning(L"[CLEAN] Cannot stat " + fullPath);
                return true;
            }
            const std::wstring rule = classifyJunk(filename, *sizeOpt, cfg);
            if (rule.empty()) return true;
            // One query for the inventory row, which carries everything the table
            // and the staged action need. It may find nothing: a file that has
            // never been scanned is still junk, it just has no id or type.
            const auto rows = db.getFiles("file_path = ?", { SqlValue::of(fullPath) });
            const std::wstring mediaType =
                !rows.empty() && (rows[0].mediaType == L"MOVIE" || rows[0].mediaType == L"TV")
                    ? rows[0].mediaType
                    : L"UNKNOWN";
            // Prefer a quarantine reason the scan already assigned.
            std::wstring qReason = L"Unnecessary file";
            if (!rows.empty() && cfg.isQuarantineReason(rows[0].quarantineReason))
                qReason = rows[0].quarantineReason;
            const std::wstring finding = L"Junk file: " + rule;
            ctx.plan.rows.push_back({
                rows.empty() ? L"" : std::to_wstring(rows[0].id),
                fullPath, std::to_wstring(*sizeOpt), mediaType, L"quarantine", finding,
                joinPath(cfg.quarantineDir, quarantineDirFor(mediaType, qReason)) });
            hits.push_back({ fullPath, mediaType, qReason, finding,
                             rows.empty() ? 0 : rows[0].id });
            log.info(L"[CLEAN] Junk: " + fullPath + L" (" + rule + L")");
            return true;
        });
        if (ctx.cancelRequested()) return { false, L"Cleanup cancelled" };
    }

    if (ctx.plan.rows.empty()) {
        ctx.summary = L"No junk files found.";
        log.info(ctx.summary);
        return { true, ctx.summary };
    }

    const auto [csvPath, jsonPath] = writePlan(cfg, L"cleanup_unnecessary", L"junk", ctx.plan);
    log.info(L"Plan written: " + csvPath);
    log.info(L"              " + jsonPath);

    if (ctx.mode == runmode::APPLY) {
        std::vector<PlanAction> staged;
        long long hitNo = 0;
        // Phase start, so the crawl's finished count is replaced by this phase's
        // counts instead of leaving the bar at 100% while the plan is being staged.
        ctx.report(0, static_cast<long long>(hits.size()), L"Staging junk actions");
        for (const auto& hit : hits) {
            ++hitNo;
            ctx.report(hitNo, static_cast<long long>(hits.size()), L"Staging junk actions");
            PlanAction a;
            a.action = planaction::QUARANTINE;
            a.sourcePath = hit.path;
            a.fileId = hit.fileId;
            a.bytes = fileSizeOf(hit.path).value_or(0);
            a.reason = hit.qReason;
            a.groupKey = hit.mediaType;
            a.mediaType = hit.mediaType;
            a.finding = hit.finding;
            staged.push_back(std::move(a));
        }
        const int kept = stageJobActions(ctx, L"cleanup_unnecessary", staged);
        ctx.summary = L"Planned: " + std::to_wstring(kept) +
                      L" junk file(s) staged for review - nothing has been moved yet."
                      L" Excluded changes were not staged.";
        releasePlanWithoutReview(ctx, L"cleanup_unnecessary");
    } else {
        ctx.summary = L"DRY RUN: " + std::to_wstring(hits.size()) +
                      L" junk file(s) found, nothing was moved.";
    }
    log.info(ctx.summary);
    return { true, ctx.summary };
}

// ---------------------------------------------------------------------------
// Duplicates (find_duplicates.py)
// ---------------------------------------------------------------------------
std::string plexRowFilter(const Config& cfg) {
    if (cfg.plexAllowJobs) return {};
    // Rows written before the column existed are ordinary source rows, so NULL
    // has to pass the filter.
    return " AND (source_kind IS NULL OR source_kind <> 'plex')";
}

bool dupRankLess(const MediaFile& a, const MediaFile& b) {
    if (a.qualityScore != b.qualityScore) return a.qualityScore > b.qualityScore;
    if (a.fileSize != b.fileSize) return a.fileSize > b.fileSize;
    return a.filePath < b.filePath;
}

std::vector<DupGroup> buildDuplicateGroups(const std::vector<MediaFile>& rows,
                                          const Config& cfg) {
    std::vector<DupGroup> groups;
    std::set<std::wstring> seenPaths;

    auto rankGroup = [](DupGroup& g) {
        std::sort(g.files.begin(), g.files.end(), dupRankLess);
    };

    // Pass 1: identical content (size + quick hash).
    std::map<std::pair<long long, std::wstring>, std::vector<const MediaFile*>> byHash;
    for (const auto& r : rows)
        if (!r.quickHash.empty() && r.fileSize)
            byHash[{ r.fileSize, r.quickHash }].push_back(&r);
    for (auto& [key, files] : byHash) {
        if (files.size() < 2) continue;
        DupGroup g;
        g.kind = L"HASH";
        std::wstring hash = key.second;
        g.key = L"size=" + std::to_wstring(key.first) + L" hash=" +
                hash.substr(0, std::min<size_t>(16, hash.size())) + L"...";
        for (const auto* f : files) { g.files.push_back(*f); seenPaths.insert(f->filePath); }
        rankGroup(g);
        groups.push_back(std::move(g));
    }

    // Pass 2: same episode / same movie (skip files already grouped by hash).
    std::map<std::wstring, std::pair<std::wstring, std::vector<const MediaFile*>>> byName;
    for (const auto& r : rows) {
        if (seenPaths.count(r.filePath)) continue;
        std::wstring title = rowLookupTitle(r);
        if (title.empty()) continue;
        if (r.mediaType == L"TV" && r.season && r.episode) {
            // Group on the series, not the file title: "Futurama - The Series
            // Has Landed" and "Futurama S02E10" are the same episode, and with
            // the raw title they never met (0 TV groups before, 265 after -
            // docs/engineEvaluation.md).
            if (cfg.dupesUseSeriesName) {
                const auto cands = seriesNameCandidates(r.filePath, title, seriesOptions(cfg));
                if (!cands.empty()) title = cands.front();
            }
            const std::wstring key = L"TV|" + title + L"|" + std::to_wstring(*r.season) +
                                     L"|" + std::to_wstring(*r.episode);
            byName[key].first = L"TV";
            byName[key].second.push_back(&r);
        } else if (r.mediaType == L"MOVIE" && r.year) {
            const std::wstring key = L"MOVIE|" + title + L"|" + std::to_wstring(*r.year);
            byName[key].first = L"MOVIE";
            byName[key].second.push_back(&r);
        }
    }
    for (auto& [key, pairVal] : byName) {
        if (pairVal.second.size() < 2) continue;
        DupGroup g;
        g.kind = pairVal.first;
        // Human key: strip the leading kind token.
        const size_t firstSep = key.find(L'|');
        const size_t secondSep = key.find(L'|', firstSep + 1);
        g.key = key.substr(firstSep + 1, secondSep - firstSep - 1);
        if (secondSep != std::wstring::npos) {
            std::wstring tail = key.substr(secondSep + 1);
            if (pairVal.first == L"TV") {
                const size_t comma = tail.find(L'|');
                g.key += L" / S" + tail.substr(0, comma) + L"E" + tail.substr(comma + 1);
            } else {
                g.key += L" / " + tail;
            }
        }
        for (const auto* f : pairVal.second) g.files.push_back(*f);
        rankGroup(g);
        groups.push_back(std::move(g));
    }
    return groups;
}

JobOutcome jobFindDuplicates(JobContext& ctx) {
    const Config& cfg = ctx.cfg;
    Database& db = *ctx.db;
    Logger& log = *ctx.log;

    auto rows = db.getFiles("status IN (?, ?) AND media_type != ?" + plexRowFilter(cfg),
                            { SqlValue::of(std::wstring(status::PARSED)),
                              SqlValue::of(std::wstring(status::PLANNED)),
                              SqlValue::of(std::wstring(L"UNKNOWN")) });
    std::vector<MediaFile> onDisk;
    for (size_t i = 0; i < rows.size(); ++i) {
        if ((i + 1) % 50 == 0 || i + 1 == rows.size())
            ctx.report(static_cast<long long>(i) + 1, static_cast<long long>(rows.size()),
                       L"Checking files on disk");
        if (pathExists(rows[i].filePath)) onDisk.push_back(rows[i]);
    }
    log.info(L"Considering " + std::to_wstring(onDisk.size()) + L" files on disk.");

    auto groups = buildDuplicateGroups(onDisk, cfg);

    ctx.plan.columns = { L"group", L"key", L"keep", L"keep_score", L"quarantine",
                         L"quarantine_count", L"media_type" };
    int keepCount = 0, quarantineCount = 0;
    long long groupNo = 0;
    // Phase start: the on-disk check ended on its own "N of N", and this phase
    // counts groups, so the bar needs a fresh count rather than a stale 100%.
    ctx.report(0, static_cast<long long>(groups.size()), L"Ranking duplicate groups");
    for (auto& g : groups) {
        ++groupNo;
        ctx.report(groupNo, static_cast<long long>(groups.size()),
                   L"Ranking duplicate groups");
        std::sort(g.files.begin(), g.files.end(), dupRankLess);
        const MediaFile& keeper = g.files[0];
        ++keepCount;
        quarantineCount += static_cast<int>(g.files.size()) - 1;
        std::vector<std::wstring> losers;
        for (size_t i = 1; i < g.files.size(); ++i)
            losers.push_back(g.files[i].filePath);
        ctx.plan.rows.push_back({ g.kind, g.key, keeper.filePath,
                                  wstr(keeper.qualityScore), joinWith(losers, L" | "),
                                  std::to_wstring(g.files.size() - 1), keeper.mediaType });
        log.info(L"[PLAN] " + g.kind + L" group '" + g.key + L"': keep " +
                 keeper.filePath + L" (score " + wstr(keeper.qualityScore) +
                 L"), quarantine " + std::to_wstring(g.files.size() - 1));
    }

    if (!ctx.plan.rows.empty()) {
        const auto [csvPath, jsonPath] = writePlan(cfg, L"find_duplicates", L"duplicates", ctx.plan);
        log.info(L"Plan written: " + csvPath);
        log.info(L"              " + jsonPath);
    } else {
        log.info(L"No duplicates found.");
    }

    if (ctx.mode == runmode::APPLY) {
        std::vector<PlanAction> staged;
        for (const auto& g : groups) {
            auto sorted = g.files;
            std::sort(sorted.begin(), sorted.end(), dupRankLess);
            for (size_t i = 1; i < sorted.size(); ++i) {
                const MediaFile& loser = sorted[i];
                PlanAction a;
                a.action = planaction::QUARANTINE;
                a.sourcePath = loser.filePath;
                a.fileId = loser.id;
                a.bytes = loser.fileSize;
                a.reason = L"Duplicate";
                a.groupKey = g.kind + L" " + g.key;
                a.fieldsJson = planFieldsJson({
                    { "quarantine_reason", SqlValue::of(std::wstring(L"Duplicate")) } });
                staged.push_back(std::move(a));
            }
        }
        const int kept = stageJobActions(ctx, L"find_duplicates", staged);
        ctx.summary = L"Planned: " + std::to_wstring(kept) +
                      L" duplicate copy(ies) staged for review - nothing has been moved"
                      L" yet. Excluded copies were not staged.";
        releasePlanWithoutReview(ctx, L"find_duplicates");
    } else {
        ctx.summary = L"DRY RUN: " + std::to_wstring(quarantineCount) +
                      L" duplicate copy(ies) would be quarantined.";
    }
    log.info(ctx.summary);
    return { true, ctx.summary };
}

// ---------------------------------------------------------------------------
// Organize TV (organize_tv.py)
// ---------------------------------------------------------------------------
// Which review rows the tv job may take another look at. `No TVDB API key` is
// always resolvable - the key may have appeared since. The two metadata
// failures are only retried when `tv_retry_unmatched` is on: without that a row
// is looked up exactly once per library, so a parser improvement never reaches
// the rows already parked in review.
std::pair<std::string, std::vector<SqlValue>> tvRowSelection(bool retryUnmatched) {
    std::vector<std::wstring> reasons{ L"No TVDB API key" };
    if (retryUnmatched) {
        reasons.push_back(L"No metadata match");
        reasons.push_back(L"Ambiguous metadata match");
    }
    std::string where =
        "media_type = ? AND (status IN (?, ?) OR (status = ? AND review_reason IN (";
    std::vector<SqlValue> args{ SqlValue::of(std::wstring(L"TV")),
                                SqlValue::of(std::wstring(status::PARSED)),
                                SqlValue::of(std::wstring(status::PLANNED)),
                                SqlValue::of(std::wstring(status::NEEDS_REVIEW)) };
    for (size_t i = 0; i < reasons.size(); ++i) {
        where += (i ? ", ?" : "?");
        args.push_back(SqlValue::of(reasons[i]));
    }
    where += ")))";   // closes IN (, the review-reason group, and the status group
    return { where, args };
}

JobOutcome jobOrganizeTv(JobContext& ctx) {
    const Config& cfg = ctx.cfg;
    Database& db = *ctx.db;
    Logger& log = *ctx.log;
    const std::wstring script = L"organize_tv";

    const auto selection = tvRowSelection(cfg.tvRetryUnmatched);
    auto rows = db.getFiles(selection.first + plexRowFilter(cfg), selection.second);
    std::vector<MediaFile> onDisk;
    long long multiEpisodeRows = 0;
    for (const auto& r : rows) {
        // A file whose own name spells two episodes is not one episode. Filing
        // it renames it after the first episode ("Show S01E29 - Title.mkv") and
        // the second one disappears inside a file that now claims to be the
        // first. Those files belong to the Split Files tab
        // (core/SplitFiles.h), which works out where one episode ends and the
        // next begins and makes one file per episode out of them.
        if (cfg.splitRecognizeMulti && isMultiEpisodeName(r.filePath)) {
            ++multiEpisodeRows;
            continue;
        }
        if (pathExists(r.filePath)) onDisk.push_back(r);
    }
    if (multiEpisodeRows) {
        log.info(L"Leaving " + std::to_wstring(multiEpisodeRows) +
                 L" multi-episode file(s) to the Split Files tab.");
        ctx.stats.push_back({ L"multi-episode files left to split", multiEpisodeRows });
    }
    log.info(L"Considering " + std::to_wstring(onDisk.size()) + L" TV files on disk.");
    if (onDisk.empty()) {
        if (!multiEpisodeRows) return { true, L"Nothing to do." };
        return { true, L"Nothing to file: " + std::to_wstring(multiEpisodeRows) +
                        L" TV row(s) are multi-episode files, left for the Split Files tab." };
    }

    // TheTVDB availability.
    if (cfg.tvdbApiKey.empty() || cfg.tvdbApiKey == L"YOUR_THETVDB_V4_API_KEY_HERE") {
        log.warning(L"TVDB_API_KEY is not set. All TV files are being placed in the review queue.");
        for (const auto& r : onDisk) {
            json c = { { "parsed_title", utf8FromWide(r.parsedTitle) } };
            db.updateFile(r.id, {
                { "status", SqlValue::of(std::wstring(status::NEEDS_REVIEW)) },
                { "review_reason", SqlValue::of(std::wstring(L"No TVDB API key")) },
                { "target_path", SqlValue::of(wideFromUtf8(c.dump())) } });
        }
        const auto [jsonPath, mdPath, count] = generateReviewQueue(db, cfg);
        log.info(L"Review queue updated (" + std::to_wstring(count) +
                 L"). Set the key and re-run.");
        return { true, L"No TVDB API key - " + std::to_wstring(count) +
                       L" file(s) queued for review." };
    }

    TvdbClient tvdb(cfg, db);
    if (!tvdb.loginOk()) {
        log.error(L"TheTVDB login failed: " + tvdb.lastError());
        return { false, L"TheTVDB login failed: " + tvdb.lastError() };
    }

    // Resolve every unique series. The query list starts with the *derived*
    // series name (title before " - ", then the folder chain), not the raw
    // parsed title: only 38 of the 719 "Show - Episode Title" rows matched
    // TVDB on the raw title (docs/engineEvaluation.md). Rows whose file names
    // differ but that resolve to one show also share a single lookup now.
    struct TvLookup {
        int year = 0;
        std::wstring rawTitle;                 // what the file name says
        std::vector<std::wstring> queries;     // ordered series-name guesses
        std::vector<const MediaFile*> rows;
    };
    constexpr size_t kMaxQueriesPerSeries = 4;
    const SeriesNameOptions sOpts = seriesOptions(cfg);
    std::map<std::pair<std::wstring, int>, TvLookup> lookups;
    for (const auto& r : onDisk) {
        const std::wstring title = rowLookupTitle(r);
        if (title.empty()) continue;
        std::vector<std::wstring> cands = seriesNameCandidates(r.filePath, title, sOpts);
        if (cands.empty()) cands.push_back(title);
        TvLookup& lk = lookups[{ cands.front(), r.year.value_or(0) }];
        if (lk.queries.empty()) {
            lk.year = r.year.value_or(0);
            lk.rawTitle = title;
        }
        for (const auto& c : cands) {
            if (lk.queries.size() >= kMaxQueriesPerSeries) break;
            bool dup = false;
            for (const auto& q : lk.queries)
                if (iequals(q, c)) { dup = true; break; }
            if (!dup) lk.queries.push_back(c);
        }
        lk.rows.push_back(&r);
    }

    // One TVDB lookup per series group. The client already caches per
    // (title, year), so the grouping is what removes the duplicate requests.
    // A name that appears under several years is still queried per year on
    // purpose: a match found for one year is never reused for another
    // ("Ben 10" is not "Ben 10 (2016)").
    std::map<std::pair<std::wstring, int>, std::shared_ptr<TvdbSeriesInfo>> seriesByKey;
    long long lookupNo = 0;
    const long long lookupsTotal = static_cast<long long>(lookups.size());
    for (auto& [key, lk] : lookups) {
        if (ctx.cancelRequested()) return { false, L"TV organize cancelled" };
        ++lookupNo;
        ctx.report(lookupNo, lookupsTotal, L"Looking up series on TVDB");
        TvdbSeriesInfo best;
        std::vector<std::wstring> candidates;
        std::wstring matchedQuery;
        bool matched = false, anyResults = false;
        for (const auto& q : lk.queries) {
            const std::optional<int> year =
                lk.year ? std::optional<int>(lk.year) : std::nullopt;
            TvdbSeriesInfo info = tvdb.lookupSeries(q, year);
            if (info.matched) {
                best = info;
                matched = true;
                matchedQuery = q;
                break;
            }
            if (!info.empty) {
                anyResults = true;
                for (const auto& cand : info.candidates)
                    if (candidates.size() < 5) candidates.push_back(cand);
            }
        }

        if (!matched) {
            json c = { { "parsed_title", utf8FromWide(lk.rawTitle) },
                       { "year", lk.year ? json(lk.year) : json(nullptr) },
                       { "series_candidates", json::array() } };
            for (const auto& q : lk.queries)
                c["series_candidates"].push_back(utf8FromWide(q));
            std::wstring reason;
            if (!anyResults) {
                log.warning(L"[TVDB] No match for '" + lk.queries.front() + L"' (year=" +
                            std::to_wstring(lk.year) + L")");
                reason = L"No metadata match";
            } else {
                log.warning(L"[TVDB] Ambiguous match for '" + lk.queries.front() +
                            L"': candidates");
                reason = L"Ambiguous metadata match";
                c["candidates"] = json::array();
                for (const auto& cand : candidates)
                    c["candidates"].push_back(utf8FromWide(cand));
            }
            const std::wstring ctxJson = wideFromUtf8(c.dump());
            for (const MediaFile* row : lk.rows) {
                db.updateFile(row->id, {
                    { "status", SqlValue::of(std::wstring(status::NEEDS_REVIEW)) },
                    { "review_reason", SqlValue::of(reason) },
                    { "target_path", SqlValue::of(ctxJson) } });
            }
            seriesByKey[key] = nullptr;
            continue;
        }

        seriesByKey[key] = std::make_shared<TvdbSeriesInfo>(best);
        const std::wstring outName = best.engName.empty() ? best.name : best.engName;
        std::wstring derived;
        if (!iequals(matchedQuery, lk.rawTitle))
            derived = L" (series name derived from '" + lk.rawTitle + L"')";
        log.info(L"[TVDB] '" + matchedQuery + L"' -> " + outName + L" (" +
                 (best.year ? std::to_wstring(*best.year) : L"?") +
                 L") tvdb_id=" + std::to_wstring(best.tvdbId) + derived);
    }

    // Group by (tvdb_id, season).
    std::map<std::pair<long long, int>, std::vector<const MediaFile*>> groups;
    std::map<std::pair<long long, int>, std::shared_ptr<TvdbSeriesInfo>> groupInfo;
    for (const auto& r : onDisk) {
        const std::wstring title = rowLookupTitle(r);
        std::vector<std::wstring> cands = seriesNameCandidates(r.filePath, title, sOpts);
        const std::wstring primary = cands.empty() ? title : cands.front();
        auto it = seriesByKey.find({ primary, r.year.value_or(0) });
        if (it == seriesByKey.end() || !it->second || !r.season || !r.episode) continue;
        const auto key = std::make_pair(it->second->tvdbId, *r.season);
        groups[key].push_back(&r);
        groupInfo[key] = it->second;
    }

    ctx.plan.columns = { L"show", L"year", L"season", L"status", L"have",
                         L"expected", L"missing_episodes", L"files" };
    int moves = 0;
    // The second half of the job - naming and placing every file in every matched
    // season - has a size that is known before it starts, so it gets its own count.
    long long planRows = 0, planDone = 0;
    for (const auto& [key, files] : groups)
        planRows += static_cast<long long>(files.size());
    // Say so the moment this phase starts: the pairing phase ended on its own
    // "481 of 481", and a bar left there reads as a finished job while the longest
    // part of the work is only beginning.
    ctx.report(0, planRows, L"Planning TV folders");
    std::vector<PlanAction> staged;
    for (auto& [key, files] : groups) {
        if (ctx.cancelRequested()) return { false, L"TV organize cancelled" };
        const auto& info = groupInfo[key];
        const std::wstring show = info->engName.empty() ? info->name : info->engName;
        const int year = info->year.value_or(0);
        const int season = key.second;
        // Per season as well as per file: deciding a season's directory can walk
        // the tree and check names before any file gets a plan of its own.
        ctx.report(planDone, planRows, L"Planning " + show + L" S" + std::to_wstring(season));
        auto expectedIt = info->seasonCounts.find(season);
        const std::optional<int> expected =
            expectedIt != info->seasonCounts.end() ? std::optional<int>(expectedIt->second)
                                                   : std::nullopt;
        std::set<int> have;
        for (const auto* f : files)
            if (f->episode) have.insert(*f->episode);
        std::vector<int> missing;
        if (expected)
            for (int e = 1; e <= *expected; ++e)
                if (!have.count(e)) missing.push_back(e);
        const bool complete = expected.has_value() && missing.empty();

        std::vector<std::wstring> filePaths;
        for (const auto* f : files) filePaths.push_back(f->filePath);

        if (!complete && !cfg.organizePartialSeasons) {
            std::vector<std::wstring> missingStr;
            for (int e : missing) missingStr.push_back(std::to_wstring(e));
            ctx.plan.rows.push_back({ show, std::to_wstring(year), std::to_wstring(season),
                                      L"INCOMPLETE - left in place", std::to_wstring(have.size()),
                                      expected ? std::to_wstring(*expected) : L"",
                                      joinWith(missingStr, L","), joinWith(filePaths, L" | ") });
            log.info(L"[PLAN] " + show + L" S" + wstr(season) + L": incomplete (" +
                     std::to_wstring(have.size()) + L"/" +
                     (expected ? std::to_wstring(*expected) : L"?") + L"), left in place. Missing: " +
                     joinWith(missingStr, L","));
            continue;
        }

        const int expectedCount = expected.value_or(0);
        const std::wstring correctName = sanitizeWindowsName(formatTemplate(
            cfg.tvSeasonDirTemplate,
            { { L"show", show }, { L"year", std::to_wstring(year) },
              { L"season", std::to_wstring(season) },
              { L"ep_count", std::to_wstring(expectedCount) } }));

        // Determine the target season directory.
        std::wstring targetDir;
        for (const auto* f : files) {
            const std::wstring parent = dirNameOf(f->filePath);
            if (baseNameOf(parent) == correctName) {
                targetDir = parent;
                log.info(L"[PLAN] " + show + L" S" + wstr(season) +
                         L": existing directory verified correct: " + targetDir);
                break;
            }
        }
        bool renameDir = false;
        std::wstring oldDir;
        if (targetDir.empty()) {
            for (const auto* f : files) {
                const std::wstring parent = dirNameOf(f->filePath);
                const auto parsedDir = cfg.looseSeasonDirs
                                           ? parseSeasonDirNameLoose(baseNameOf(parent))
                                           : parseSeasonDirName(baseNameOf(parent));
                if (!parsedDir) continue;
                if (!parsedDir->show.empty()) {
                    if (!titlesMatch(parsedDir->show, show)) continue;
                } else if (parsedDir->season != season) {
                    continue;   // a bare "Season 3" folder, and not this season
                }
                if (parsedDir->year == year && parsedDir->season == season &&
                    parsedDir->eps == expectedCount) {
                    targetDir = parent;
                    log.info(L"[PLAN] " + show + L" S" + wstr(season) +
                             L": existing directory verified correct: " + targetDir);
                } else {
                    targetDir = joinPath(dirNameOf(parent), correctName);
                    renameDir = true;
                    oldDir = parent;
                    ctx.plan.rows.push_back({ show, std::to_wstring(year), std::to_wstring(season),
                                              L"RENAME DIRECTORY", std::to_wstring(have.size()),
                                              expected ? std::to_wstring(*expected) : L"", L"",
                                              baseNameOf(parent) + L" -> " + correctName });
                    log.info(L"[PLAN] " + show + L" S" + wstr(season) +
                             L": directory name wrong ('" + baseNameOf(parent) +
                             L"'), will rename to '" + correctName + L"'");
                }
                break;
            }
        }
        if (targetDir.empty())
            targetDir = joinPath(cfg.tvDestinationRoot, correctName);

        // In apply mode the in-place directory rename becomes a staged action:
        // it is recorded before this season's moves so releasing the plan keeps
        // the order, and the moves' inventory rows follow the new name.
        if (ctx.mode == runmode::APPLY && !isDirectory(targetDir) && renameDir) {
            PlanAction a;
            a.action = planaction::RENAME_DIR;
            a.sourcePath = oldDir;
            a.destDir = targetDir;
            a.groupKey = show + L" S" + std::to_wstring(season);
            a.reason = L"season directory name";
            staged.push_back(std::move(a));
        }

        for (const auto* f : files) {
            // Counted at the top of the iteration: a file that turns out to need no
            // move is still a file the job looked at, and leaving it out would make
            // the count disagree with planRows.
            ++planDone;
            if (planDone % 25 == 0 || planDone == planRows)
                ctx.report(planDone, planRows,
                           L"Planning " + show + L" S" + std::to_wstring(season));
            const int ep = *f->episode;
            TvdbEpisode epData;
            auto epIt = info->episodesMap.find({ season, ep });
            if (epIt != info->episodesMap.end()) epData = epIt->second;
            std::wstring epName = f->episodeName;
            if (epName.empty()) {
                if (epData.id != 0)
                    epName = tvdb.getEnglishEpisodeName(epData.id, &epData);
                else if (iequals(epData.nameLanguage, L"eng"))
                    epName = epData.name;
            }
            const std::wstring ext = fs::path(f->filePath).extension().wstring();
            const std::wstring newName = sanitizeWindowsName(formatTemplate(
                cfg.tvEpisodeFileTemplate,
                { { L"show", show }, { L"season", std::to_wstring(season) },
                  { L"episode", std::to_wstring(ep) },
                  { L"episode_name", epName.empty() ? cfg.unknownEpisodeName : epName },
                  { L"ext", ext } }));
            const std::wstring dst = joinPath(targetDir, newName);
            const bool already = dirNameOf(f->filePath) == targetDir &&
                                 baseNameOf(f->filePath) == newName;
            ctx.plan.rows.push_back({ show, std::to_wstring(year), std::to_wstring(season),
                                      already ? L"ALREADY ORGANIZED" : L"MOVE",
                                      std::to_wstring(have.size()),
                                      expected ? std::to_wstring(*expected) : L"", L"",
                                      f->filePath + L" -> " + dst });
            if (!already) {
                ++moves;
                PlanAction a;
                a.action = planaction::MOVE;
                a.sourcePath = f->filePath;
                a.fileId = f->id;
                a.bytes = f->fileSize;
                a.destDir = targetDir;
                a.newName = newName;
                a.groupKey = show + L" S" + std::to_wstring(season);
                a.reason = L"TV organize";
                a.fieldsJson = planFieldsJson({
                    { "status", SqlValue::of(std::wstring(status::MOVED)) },
                    { "official_name", SqlValue::of(show) },
                    { "official_year", SqlValue::of(year) },
                    { "episode_name", SqlValue::fromStr(epName) },
                    { "tvdb_id", SqlValue::of(info->tvdbId) } });
                staged.push_back(std::move(a));
            } else {
                db.updateFile(f->id, {
                    { "status", SqlValue::of(std::wstring(status::MOVED)) },
                    { "target_path", SqlValue::of(f->filePath) },
                    { "official_name", SqlValue::of(show) },
                    { "official_year", SqlValue::of(year) },
                    { "episode_name", SqlValue::fromStr(epName) },
                    { "tvdb_id", SqlValue::of(info->tvdbId) } });
            }
        }
    }

    if (!ctx.plan.rows.empty()) {
        const auto [csvPath, jsonPath] = writePlan(cfg, script, L"tv_plan", ctx.plan);
        log.info(L"Plan written: " + csvPath);
        log.info(L"              " + jsonPath);
    }

    if (ctx.mode == runmode::DRY_RUN)
        ctx.summary = L"DRY RUN: " + std::to_wstring(moves) + L" move(s) planned, nothing was moved.";
    else {
        const int kept = stageJobActions(ctx, script, staged);
        ctx.summary = L"Planned: " + std::to_wstring(kept) + L" move(s) staged for review;"
                      L" nothing has been moved yet.";
        releasePlanWithoutReview(ctx, script);
    }
    if (multiEpisodeRows)
        ctx.summary += L" " + std::to_wstring(multiEpisodeRows) +
                       L" multi-episode file(s) left for the Split Files tab.";
    log.info(ctx.summary);
    return { true, ctx.summary };
}

// ---------------------------------------------------------------------------
// Organize movies (organize_movies.py)
// ---------------------------------------------------------------------------
JobOutcome jobOrganizeMovies(JobContext& ctx) {
    const Config& cfg = ctx.cfg;
    Database& db = *ctx.db;
    Logger& log = *ctx.log;
    const std::wstring script = L"organize_movies";

    auto rows = db.getFiles(
        "media_type = ? AND (status IN (?, ?) OR (status = ? AND review_reason = ?))" +
            plexRowFilter(cfg),
        { SqlValue::of(std::wstring(L"MOVIE")), SqlValue::of(std::wstring(status::PARSED)),
          SqlValue::of(std::wstring(status::PLANNED)),
          SqlValue::of(std::wstring(status::NEEDS_REVIEW)),
          SqlValue::of(std::wstring(L"No TMDB API key")) });
    std::vector<MediaFile> onDisk;
    for (const auto& r : rows)
        if (pathExists(r.filePath)) onDisk.push_back(r);
    log.info(L"Considering " + std::to_wstring(onDisk.size()) + L" movie files on disk.");
    if (onDisk.empty()) return { true, L"Nothing to do." };

    if (cfg.tmdbApiKey.empty() || cfg.tmdbApiKey == L"YOUR_TMDB_API_KEY_HERE") {
        log.warning(L"TMDB_API_KEY is not set. All movie files are being placed in the review queue.");
        for (const auto& r : onDisk) {
            json c = { { "parsed_title", utf8FromWide(r.parsedTitle) } };
            db.updateFile(r.id, {
                { "status", SqlValue::of(std::wstring(status::NEEDS_REVIEW)) },
                { "review_reason", SqlValue::of(std::wstring(L"No TMDB API key")) },
                { "target_path", SqlValue::of(wideFromUtf8(c.dump())) } });
        }
        const auto [jsonPath, mdPath, count] = generateReviewQueue(db, cfg);
        log.info(L"Review queue updated (" + std::to_wstring(count) +
                 L"). Set the key and re-run.");
        return { true, L"No TMDB API key - " + std::to_wstring(count) +
                       L" file(s) queued for review." };
    }

    TmdbClient tmdb(cfg);
    if (!tmdb.ok()) {
        log.error(L"TMDB setup failed: " + tmdb.lastError());
        return { false, L"TMDB setup failed: " + tmdb.lastError() };
    }

    std::map<std::pair<std::wstring, int>, std::shared_ptr<TmdbMovieInfo>> movieByKey;
    long long movieLookupNo = 0;
    const long long movieLookupsTotal = static_cast<long long>(onDisk.size());
    for (const auto& r : onDisk) {
        if (ctx.cancelRequested()) return { false, L"Movie organize cancelled" };
        ++movieLookupNo;
        ctx.report(movieLookupNo, movieLookupsTotal, L"Looking up movies on TMDB");
        const std::wstring title = r.officialName.empty() ? r.parsedTitle : r.officialName;
        const int year = r.officialYear ? *r.officialYear : r.year.value_or(0);
        if (title.empty() || movieByKey.count({ title, year })) continue;
        TmdbMovieInfo info = tmdb.searchMovie(title, year ? std::optional<int>(year) : std::nullopt);
        const auto queueAll = [&](const std::wstring& reason, const json& c) {
            const std::wstring ctxJson = wideFromUtf8(c.dump());
            for (const auto& row : onDisk) {
                const std::wstring rowTitle =
                    row.officialName.empty() ? row.parsedTitle : row.officialName;
                const int rowYear = row.officialYear ? *row.officialYear : row.year.value_or(0);
                if (rowTitle == title && rowYear == year) {
                    db.updateFile(row.id, {
                        { "status", SqlValue::of(std::wstring(status::NEEDS_REVIEW)) },
                        { "review_reason", SqlValue::of(reason) },
                        { "target_path", SqlValue::of(ctxJson) } });
                }
            }
        };
        if (info.empty) {
            log.warning(L"[TMDB] No match for '" + title + L"' (year=" +
                        std::to_wstring(year) + L")");
            json c = { { "parsed_title", utf8FromWide(title) },
                       { "year", year ? json(year) : json(nullptr) } };
            queueAll(L"No metadata match", c);
            movieByKey[{ title, year }] = nullptr;
            continue;
        }
        if (!titlesMatchStrict(title, info.title,
                               year ? std::optional<int>(year) : std::nullopt, info.year)) {
            log.warning(L"[TMDB] Ambiguous match for '" + title + L"'");
            json c = { { "parsed_title", utf8FromWide(title) },
                       { "year", year ? json(year) : json(nullptr) },
                       { "candidates", json::array() } };
            for (const auto& cand : info.candidates)
                c["candidates"].push_back(utf8FromWide(cand));
            queueAll(L"Ambiguous metadata match", c);
            movieByKey[{ title, year }] = nullptr;
            continue;
        }
        movieByKey[{ title, year }] = std::make_shared<TmdbMovieInfo>(info);
        log.info(L"[TMDB] '" + title + L"' -> " + info.title + L" (" +
                 (info.year ? std::to_wstring(*info.year) : L"?") +
                 L") tmdb_id=" + std::to_wstring(info.tmdbId));
    }

    std::map<std::pair<std::wstring, int>, std::vector<const MediaFile*>> groups;
    std::map<std::pair<std::wstring, int>, std::shared_ptr<TmdbMovieInfo>> groupInfo;
    for (const auto& r : onDisk) {
        const std::wstring title = r.officialName.empty() ? r.parsedTitle : r.officialName;
        const int year = r.officialYear ? *r.officialYear : r.year.value_or(0);
        auto it = movieByKey.find({ title, year });
        if (it == movieByKey.end() || !it->second) continue;
        const auto key = std::make_pair(it->second->title, it->second->year.value_or(0));
        groups[key].push_back(&r);
        groupInfo[key] = it->second;
    }

    ctx.plan.columns = { L"title", L"year", L"status", L"files" };
    int moves = 0, quarantined = 0;
    std::vector<PlanAction> staged;
    long long movieGroupNo = 0;
    // Phase start: the lookups ended on "N of N", and this phase counts groups, so
    // without a fresh start the bar would sit at 100% while the plan is built.
    ctx.report(0, static_cast<long long>(groups.size()), L"Planning movie folders");
    for (auto& [key, files] : groups) {
        if (ctx.cancelRequested()) return { false, L"Movie organize cancelled" };
        const std::wstring& title = key.first;
        const int year = key.second;
        ++movieGroupNo;
        ctx.report(movieGroupNo, static_cast<long long>(groups.size()),
                   L"Planning movie folders");

        std::vector<const MediaFile*> sorted = files;
        std::sort(sorted.begin(), sorted.end(),
                  [](const MediaFile* a, const MediaFile* b) { return dupRankLess(*a, *b); });
        const MediaFile* keeper = sorted[0];

        for (size_t i = 1; i < sorted.size(); ++i) {
            const MediaFile* extra = sorted[i];
            ctx.plan.rows.push_back({ title, std::to_wstring(year), L"DUPLICATE",
                                      extra->filePath + L" -> quarantine (Duplicate)" });
            log.info(L"[PLAN] Duplicate copy: " + extra->filePath);
            if (ctx.mode == runmode::APPLY) {
                PlanAction a;
                a.action = planaction::QUARANTINE;
                a.sourcePath = extra->filePath;
                a.fileId = extra->id;
                a.bytes = extra->fileSize;
                a.reason = L"Duplicate";
                a.groupKey = title + L" (" + std::to_wstring(year) + L")";
                a.fieldsJson = planFieldsJson({
                    { "quarantine_reason", SqlValue::of(std::wstring(L"Duplicate")) } });
                staged.push_back(std::move(a));
                ++quarantined;
            }
        }

        const std::wstring dirName = sanitizeWindowsName(formatTemplate(
            cfg.movieDirTemplate, { { L"title", title }, { L"year", std::to_wstring(year) } }));
        const std::wstring targetDir = joinPath(cfg.movieDestinationRoot, dirName);
        const std::wstring ext = fs::path(keeper->filePath).extension().wstring();
        const std::wstring newName = sanitizeWindowsName(formatTemplate(
            cfg.movieFileTemplate, { { L"title", title }, { L"year", std::to_wstring(year) },
                                     { L"ext", ext } }));
        const std::wstring dst = joinPath(targetDir, newName);
        const bool already = dirNameOf(keeper->filePath) == targetDir &&
                             baseNameOf(keeper->filePath) == newName;
        ctx.plan.rows.push_back({ title, std::to_wstring(year),
                                  already ? L"ALREADY ORGANIZED" : L"MOVE",
                                  keeper->filePath + L" -> " + dst });
        if (!already) {
            ++moves;
            if (ctx.mode == runmode::APPLY) {
                PlanAction a;
                a.action = planaction::MOVE;
                a.sourcePath = keeper->filePath;
                a.fileId = keeper->id;
                a.bytes = keeper->fileSize;
                a.destDir = targetDir;
                a.newName = newName;
                a.groupKey = title + L" (" + std::to_wstring(year) + L")";
                a.reason = L"Movie organize";
                a.fieldsJson = planFieldsJson({
                    { "status", SqlValue::of(std::wstring(status::MOVED)) },
                    { "official_name", SqlValue::of(title) },
                    { "official_year", SqlValue::of(year) },
                    { "tmdb_id", SqlValue::of(groupInfo[key]->tmdbId) } });
                staged.push_back(std::move(a));
            }
        } else {
            db.updateFile(keeper->id, {
                { "status", SqlValue::of(std::wstring(status::MOVED)) },
                { "target_path", SqlValue::of(keeper->filePath) },
                { "official_name", SqlValue::of(title) },
                { "official_year", SqlValue::of(year) },
                { "tmdb_id", SqlValue::of(groupInfo[key]->tmdbId) } });
        }
    }

    if (!ctx.plan.rows.empty()) {
        const auto [csvPath, jsonPath] = writePlan(cfg, script, L"movie_plan", ctx.plan);
        log.info(L"Plan written: " + csvPath);
        log.info(L"              " + jsonPath);
    }

    if (ctx.mode == runmode::DRY_RUN)
        ctx.summary = L"DRY RUN: " + std::to_wstring(moves) + L" move(s) planned.";
    else {
        const int kept = stageJobActions(ctx, script, staged);
        ctx.summary = L"Planned: " + std::to_wstring(kept) + L" action(s) staged for"
                      L" review (" + std::to_wstring(moves) + L" move(s), " +
                      std::to_wstring(quarantined) + L" duplicate(s)); nothing has been"
                      L" moved yet.";
        releasePlanWithoutReview(ctx, script);
    }
    log.info(ctx.summary);
    return { true, ctx.summary };
}

// ---------------------------------------------------------------------------
// Review queue (review_queue.py)
// ---------------------------------------------------------------------------
JobOutcome jobGenerateReviewQueue(JobContext& ctx) {
    ctx.report(0, 1, L"Writing the review queue");
    const auto [jsonPath, mdPath, count] = generateReviewQueue(*ctx.db, ctx.cfg);
    ctx.plan.columns = { L"id", L"file_path", L"media_type", L"reason" };
    for (const auto& r : ctx.db->getFiles("status = ?",
             { SqlValue::of(std::wstring(status::NEEDS_REVIEW)) })) {
        ctx.plan.rows.push_back({ std::to_wstring(r.id), r.filePath, r.mediaType, r.reviewReason });
    }
    ctx.report(1, 1, L"Review queue: " + std::to_wstring(count) + L" file(s)");
    ctx.stats.emplace_back(L"queued files", count);
    ctx.summary = L"Review queue generated: " + std::to_wstring(count) + L" file(s)";
    ctx.log->info(ctx.summary);
    ctx.log->info(L"  JSON: " + jsonPath);
    ctx.log->info(L"  MD:   " + mdPath);
    return { true, ctx.summary };
}

// ---------------------------------------------------------------------------
// Apply decisions (apply_decisions.py)
// ---------------------------------------------------------------------------
std::vector<Decision> loadDecisions(const std::wstring& path, std::wstring* errorOut) {
    std::vector<Decision> out;
    std::ifstream in(std::filesystem::path(path), std::ios::binary);
    if (!in) {
        if (errorOut) *errorOut = L"Decisions file not found: " + path;
        return out;
    }
    json data;
    try {
        in >> data;
    } catch (const json::exception& e) {
        if (errorOut) *errorOut = L"Invalid JSON: " + wideFromUtf8(e.what());
        return out;
    }
    const json* arr = nullptr;
    if (data.is_object() && data.contains("decisions") && data["decisions"].is_array())
        arr = &data["decisions"];
    else if (data.is_array())
        arr = &data;
    if (!arr) {
        if (errorOut) *errorOut = L"Decisions file must contain a 'decisions' array.";
        return out;
    }
    for (const auto& d : *arr) {
        if (!d.is_object()) continue;
        Decision dec;
        if (d.contains("id") && d["id"].is_number_integer())
            dec.id = d["id"].get<long long>();
        if (d.contains("action") && d["action"].is_string())
            dec.action = toLowerAscii(wideFromUtf8(d["action"].get<std::string>()));
        if (d.contains("new_title") && d["new_title"].is_string())
            dec.newTitle = wideFromUtf8(d["new_title"].get<std::string>());
        auto readInt = [&](const char* k) -> std::optional<int> {
            if (!d.contains(k) || !d[k].is_number_integer()) return std::nullopt;
            return d[k].get<int>();
        };
        dec.season = readInt("season");
        dec.episode = readInt("episode");
        dec.year = readInt("year");
        if (d.contains("media_type") && d["media_type"].is_string())
            dec.mediaType = wideFromUtf8(d["media_type"].get<std::string>());
        if (d.contains("target_path") && d["target_path"].is_string())
            dec.targetPath = wideFromUtf8(d["target_path"].get<std::string>());
        if (d.contains("quarantine_reason") && d["quarantine_reason"].is_string())
            dec.quarantineReason = wideFromUtf8(d["quarantine_reason"].get<std::string>());
        dec.confirmDelete = d.contains("confirm") && d["confirm"].is_boolean() && d["confirm"].get<bool>();
        if (d.contains("note") && d["note"].is_string())
            dec.note = wideFromUtf8(d["note"].get<std::string>());
        static const std::set<std::wstring> validActions = {
            L"rename", L"move", L"quarantine", L"delete", L"keep" };
        dec.valid = dec.id != 0 && validActions.count(dec.action) > 0;
        out.push_back(std::move(dec));
    }
    return out;
}

std::wstring deriveDecisionName(const Decision& d, const MediaFile& row,
                                const std::wstring& ext) {
    const std::wstring title = !d.newTitle.empty() ? d.newTitle
                             : (!row.parsedTitle.empty() ? row.parsedTitle : L"Unknown");
    const std::optional<int> season = d.season.has_value() ? d.season : row.season;
    const std::optional<int> episode = d.episode.has_value() ? d.episode : row.episode;
    const std::optional<int> year = d.year.has_value() ? d.year : row.year;
    const std::wstring mediaType = !d.mediaType.empty() ? d.mediaType : row.mediaType;

    std::wstring name;
    if (mediaType == L"TV" && season && episode)
        name = title + L" S" + std::wstring(season < 10 ? 1 : 0, L'0') + std::to_wstring(*season) +
               L"E" + std::wstring(episode < 10 ? 1 : 0, L'0') + std::to_wstring(*episode) + ext;
    else if (mediaType == L"MOVIE" && year)
        name = title + L" (" + std::to_wstring(*year) + L")" + ext;
    else
        name = title + ext;
    return sanitizeWindowsName(name);
}

JobOutcome jobApplyDecisions(JobContext& ctx) {
    const Config& cfg = ctx.cfg;
    Database& db = *ctx.db;
    Logger& log = *ctx.log;
    const std::wstring script = L"apply_decisions";

    std::wstring err;
    auto decisions = loadDecisions(cfg.decisionsFile, &err);
    if (!err.empty()) {
        log.error(err);
        return { false, err };
    }

    ctx.plan.columns = { L"id", L"action", L"from", L"to", L"note" };
    int applied = 0, skipped = 0, failed = 0;
    long long decisionNo = 0;
    const long long decisionsTotal = static_cast<long long>(decisions.size());
    for (const auto& d : decisions) {
        if (ctx.cancelRequested()) return { false, L"Apply decisions cancelled" };
        ++decisionNo;
        ctx.report(decisionNo, decisionsTotal, L"Applying decisions");
        if (!d.valid) {
            log.warning(L"Skipping invalid decision (id/action).");
            ++skipped;
            continue;
        }
        MediaFile row;
        if (!db.getFileById(d.id, row)) {
            log.warning(L"Decision #" + std::to_wstring(d.id) + L": no such inventory id.");
            ++skipped;
            continue;
        }
        if (!pathExists(row.filePath)) {
            log.warning(L"Decision #" + std::to_wstring(d.id) +
                        L": file no longer exists: " + row.filePath);
            db.updateFile(d.id, { { "status", SqlValue::of(std::wstring(status::RESOLVED)) } });
            ++skipped;
            continue;
        }
        log.info(L"Decision #" + std::to_wstring(d.id) + L" [" + d.action + L"] " +
                 row.filePath + (d.note.empty() ? L"" : L" (" + d.note + L")"));
        ctx.plan.rows.push_back({ std::to_wstring(d.id), d.action, row.filePath, L"", d.note });

        if (d.action == L"keep") {
            if (ctx.mode == runmode::APPLY)
                db.updateFile(d.id, {
                    { "status", SqlValue::of(std::wstring(status::RESOLVED)) },
                    { "review_reason", SqlValue::null() } });
            ++applied;
            ctx.plan.rows.back()[3] = L"(kept in place)";
            continue;
        }
        if (d.action == L"delete") {
            if (!d.confirmDelete) {
                log.error(L"Decision #" + std::to_wstring(d.id) +
                          L": delete requires \"confirm\": true - skipped.");
                ++failed;
                ctx.plan.rows.back()[3] = L"REFUSED (confirm required)";
                continue;
            }
            ctx.plan.rows.back()[3] = L"(delete)";
            if (ctx.mode == runmode::APPLY) {
                if (deleteFile(toLongPath(row.filePath, cfg.maxPathLength))) {
                    db.updateFile(d.id, {
                        { "status", SqlValue::of(std::wstring(status::RESOLVED)) },
                        { "review_reason", SqlValue::null() } });
                    db.logAction(script, ctx.mode, L"DELETE", row.filePath,
                                 d.note.empty() ? L"confirmed" : d.note, true);
                    ++applied;
                } else {
                    log.error(L"Decision #" + std::to_wstring(d.id) + L": delete failed.");
                    ++failed;
                }
            } else {
                ++applied;
            }
            continue;
        }
        if (d.action == L"quarantine") {
            std::wstring reason = d.quarantineReason.empty() ? L"Unresolved" : d.quarantineReason;
            if (!cfg.isQuarantineReason(reason)) {
                log.error(L"Decision #" + std::to_wstring(d.id) +
                          L": unknown quarantine reason '" + reason + L"'");
                ++failed;
                ctx.plan.rows.back()[3] = L"REFUSED (bad reason)";
                continue;
            }
            ctx.plan.rows.back()[3] = L"-> quarantine (" + reason + L")";
            if (ctx.mode == runmode::APPLY) {
                auto result = moveToQuarantine(db, log, script, ctx.mode, row.filePath,
                                               d.mediaType.empty() ? row.mediaType : d.mediaType,
                                               reason, cfg, d.id);
                if (result.ok) ++applied; else ++failed;
            } else {
                ++applied;
            }
            continue;
        }

        // rename / move
        std::vector<std::pair<std::string, SqlValue>> fields;
        if (!d.newTitle.empty()) fields.emplace_back("parsed_title", SqlValue::of(d.newTitle));
        if (d.season) fields.emplace_back("season", SqlValue::of(*d.season));
        if (d.episode) fields.emplace_back("episode", SqlValue::of(*d.episode));
        if (d.year) fields.emplace_back("year", SqlValue::of(*d.year));
        if (!d.mediaType.empty()) fields.emplace_back("media_type", SqlValue::of(d.mediaType));
        if (!fields.empty() && ctx.mode == runmode::APPLY)
            db.updateFile(d.id, fields);

        const std::wstring ext = fs::path(row.filePath).extension().wstring();
        std::wstring dstDir, newName;
        if (!d.targetPath.empty()) {
            dstDir = dirNameOf(d.targetPath);
            newName = baseNameOf(d.targetPath);
        } else {
            dstDir = dirNameOf(row.filePath);
            newName = deriveDecisionName(d, row, ext);
        }
        const std::wstring dst = joinPath(dstDir, newName);
        ctx.plan.rows.back()[3] = dst;
        if (ctx.mode == runmode::APPLY) {
            auto result = safeMove(db, log, script, ctx.mode, row.filePath,
                                   dstDir, newName, cfg, d.id);
            if (result.ok) {
                db.updateFile(d.id, {
                    { "status", SqlValue::of(std::wstring(status::PARSED)) },
                    { "review_reason", SqlValue::null() },
                    { "file_path", SqlValue::of(result.finalPath) },
                    { "target_path", SqlValue::of(result.finalPath) } });
                ++applied;
            } else {
                db.updateFile(d.id, { { "status", SqlValue::of(std::wstring(status::FAILED)) } });
                ++failed;
            }
        } else {
            log.info(L"  would move to: " + dst);
            ++applied;
        }
    }

    log.info(L"Decisions: " + std::to_wstring(applied) + L" applied, " +
             std::to_wstring(skipped) + L" skipped, " + std::to_wstring(failed) +
             L" failed (mode: " + ctx.mode + L").");
    if (ctx.mode == runmode::APPLY)
        removeEmptyDirs(cfg, log);
    ctx.summary = std::to_wstring(applied) + L" applied, " + std::to_wstring(skipped) +
                  L" skipped, " + std::to_wstring(failed) + L" failed.";
    return { true, ctx.summary };
}

// ---------------------------------------------------------------------------
// Apply plan (0.8): release the staged actions, all at once
// ---------------------------------------------------------------------------
JobOutcome jobApplyPlan(JobContext& ctx, const std::wstring& scriptFilter) {
    return applyStagedPlan(ctx, scriptFilter);
}

} // namespace mo
