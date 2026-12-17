// src/core/Database.h - SQLite inventory (schema identical to the Python version)
#pragma once

#include "core/common.h"

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

struct sqlite3;
struct sqlite3_stmt;

namespace mo {

// One row of the media_files table.
struct MediaFile {
    long long id = 0;
    std::wstring driveRoot;
    std::wstring filePath;
    long long fileSize = 0;
    double fileMtime = 0;
    std::wstring mediaType;          // TV | MOVIE | UNKNOWN
    std::wstring parsedTitle;
    std::optional<int> season;
    std::optional<int> episode;
    std::optional<int> year;
    long long videoHeight = 0;
    long long bitrate = 0;
    double duration = 0;
    std::wstring videoCodec;
    std::wstring audioLangs;         // comma separated
    std::wstring subLangs;
    double qualityScore = 0;
    std::wstring quickHash;
    std::wstring parseSource;        // RULE | LLM | LLM-CACHE | NONE
    double parseConfidence = 0;
    std::optional<long long> tvdbId;
    std::optional<long long> tmdbId;
    std::wstring officialName;
    std::optional<int> officialYear;
    std::wstring episodeName;
    std::wstring status;             // see mo::status
    std::wstring targetPath;         // also holds review-context JSON
    std::wstring quarantineReason;
    std::wstring reviewReason;
    std::wstring updatedAt;
    std::wstring sourceKind;         // "source" (uncurated) | "plex" (already in Plex)
    std::wstring videoProfile;       // ffprobe video profile, e.g. "High", "Main 10"
    int videoLevel = 0;              // ffprobe raw level (h264 41 = 4.1, hevc 120 = 4.0)
    std::wstring videoHdr;           // "" | HDR10 | HLG | BT2020
    std::wstring audioTracks;        // "eng|aac|1;jpn|ac3|0" (see Ffprobe.h)
    std::wstring subTracks;          // "eng|Signs|0|0;eng|Dialogue|1|0"
    std::wstring videoPixFmt;        // "yuv420p" (8-bit) | "yuv420p10le" (10-bit)

    // True when this row was scanned from a Plex drive, i.e. the file is part
    // of the already-curated library.
    bool isPlex() const { return sourceKind == L"plex"; }
};

// Bindable SQL value.
struct SqlValue {
    enum class Kind { Null, Int, Real, Text };
    Kind kind = Kind::Null;
    long long i = 0;
    double r = 0;
    std::wstring s;

