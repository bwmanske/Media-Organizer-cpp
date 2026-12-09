#include "core/Database.h"

#include <nlohmann/json.hpp>
#include <sqlite3/sqlite3.h>

#include <filesystem>
#include <set>
#include <string>

namespace mo {

using nlohmann::json;

static const char* kSchemaSql = R"SQL(
        CREATE TABLE IF NOT EXISTS media_files (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            drive_root TEXT,
            file_path TEXT UNIQUE,
            file_size INTEGER,
            file_mtime REAL,
            media_type TEXT,
            parsed_title TEXT,
            season INTEGER,
            episode INTEGER,
            year INTEGER,
            video_height INTEGER,
            bitrate INTEGER,
            duration REAL,
            video_codec TEXT,
            audio_langs TEXT,
            sub_langs TEXT,
            quality_score REAL,
            quick_hash TEXT,
            parse_source TEXT,
            parse_confidence REAL,
            tvdb_id INTEGER,
            tmdb_id INTEGER,
            official_name TEXT,
            official_year INTEGER,
            episode_name TEXT,
            status TEXT DEFAULT 'SCANNED',
            target_path TEXT,
            quarantine_reason TEXT,
            review_reason TEXT,
            updated_at TEXT,
            source_kind TEXT DEFAULT 'source',
            video_profile TEXT,
            video_level INTEGER,
            video_hdr TEXT,
            audio_tracks TEXT,
            sub_tracks TEXT,
            video_pix_fmt TEXT
        );
        CREATE TABLE IF NOT EXISTS llm_cache (
            filename TEXT PRIMARY KEY,
            result_json TEXT,
            created_at TEXT
        );
        CREATE TABLE IF NOT EXISTS tvdb_ep_cache (
            episode_id INTEGER PRIMARY KEY,
            eng_name TEXT,
            created_at TEXT
        );
        CREATE TABLE IF NOT EXISTS tvdb_series_eng_cache (
            series_id INTEGER PRIMARY KEY,
            eng_name TEXT,
            eng_aliases TEXT,
            created_at TEXT
        );
        CREATE TABLE IF NOT EXISTS tmdb_genre_cache (
            media_key TEXT PRIMARY KEY,
            is_anime INTEGER,
            genre_text TEXT,
            created_at TEXT
        );
        CREATE TABLE IF NOT EXISTS actions_log (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            timestamp TEXT,
            script TEXT,
            mode TEXT,
            action TEXT,
            file_path TEXT,
            detail TEXT,
            success INTEGER
        );
        CREATE INDEX IF NOT EXISTS idx_media_status ON media_files(status);
        CREATE INDEX IF NOT EXISTS idx_media_type ON media_files(media_type);
        CREATE INDEX IF NOT EXISTS idx_media_path ON media_files(file_path);
)SQL";

// Column order of media_files (must match the schema above, and must stay in
// the same order as kAddedColumns below: ALTER TABLE appends, so a database
// created before a column existed gets it in exactly that position).
enum Col {
    COL_ID = 0, COL_DRIVE_ROOT, COL_FILE_PATH, COL_FILE_SIZE, COL_FILE_MTIME,
    COL_MEDIA_TYPE, COL_PARSED_TITLE, COL_SEASON, COL_EPISODE, COL_YEAR,
    COL_VIDEO_HEIGHT, COL_BITRATE, COL_DURATION, COL_VIDEO_CODEC,
    COL_AUDIO_LANGS, COL_SUB_LANGS, COL_QUALITY_SCORE, COL_QUICK_HASH,
    COL_PARSE_SOURCE, COL_PARSE_CONFIDENCE, COL_TVDB_ID, COL_TMDB_ID,
    COL_OFFICIAL_NAME, COL_OFFICIAL_YEAR, COL_EPISODE_NAME, COL_STATUS,
    COL_TARGET_PATH, COL_QUARANTINE_REASON, COL_REVIEW_REASON, COL_UPDATED_AT,
    COL_SOURCE_KIND, COL_VIDEO_PROFILE, COL_VIDEO_LEVEL, COL_VIDEO_HDR,
    COL_AUDIO_TRACKS, COL_SUB_TRACKS, COL_VIDEO_PIX_FMT,
    COL_COUNT
};

