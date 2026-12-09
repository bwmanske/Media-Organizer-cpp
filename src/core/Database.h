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

    // actions_log ---------------------------------------------------------------
    bool logAction(const std::wstring& script, const std::wstring& mode,
                   const std::wstring& action, const std::wstring& filePath,
                   const std::wstring& detail, bool success);
    std::vector<ActionRow> recentActions(int limit);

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