    static SqlValue null() { return {}; }
    static SqlValue of(long long v)  { SqlValue x; x.kind = Kind::Int;  x.i = v; return x; }
    static SqlValue of(int v)        { return of(static_cast<long long>(v)); }
    static SqlValue of(double v)     { SqlValue x; x.kind = Kind::Real; x.r = v; return x; }
    static SqlValue of(const std::wstring& v) { SqlValue x; x.kind = Kind::Text; x.s = v; return x; }
    static SqlValue of(const wchar_t* v)      { return of(std::wstring(v)); }
    // Nullable helpers.
    static SqlValue fromOptInt(std::optional<int> v)   { return v ? of(*v) : null(); }
    static SqlValue fromOptInt64(std::optional<long long> v) { return v ? of(*v) : null(); }
    static SqlValue fromStr(const std::wstring& v)     { return v.empty() ? null() : of(v); }
};

// Input record for scan upserts.
struct ScanRecord {
    std::wstring driveRoot;
    std::wstring filePath;
    long long fileSize = 0;
    double fileMtime = 0;
    std::wstring mediaType;
    std::wstring parsedTitle;
    std::optional<int> season, episode, year;
    long long videoHeight = 0;
    long long bitrate = 0;
    double duration = 0;
    std::wstring videoCodec, audioLangs, subLangs;
    double qualityScore = 0;
    std::wstring quickHash;
    std::wstring parseSource;
    double parseConfidence = 0;
    std::wstring status;
    std::wstring quarantineReason; // empty = NULL
    std::wstring sourceKind;       // "source" | "plex" (empty = "source")
    std::wstring videoProfile;
    int videoLevel = 0;
    std::wstring videoHdr;
    std::wstring audioTracks;      // serialized, see Ffprobe.h
    std::wstring subTracks;
    std::wstring videoPixFmt;
};

struct ActionRow {
    std::wstring timestamp, script, mode, action, filePath, detail;
    bool success = true;
};

// One proposed file-system change, staged by a planning job and executed later
// (or never). See core/PlanActions.h: the 0.8 review-then-apply flow.
struct PlanAction {
    long long id = 0;
    std::wstring script;        // cleanup_unnecessary | find_duplicates | organize_tv | ...
    std::wstring action;        // QUARANTINE | MOVE | RENAME_DIR | DELETE
    std::wstring sourcePath;    // the file (or directory) the change acts on
    long long fileId = 0;       // media_files.id, 0 = unknown
    long long bytes = 0;
    std::wstring destDir;       // move / rename target directory
    std::wstring newName;       // move target file name
    std::wstring reason;        // quarantine reason, or a short plan note
    std::wstring groupKey;      // what belonged together (TV show+season, dup hash)
    // What the job decided about the file itself, kept so the staged plan can show
    // the same row the job's report showed (see core/ReportColumns.h). `finding` is
    // the explanation - which rule fired and what it saw - and is not the same as
    // `detail`, which holds what happened when the action was released.
    std::wstring mediaType;     // TV | MOVIE | UNKNOWN, "" when the job did not know
    std::wstring finding;
    std::wstring status;        // pending | done | failed
    std::wstring detail;        // result path, or why it failed
    std::wstring stagedAt;
    std::wstring appliedAt;
    // The inventory columns the job had decided on for this file (official name,
    // tvdb id, ...), kept so executing the action later writes exactly what the
    // plan promised. JSON object, UTF-8 text in the database.
    std::wstring fieldsJson;
    // Not stored: set on a proposal the staging pass dropped because the user
    // excluded that change, so the grid can still show it (struck through).
    bool excluded = false;

    bool isPending() const { return status == L"pending"; }
};

// The outcome of executing one staged action (core/PlanActions.h).
struct PlanActionRunResult {
    bool ok = false;
    long long id = 0;
    std::wstring action;
    std::wstring sourcePath;
    std::wstring finalPath;   // where the file ended up
    std::wstring message;     // human-readable what/why

    explicit operator bool() const { return ok; }
};

// One split-file source (one file holding two or three episodes) and the cut
// plan worked out for it. See core/SplitFiles.h. `bounds` holds parts+1 times
// in seconds, `lengths` the parts lengths - the same numbers the encode job
// asks HandBrake for, kept as text so the plan is readable in the database.
struct SplitSourceRow {
    std::wstring sourcePath;   // primary key
    long long fileId = 0;      // media_files.id, 0 = the file is not in the inventory
    std::wstring seriesQuery;  // what the name says the series is called
    std::wstring tvdbSeries;   // "SuperKitties#421910", "" when TVDB did not match
    std::wstring prefix;       // release prefix the output names are built from
    std::wstring outDir;       // where the per-episode files go
    std::wstring detectStatus; // ok | flag | error
    std::wstring notes;
    long long tvdbId = 0;
    std::optional<int> year;
    int season = 0, epFirst = 0, epLast = 0, parts = 0;
    double duration = 0.0;
    std::wstring bounds;       // "31.417,473.625,1274.583"
    std::wstring lengths;      // "442.2,801.0"
    std::wstring plannedAt, updatedAt;
};

// One planned output: the part of the source that is one episode, and what
// became of encoding it.
struct SplitChunkRow {
    long long id = 0;
    std::wstring sourcePath;
    int which = 1;             // 1-based part within the source
    int season = 0, episode = 0;
    std::wstring title;        // episode title as the file name spells it
    std::wstring outPath;
    std::wstring status;       // planned | done | failed
    std::wstring note;
    std::wstring logPath;      // the encoder's log for this chunk
    double start = 0.0, stop = 0.0, length = 0.0;
    double measured = 0.0;     // ffprobe's duration of the output
    bool hasMeasured = false;
    double encodeSeconds = 0.0;
    std::wstring plannedAt, updatedAt;
};

class Database {
public:
    Database();
    ~Database();
    Database(const Database&) = delete;
    Database& operator=(const Database&) = delete;