// Columns added after the 0.4.x schema. initSchema() runs kSchemaSql first, so
// the table always exists here; anything missing is ALTERed in. Column presence
// (not a version number) is the migration test, so two branches that each add
// a column cannot fight over a counter.
struct AddedColumn { const char* name; const char* ddl; };
static const AddedColumn kAddedColumns[] = {
    { "source_kind",  "source_kind TEXT DEFAULT 'source'" },
    { "video_profile", "video_profile TEXT" },
    { "video_level",   "video_level INTEGER" },
    { "video_hdr",     "video_hdr TEXT" },
    { "audio_tracks",  "audio_tracks TEXT" },
    { "sub_tracks",    "sub_tracks TEXT" },
    { "video_pix_fmt", "video_pix_fmt TEXT" },
};

static std::wstring colText(sqlite3_stmt* st, int col) {
    const unsigned char* p = sqlite3_column_text(st, col);
    if (!p) return {};
    return wideFromUtf8(reinterpret_cast<const char*>(p));
}

static std::optional<long long> colInt64(sqlite3_stmt* st, int col) {
    if (sqlite3_column_type(st, col) == SQLITE_NULL) return std::nullopt;
    return sqlite3_column_int64(st, col);
}

static long long colInt64Or(sqlite3_stmt* st, int col, long long def) {
    if (sqlite3_column_type(st, col) == SQLITE_NULL) return def;
    return sqlite3_column_int64(st, col);
}

static double colDouble(sqlite3_stmt* st, int col) {
    if (sqlite3_column_type(st, col) == SQLITE_NULL) return 0.0;
    return sqlite3_column_double(st, col);
}

static MediaFile rowToMediaFile(sqlite3_stmt* st) {
    MediaFile m;
    m.id = sqlite3_column_int64(st, COL_ID);
    m.driveRoot = colText(st, COL_DRIVE_ROOT);
    m.filePath = colText(st, COL_FILE_PATH);
    m.fileSize = colInt64Or(st, COL_FILE_SIZE, 0);
    m.fileMtime = colDouble(st, COL_FILE_MTIME);
    m.mediaType = colText(st, COL_MEDIA_TYPE);
    m.parsedTitle = colText(st, COL_PARSED_TITLE);
    if (auto v = colInt64(st, COL_SEASON)) m.season = static_cast<int>(*v);
    if (auto v = colInt64(st, COL_EPISODE)) m.episode = static_cast<int>(*v);
    if (auto v = colInt64(st, COL_YEAR)) m.year = static_cast<int>(*v);
    m.videoHeight = colInt64Or(st, COL_VIDEO_HEIGHT, 0);
    m.bitrate = colInt64Or(st, COL_BITRATE, 0);
    m.duration = colDouble(st, COL_DURATION);
    m.videoCodec = colText(st, COL_VIDEO_CODEC);
    m.audioLangs = colText(st, COL_AUDIO_LANGS);
    m.subLangs = colText(st, COL_SUB_LANGS);
    m.qualityScore = colDouble(st, COL_QUALITY_SCORE);
    m.quickHash = colText(st, COL_QUICK_HASH);
    m.parseSource = colText(st, COL_PARSE_SOURCE);
    m.parseConfidence = colDouble(st, COL_PARSE_CONFIDENCE);
    m.tvdbId = colInt64(st, COL_TVDB_ID);
    m.tmdbId = colInt64(st, COL_TMDB_ID);
    m.officialName = colText(st, COL_OFFICIAL_NAME);
    if (auto v = colInt64(st, COL_OFFICIAL_YEAR)) m.officialYear = static_cast<int>(*v);
    m.episodeName = colText(st, COL_EPISODE_NAME);
    m.status = colText(st, COL_STATUS);
    m.targetPath = colText(st, COL_TARGET_PATH);
    m.quarantineReason = colText(st, COL_QUARANTINE_REASON);
    m.reviewReason = colText(st, COL_REVIEW_REASON);
    m.updatedAt = colText(st, COL_UPDATED_AT);
    m.sourceKind = colText(st, COL_SOURCE_KIND);
    if (m.sourceKind.empty()) m.sourceKind = L"source";
    m.videoProfile = colText(st, COL_VIDEO_PROFILE);
    m.videoLevel = static_cast<int>(colInt64Or(st, COL_VIDEO_LEVEL, 0));
    m.videoHdr = colText(st, COL_VIDEO_HDR);
    m.audioTracks = colText(st, COL_AUDIO_TRACKS);
    m.subTracks = colText(st, COL_SUB_TRACKS);
    m.videoPixFmt = colText(st, COL_VIDEO_PIX_FMT);
    return m;
}

Database::Database() = default;

Database::~Database() { close(); }

Database::StmtGuard::~StmtGuard() {
    if (stmt) sqlite3_finalize(stmt);
}

bool Database::open(const std::wstring& path, std::wstring* errorOut) {
    std::error_code ec;
    const std::filesystem::path p(path);
    if (p.has_parent_path())
        std::filesystem::create_directories(p.parent_path(), ec);
    const int rc = sqlite3_open16(path.c_str(), &db_);
    if (rc != SQLITE_OK) {
        if (errorOut) *errorOut = L"sqlite3_open failed: " +
            wideFromUtf8(sqlite3_errmsg(db_) ? sqlite3_errmsg(db_) : "?");
        close();
        return false;
    }
    sqlite3_busy_timeout(db_, 8000);
    sqlite3_exec(db_, "PRAGMA journal_mode=WAL;", nullptr, nullptr, nullptr);
    sqlite3_exec(db_, "PRAGMA foreign_keys=ON;", nullptr, nullptr, nullptr);
    return true;
}

void Database::close() {
    if (db_) {
        sqlite3_close(db_);
        db_ = nullptr;
    }
}

// Adds any media_files column that an older database does not have yet.
static bool migrateColumns(sqlite3* db, std::wstring* errorOut) {
    std::set<std::string> have;
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db, "PRAGMA table_info(media_files)", -1, &st, nullptr) != SQLITE_OK) {
        if (errorOut) *errorOut = wideFromUtf8(sqlite3_errmsg(db));
        return false;
    }
    while (sqlite3_step(st) == SQLITE_ROW) {
        const unsigned char* name = sqlite3_column_text(st, 1);
        if (name) have.insert(reinterpret_cast<const char*>(name));
    }
    sqlite3_finalize(st);

    for (const auto& col : kAddedColumns) {
        if (have.count(col.name)) continue;
        const std::string sql =
            std::string("ALTER TABLE media_files ADD COLUMN ") + col.ddl + ";";
        char* msg = nullptr;
        if (sqlite3_exec(db, sql.c_str(), nullptr, nullptr, &msg) != SQLITE_OK) {
            if (errorOut) *errorOut = L"schema upgrade failed: " +
                                      wideFromUtf8(msg ? msg : sqlite3_errmsg(db));
            if (msg) sqlite3_free(msg);
            return false;
        }
    }
    return true;
}

bool Database::initSchema(std::wstring* errorOut) {
    // The index on source_kind is created only after the upgrade, because on a
    // pre-0.5 database that column does not exist when kSchemaSql runs.
    if (!exec(kSchemaSql, errorOut)) return false;
    if (!migrateColumns(db_, errorOut)) return false;
    return exec("CREATE INDEX IF NOT EXISTS idx_media_source ON media_files(source_kind);",
                errorOut);
}

bool Database::prepare(const std::string& sql, sqlite3_stmt** stmt, std::wstring* errorOut) {
    const int rc = sqlite3_prepare_v2(db_, sql.c_str(), -1, stmt, nullptr);
    if (rc != SQLITE_OK) {
        if (errorOut) *errorOut = wideFromUtf8(sqlite3_errmsg(db_));
        return false;
    }
    return true;
}