    bool open(const std::wstring& path, std::wstring* errorOut = nullptr);
    void close();
    bool isOpen() const { return db_ != nullptr; }

    // Schema creation (idempotent).
    bool initSchema(std::wstring* errorOut = nullptr);

    // Generic exec / parameterized statement without result rows.
    bool exec(const std::string& sql, std::wstring* errorOut = nullptr);
    bool run(const std::string& sql, const std::vector<SqlValue>& params,
             std::wstring* errorOut = nullptr);

    // media_files -------------------------------------------------------------
    std::vector<MediaFile> getFiles(const std::string& where,
                                    const std::vector<SqlValue>& params = {});
    bool getFileById(long long id, MediaFile& out);
    std::optional<long long> findFileByPath(const std::wstring& path);

    // Insert or update by file_path. Returns the row id (0 on failure).
    long long upsertScannedFile(const ScanRecord& rec);

    // Update a fixed set of columns (field names must be plain SQL identifiers).
    bool updateFile(long long id,
                    const std::vector<std::pair<std::string, SqlValue>>& fields);
    bool updateFileStatus(long long id, const std::wstring& newStatus);

    // Path identity. The path columns of every row, light enough to hold a whole
    // library in memory, plus the two edits the re-key pass needs (see
    // core/PathIdentity.h: one library addressed two ways must stay one row).
    struct PathRow {
        long long id = 0;
        std::wstring path;
        std::wstring root;
        std::wstring status;
        std::wstring hash;
        long long size = 0;
    };
    std::vector<PathRow> allPathRows();
    bool setFilePath(long long id, const std::wstring& path, const std::wstring& root);
    bool deleteFileRow(long long id);
    // One directory rename, applied to every row stored under it (used when a
    // staged RENAME_DIR action is executed). Returns the number of rows rewritten.
    long long rebasePaths(const std::wstring& oldPrefix, const std::wstring& newPrefix);

    // actions_log ---------------------------------------------------------------
    bool logAction(const std::wstring& script, const std::wstring& mode,
                   const std::wstring& action, const std::wstring& filePath,
                   const std::wstring& detail, bool success);
    std::vector<ActionRow> recentActions(int limit);

    // plan_actions ---------------------------------------------------------------
    // Staged proposals. replacePlanActions() writes one job's whole plan in a
    // single transaction and carries an exclusion forward when the same change
    // is proposed again, so a decision the user made is not lost by a re-run.
    bool replacePlanActions(const std::wstring& script,
                            const std::vector<PlanAction>& actions,
                            std::wstring* errorOut = nullptr);
    std::vector<PlanAction> planActions(const std::wstring& script = std::wstring(),
                                        const std::wstring& statusFilter = std::wstring());
    // (script, action, source_path) is the key an exclusion is remembered under.
    // "action \x1f source_path" for every row of plan_exclusions: the changes the
    // user has withdrawn, which a planning pass must not stage again.
    std::vector<std::wstring> planExclusionKeys();
    long long planActionCount(const std::wstring& statusFilter = std::wstring());
    // Aggregate rows for the tab summary strip and the dashboard:
    // script, action, status, count, total bytes.
    struct PlanTally {
        std::wstring script, action, status;
        long long count = 0, bytes = 0;
    };
    std::vector<PlanTally> planTallies();
    std::vector<std::pair<std::wstring, long long>> planDestinations(
        const std::wstring& script = std::wstring());
    bool setPlanActionStatus(long long id, const std::wstring& status,
                             const std::wstring& detail = std::wstring());
    bool setPlanActionDetail(long long id, const std::wstring& detail);
    // A released action has done its job: the row goes away, and the file's new
    // place is recorded in actions_log instead. Failures stay so they can be
    // retried or excluded.
    bool deletePlanAction(long long id);
    // Withdraws a proposal in every job's plan at once (the exclusion itself is
    // keyed by action + path, not by script). Returns the rows removed.
    long long deletePlanActionByKey(const std::wstring& action,
                                    const std::wstring& sourcePath);
    // Throws a proposal away. Empty script / status mean "any": clearPlanActions(
    // L"", L"pending") discards every waiting action without touching the
    // changes already released or the exclusions you set.
    long long clearPlanActions(const std::wstring& script, const std::wstring& status);
    bool planActionById(long long id, PlanAction& out);
    // One action executed on its own ("release this one"). -1 = no such row.
    long long findPlanActionByPath(const std::wstring& script,
                                   const std::wstring& sourcePath);