void Database::bindAll(sqlite3_stmt* st, const std::vector<SqlValue>& params) {
    for (size_t i = 0; i < params.size(); ++i) {
        const int idx = static_cast<int>(i) + 1;
        const SqlValue& v = params[i];
        switch (v.kind) {
            case SqlValue::Kind::Null: sqlite3_bind_null(st, idx); break;
            case SqlValue::Kind::Int:  sqlite3_bind_int64(st, idx, v.i); break;
            case SqlValue::Kind::Real: sqlite3_bind_double(st, idx, v.r); break;
            case SqlValue::Kind::Text: {
                const std::string u8 = utf8FromWide(v.s);
                sqlite3_bind_text(st, idx, u8.data(),
                                  static_cast<int>(u8.size()), SQLITE_TRANSIENT);
                break;
            }
        }
    }
}

bool Database::exec(const std::string& sql, std::wstring* errorOut) {
    char* err = nullptr;
    const int rc = sqlite3_exec(db_, sql.c_str(), nullptr, nullptr, &err);
    if (rc != SQLITE_OK) {
        if (errorOut && err) *errorOut = wideFromUtf8(err);
        if (err) sqlite3_free(err);
        return false;
    }
    return true;
}

bool Database::run(const std::string& sql, const std::vector<SqlValue>& params,
                   std::wstring* errorOut) {
    StmtGuard g;
    if (!prepare(sql, &g.stmt, errorOut)) return false;
    bindAll(g.stmt, params);
    const int rc = sqlite3_step(g.stmt);
    if (rc != SQLITE_DONE && rc != SQLITE_ROW) {
        if (errorOut) *errorOut = wideFromUtf8(sqlite3_errmsg(db_));
        return false;
    }
    return true;
}

std::vector<MediaFile> Database::getFiles(const std::string& where,
                                          const std::vector<SqlValue>& params) {
    std::vector<MediaFile> out;
    const std::string sql = "SELECT * FROM media_files WHERE " + where + " ORDER BY id";
    StmtGuard g;
    if (!prepare(sql, &g.stmt, nullptr)) return out;
    bindAll(g.stmt, params);
    while (sqlite3_step(g.stmt) == SQLITE_ROW)
        out.push_back(rowToMediaFile(g.stmt));
    return out;
}

bool Database::getFileById(long long id, MediaFile& out) {
    StmtGuard g;
    if (!prepare("SELECT * FROM media_files WHERE id = ?", &g.stmt, nullptr)) return false;
    sqlite3_bind_int64(g.stmt, 1, id);
    if (sqlite3_step(g.stmt) != SQLITE_ROW) return false;
    out = rowToMediaFile(g.stmt);
    return true;
}

std::optional<long long> Database::findFileByPath(const std::wstring& path) {
    StmtGuard g;
    if (!prepare("SELECT id FROM media_files WHERE file_path = ?", &g.stmt, nullptr))
        return std::nullopt;
    const std::string u8 = utf8FromWide(path);
    sqlite3_bind_text(g.stmt, 1, u8.data(), static_cast<int>(u8.size()), SQLITE_TRANSIENT);
    if (sqlite3_step(g.stmt) != SQLITE_ROW) return std::nullopt;
    return sqlite3_column_int64(g.stmt, 0);
}