    // split_sources / split_chunks ------------------------------------------
    // The split-file plan (core/SplitFiles.h): one row per multi-episode source
    // with its cut bounds, and one row per planned per-episode output. These
    // rows are the encode job's work list and its resume record.
    bool upsertSplitSource(const SplitSourceRow& row, std::wstring* errorOut = nullptr);
    bool getSplitSource(const std::wstring& sourcePath, SplitSourceRow& out);
    std::vector<SplitSourceRow> splitSources();
    // Writes one source's whole chunk list. A chunk that is already `done` keeps
    // its status, measurement and log, so an interrupted batch does not encode
    // the same episode twice. Matching is by (source_path, which), then by the
    // output path when the plan renumbered the episode.
    bool replaceSplitChunks(const std::wstring& sourcePath,
                            const std::vector<SplitChunkRow>& chunks,
                            std::wstring* errorOut = nullptr);
    std::vector<SplitChunkRow> splitChunks(const std::wstring& statusFilter = std::wstring());
    bool splitChunkById(long long id, SplitChunkRow& out);
    // What the encoder came back with. `measured` is only written when
    // hasMeasured is true, so a chunk whose output could not be probed does not
    // look like a zero-second output.
    bool setSplitChunkOutcome(long long id, const std::wstring& status,
                              double measured, bool hasMeasured,
                              const std::wstring& note = std::wstring(),
                              const std::wstring& logPath = std::wstring(),
                              double encodeSeconds = 0.0);
    // planned | done | failed counts, in one pass: the tab's summary strip.
    struct SplitTally {
        long long sources = 0, planned = 0, done = 0, failed = 0, flagged = 0;
    };
    SplitTally splitTallies();

    // plan_exclusions -------------------------------------------------------------
    // Durable "do not propose this again" records, keyed by action + source path
    // and held outside plan_actions so they outlive the plan they came from.
    bool addPlanExclusion(const std::wstring& action, const std::wstring& sourcePath,
                          const std::wstring& script, const std::wstring& note);
    bool clearPlanExclusion(const std::wstring& action, const std::wstring& sourcePath);
    void clearPlanExclusions();
    std::vector<std::tuple<std::wstring, std::wstring, std::wstring, std::wstring>>
        planExclusions();  // action, source_path, script, created_at

    // llm_cache ------------------------------------------------------------------
    bool llmCacheGet(const std::wstring& filename, std::wstring& jsonOut); // true = hit
    void llmCachePut(const std::wstring& filename, const std::wstring& resultJson);

    // tvdb caches ------------------------------------------------------------------
    bool tvdbSeriesEngGet(long long seriesId, std::wstring& engName,
                          std::vector<std::wstring>& aliasesOut);
    void tvdbSeriesEngPut(long long seriesId, const std::wstring& engName,
                          const std::vector<std::wstring>& aliases);
    bool tvdbEpisodeEngGet(long long episodeId, std::wstring& engName);
    void tvdbEpisodeEngPut(long long episodeId, const std::wstring& engName);

    // tmdb genre cache - the Plex comparison asks "is this anime?" per title, and
    // TMDB should not be asked again on every run. isAnime: 1 yes, 0 no, -1 unknown
    bool tmdbGenreGet(const std::wstring& key, int& isAnime, std::wstring& genresOut);
    void tmdbGenrePut(const std::wstring& key, int isAnime, const std::wstring& genres);

    // Stats -----------------------------------------------------------------------
    long long countFiles();
    std::vector<std::pair<std::wstring, long long>> summaryByTypeAndStatus();

private:
    struct StmtGuard {
        sqlite3_stmt* stmt = nullptr;
        ~StmtGuard();
    };
    bool prepare(const std::string& sql, sqlite3_stmt** stmt, std::wstring* errorOut);
    void bindAll(sqlite3_stmt* stmt, const std::vector<SqlValue>& params);

    sqlite3* db_ = nullptr;
};

} // namespace mo