long long Database::upsertScannedFile(const ScanRecord& rec) {
    // Values shared by the UPDATE SET list and the INSERT column list, in the
    // same order (file_path, source_kind and updated_at handled separately).
    std::vector<SqlValue> common = {
        SqlValue::fromStr(rec.driveRoot),
        SqlValue::of(rec.fileSize), SqlValue::of(rec.fileMtime),
        SqlValue::of(rec.mediaType), SqlValue::fromStr(rec.parsedTitle),
        SqlValue::fromOptInt(rec.season), SqlValue::fromOptInt(rec.episode),
        SqlValue::fromOptInt(rec.year), SqlValue::of(rec.videoHeight),
        SqlValue::of(rec.bitrate), SqlValue::of(rec.duration),
        SqlValue::fromStr(rec.videoCodec), SqlValue::fromStr(rec.audioLangs),
        SqlValue::fromStr(rec.subLangs), SqlValue::of(rec.qualityScore),
        SqlValue::fromStr(rec.quickHash), SqlValue::fromStr(rec.parseSource),
        SqlValue::of(rec.parseConfidence), SqlValue::of(rec.status),
        SqlValue::fromStr(rec.quarantineReason),
        SqlValue::fromStr(rec.videoProfile), SqlValue::of(rec.videoLevel),
        SqlValue::fromStr(rec.videoHdr), SqlValue::fromStr(rec.audioTracks),
        SqlValue::fromStr(rec.subTracks), SqlValue::fromStr(rec.videoPixFmt),
    };
    const std::wstring kind = rec.sourceKind.empty() ? L"source" : rec.sourceKind;
    // Update first (file_path is unique); insert when nothing matched.
    auto updParams = common;
    // A row already marked as curated Plex content stays curated even if the
    // same path is later reached through an ordinary source drive.
    updParams.emplace_back(SqlValue::of(kind));
    updParams.emplace_back(SqlValue::of(kind));
    updParams.emplace_back(SqlValue::of(wideFromUtf8(nowIso())));
    updParams.emplace_back(SqlValue::of(rec.filePath));
    if (!run("UPDATE media_files SET drive_root=?, file_size=?, file_mtime=?,"
             " media_type=?, parsed_title=?, season=?, episode=?, year=?,"
             " video_height=?, bitrate=?, duration=?, video_codec=?, audio_langs=?,"
             " sub_langs=?, quality_score=?, quick_hash=?, parse_source=?,"
             " parse_confidence=?, status=?, quarantine_reason=?,"
             " video_profile=?, video_level=?, video_hdr=?, audio_tracks=?,"
             " sub_tracks=?, video_pix_fmt=?,"
             " source_kind=CASE WHEN source_kind='plex' AND ?<>'plex'"
             " THEN 'plex' ELSE ? END, updated_at=?"
             " WHERE file_path = ?", updParams, nullptr)) {
        return 0;
    }
    if (sqlite3_changes(db_) > 0) {
        if (auto id = findFileByPath(rec.filePath)) return *id;
        return 0;
    }
    std::vector<SqlValue> insParams;
    insParams.emplace_back(SqlValue::of(rec.filePath));
    insParams.insert(insParams.end(), common.begin(), common.end());
    insParams.emplace_back(SqlValue::of(kind));
    insParams.emplace_back(SqlValue::of(wideFromUtf8(nowIso())));
    if (!run("INSERT INTO media_files (file_path, drive_root, file_size,"
             " file_mtime, media_type, parsed_title, season, episode, year,"
             " video_height, bitrate, duration, video_codec, audio_langs,"
             " sub_langs, quality_score, quick_hash, parse_source,"
             " parse_confidence, status, quarantine_reason,"
             " video_profile, video_level, video_hdr, audio_tracks, sub_tracks,"
             " video_pix_fmt, source_kind, updated_at)"
             " VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?,"
             " ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)", insParams, nullptr)) {
        return 0;
    }
    return static_cast<long long>(sqlite3_last_insert_rowid(db_));
}

bool Database::updateFile(long long id,
                          const std::vector<std::pair<std::string, SqlValue>>& fields) {
    if (fields.empty()) return true;
    std::string sets;
    std::vector<SqlValue> params;
    for (const auto& [name, value] : fields) {
        if (!sets.empty()) sets += ", ";
        sets += name + " = ?";
        params.push_back(value);
    }
    sets += ", updated_at = ?";
    params.push_back(SqlValue::of(wideFromUtf8(nowIso())));
    params.push_back(SqlValue::of(id));
    return run("UPDATE media_files SET " + sets + " WHERE id = ?", params, nullptr);
}

bool Database::updateFileStatus(long long id, const std::wstring& newStatus) {
    return updateFile(id, { {"status", SqlValue::of(newStatus)} });
}

bool Database::logAction(const std::wstring& script, const std::wstring& mode,
                         const std::wstring& action, const std::wstring& filePath,
                         const std::wstring& detail, bool success) {
    return run("INSERT INTO actions_log (timestamp, script, mode, action,"
               " file_path, detail, success) VALUES (?, ?, ?, ?, ?, ?, ?)",
               { SqlValue::of(wideFromUtf8(nowIso())), SqlValue::of(script),
                 SqlValue::of(mode), SqlValue::of(action), SqlValue::of(filePath),
                 SqlValue::of(detail), SqlValue::of(success ? 1LL : 0LL) },
               nullptr);
}

std::vector<ActionRow> Database::recentActions(int limit) {
    std::vector<ActionRow> out;
    StmtGuard g;
    if (!prepare("SELECT timestamp, script, mode, action, file_path, detail,"
                 " success FROM actions_log ORDER BY id DESC LIMIT ?",
                 &g.stmt, nullptr))
        return out;
    sqlite3_bind_int(g.stmt, 1, limit);
    while (sqlite3_step(g.stmt) == SQLITE_ROW) {
        ActionRow r;
        r.timestamp = colText(g.stmt, 0);
        r.script = colText(g.stmt, 1);
        r.mode = colText(g.stmt, 2);
        r.action = colText(g.stmt, 3);
        r.filePath = colText(g.stmt, 4);
        r.detail = colText(g.stmt, 5);
        r.success = sqlite3_column_int(g.stmt, 6) != 0;
        out.push_back(std::move(r));
    }
    return out;
}

bool Database::llmCacheGet(const std::wstring& filename, std::wstring& jsonOut) {
    StmtGuard g;
    if (!prepare("SELECT result_json FROM llm_cache WHERE filename = ?",
                 &g.stmt, nullptr))
        return false;
    const std::string u8 = utf8FromWide(filename);
    sqlite3_bind_text(g.stmt, 1, u8.data(), static_cast<int>(u8.size()), SQLITE_TRANSIENT);
    if (sqlite3_step(g.stmt) != SQLITE_ROW) return false;
    jsonOut = colText(g.stmt, 0);
    return true;
}

void Database::llmCachePut(const std::wstring& filename, const std::wstring& resultJson) {
    run("INSERT OR REPLACE INTO llm_cache (filename, result_json, created_at)"
        " VALUES (?, ?, ?)",
        { SqlValue::of(filename), SqlValue::of(resultJson),
          SqlValue::of(wideFromUtf8(nowIso())) }, nullptr);
}

bool Database::tvdbSeriesEngGet(long long seriesId, std::wstring& engName,
                                std::vector<std::wstring>& aliasesOut) {
    StmtGuard g;
    if (!prepare("SELECT eng_name, eng_aliases FROM tvdb_series_eng_cache"
                 " WHERE series_id = ?", &g.stmt, nullptr))
        return false;
    sqlite3_bind_int64(g.stmt, 1, seriesId);
    if (sqlite3_step(g.stmt) != SQLITE_ROW) return false;
    engName = colText(g.stmt, 0);
    aliasesOut.clear();
    const std::wstring aliases = colText(g.stmt, 1); // stored as JSON array string
    try {
        const json arr = json::parse(utf8FromWide(aliases));
        if (arr.is_array())
            for (const auto& a : arr)
                if (a.is_string()) aliasesOut.push_back(wideFromUtf8(a.get<std::string>()));
    } catch (const json::exception&) { /* corrupt cache entry: treat as no aliases */ }
    return true;
}

void Database::tvdbSeriesEngPut(long long seriesId, const std::wstring& engName,
                                const std::vector<std::wstring>& aliases) {
    // Store aliases as a JSON array of strings (same encoding as the Python version).
    json arr = json::array();
    for (const auto& a : aliases) arr.push_back(utf8FromWide(a));
    run("INSERT OR REPLACE INTO tvdb_series_eng_cache (series_id, eng_name,"
        " eng_aliases, created_at) VALUES (?, ?, ?, ?)",
        { SqlValue::of(seriesId), SqlValue::fromStr(engName),
          SqlValue::of(wideFromUtf8(arr.dump())),
          SqlValue::of(wideFromUtf8(nowIso())) }, nullptr);
}

bool Database::tvdbEpisodeEngGet(long long episodeId, std::wstring& engName) {
    StmtGuard g;
    if (!prepare("SELECT eng_name FROM tvdb_ep_cache WHERE episode_id = ?",
                 &g.stmt, nullptr))
        return false;
    sqlite3_bind_int64(g.stmt, 1, episodeId);
    if (sqlite3_step(g.stmt) != SQLITE_ROW) return false;
    engName = colText(g.stmt, 0);
    return true;
}

void Database::tvdbEpisodeEngPut(long long episodeId, const std::wstring& engName) {
    run("INSERT OR REPLACE INTO tvdb_ep_cache (episode_id, eng_name, created_at)"
        " VALUES (?, ?, ?)",
        { SqlValue::of(episodeId), SqlValue::fromStr(engName),
          SqlValue::of(wideFromUtf8(nowIso())) }, nullptr);
}

bool Database::tmdbGenreGet(const std::wstring& key, int& isAnime, std::wstring& genresOut) {
    StmtGuard g;
    if (!prepare("SELECT is_anime, genre_text FROM tmdb_genre_cache WHERE media_key = ?",
                 &g.stmt, nullptr))
        return false;
    sqlite3_bind_text(g.stmt, 1, utf8FromWide(key).data(), -1, SQLITE_TRANSIENT);
    if (sqlite3_step(g.stmt) != SQLITE_ROW) return false;
    isAnime = sqlite3_column_type(g.stmt, 0) == SQLITE_NULL
                  ? -1 : sqlite3_column_int(g.stmt, 0);
    genresOut = colText(g.stmt, 1);
    return true;
}

void Database::tmdbGenrePut(const std::wstring& key, int isAnime, const std::wstring& genres) {
    run("INSERT OR REPLACE INTO tmdb_genre_cache (media_key, is_anime, genre_text, created_at)"
        " VALUES (?, ?, ?, ?)",
        { SqlValue::of(key), isAnime < 0 ? SqlValue::null() : SqlValue::of(isAnime),
          SqlValue::fromStr(genres), SqlValue::of(wideFromUtf8(nowIso())) }, nullptr);
}

long long Database::countFiles() {
    StmtGuard g;
    if (!prepare("SELECT COUNT(*) FROM media_files", &g.stmt, nullptr)) return 0;
    if (sqlite3_step(g.stmt) != SQLITE_ROW) return 0;
    return sqlite3_column_int64(g.stmt, 0);
}

std::vector<std::pair<std::wstring, long long>> Database::summaryByTypeAndStatus() {
    std::vector<std::pair<std::wstring, long long>> out;
    StmtGuard g;
    if (!prepare("SELECT media_type, status, COUNT(*) FROM media_files"
                 " GROUP BY media_type, status ORDER BY media_type, status",
                 &g.stmt, nullptr))
        return out;
    while (sqlite3_step(g.stmt) == SQLITE_ROW) {
        const std::wstring key = colText(g.stmt, 0) + L" / " + colText(g.stmt, 1);
        out.emplace_back(key, sqlite3_column_int64(g.stmt, 2));
    }
    return out;
}

std::vector<Database::PathRow> Database::allPathRows() {
    std::vector<PathRow> out;
    StmtGuard g;
    if (!prepare("SELECT id, file_path, drive_root, status, quick_hash, file_size"
                 " FROM media_files ORDER BY id", &g.stmt, nullptr))
        return out;
    while (sqlite3_step(g.stmt) == SQLITE_ROW) {
        PathRow r;
        r.id = sqlite3_column_int64(g.stmt, 0);
        r.path = colText(g.stmt, 1);
        r.root = colText(g.stmt, 2);
        r.status = colText(g.stmt, 3);
        r.hash = colText(g.stmt, 4);
        r.size = sqlite3_column_int64(g.stmt, 5);
        out.push_back(std::move(r));
    }
    return out;
}

bool Database::setFilePath(long long id, const std::wstring& path,
                           const std::wstring& root) {
    return run("UPDATE media_files SET file_path=?, drive_root=?, updated_at=? WHERE id=?",
               { SqlValue::of(path), SqlValue::of(root),
                 SqlValue::of(wideFromUtf8(nowIso())), SqlValue::of(id) }, nullptr);
}

bool Database::deleteFileRow(long long id) {
    return run("DELETE FROM media_files WHERE id=?", { SqlValue::of(id) }, nullptr);
}

} // namespace mo
