#include "core/Database.h"

#include <nlohmann/json.hpp>
#include <sqlite3/sqlite3.h>

#include <filesystem>
#include <set>
#include <string>
#include <tuple>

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
        -- Staged proposals (0.8): one row per proposed file-system change, so a
        -- plan can be looked at, trimmed row by row, and applied later. Rows are
        -- replaced when their job runs again.
        CREATE TABLE IF NOT EXISTS plan_actions (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            script TEXT,
            action TEXT,
            source_path TEXT,
            file_id INTEGER,
            bytes INTEGER,
            dest_dir TEXT,
            new_name TEXT,
            reason TEXT,
            group_key TEXT,
            media_type TEXT,
            finding TEXT,
            status TEXT,
            detail TEXT,
            staged_at TEXT,
            applied_at TEXT,
            fields_json TEXT
        );
        -- Durable exclusions: the user said this change is not wanted. Keyed by
        -- action + source path (not by script) and kept outside plan_actions, so
        -- it outlives the plan it came from and suppresses that change in every
        -- later run.
        CREATE TABLE IF NOT EXISTS plan_exclusions (
            action TEXT,
            source_path TEXT,
            script TEXT,
            note TEXT,
            created_at TEXT,
            PRIMARY KEY (action, source_path)
        );
        -- Split-file encodes (0.17): one row per file that holds two or three
        -- episodes, with the cut bounds worked out for it, and one row per
        -- planned per-episode output. The chunk rows are the encode job's work
        -- list and its resume record: a chunk that is `done` is never encoded
        -- again, which is what makes a batch of 1,700 encodes survivable across
        -- a reboot. See core/SplitFiles.h.
        CREATE TABLE IF NOT EXISTS split_sources (
            source_path TEXT PRIMARY KEY,
            file_id INTEGER,
            series_query TEXT,
            tvdb_series TEXT,
            tvdb_id INTEGER,
            prefix TEXT,
            out_dir TEXT,
            detect_status TEXT,
            notes TEXT,
            year INTEGER,
            season INTEGER,
            ep_first INTEGER,
            ep_last INTEGER,
            parts INTEGER,
            duration REAL,
            bounds TEXT,
            lengths TEXT,
            planned_at TEXT,
            updated_at TEXT
        );
        CREATE TABLE IF NOT EXISTS split_chunks (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            source_path TEXT NOT NULL,
            which INTEGER NOT NULL,
            season INTEGER,
            episode INTEGER,
            title TEXT,
            out_path TEXT,
            status TEXT,
            note TEXT,
            log_path TEXT,
            start_sec REAL,
            stop_sec REAL,
            length_sec REAL,
            measured REAL,
            encode_seconds REAL,
            planned_at TEXT,
            updated_at TEXT,
            UNIQUE (source_path, which)
        );
        CREATE INDEX IF NOT EXISTS idx_media_status ON media_files(status);
        CREATE INDEX IF NOT EXISTS idx_media_type ON media_files(media_type);
        CREATE INDEX IF NOT EXISTS idx_media_path ON media_files(file_path);
        CREATE INDEX IF NOT EXISTS idx_plan_script ON plan_actions(script, status);
        CREATE INDEX IF NOT EXISTS idx_plan_path ON plan_actions(source_path);
        CREATE INDEX IF NOT EXISTS idx_split_chunk_status ON split_chunks(status);
        CREATE INDEX IF NOT EXISTS idx_split_chunk_out ON split_chunks(out_path);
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

// Same rule for the table introduced in 0.8: presence of the column is the test,
// so a database that already has plan_actions from an earlier 0.8 build picks up
// anything a later build adds to it.
static const AddedColumn kPlanActionColumns[] = {
    { "fields_json", "fields_json TEXT" },
    // 0.19: the staged plan shows the same columns as the report that staged it, so
    // it needs the file's media type and the job's own explanation of it. `finding`
    // is what the rule saw; `detail`, which is older, is what happened on release.
    { "media_type", "media_type TEXT" },
    { "finding", "finding TEXT" },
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

// Adds any column an older database does not have yet. Column presence, not a
// version number, is the test.
static bool migrateColumns(sqlite3* db, const char* table,
                           const AddedColumn* cols, size_t count,
                           std::wstring* errorOut) {
    std::set<std::string> have;
    sqlite3_stmt* st = nullptr;
    const std::string pragma = std::string("PRAGMA table_info(") + table + ")";
    if (sqlite3_prepare_v2(db, pragma.c_str(), -1, &st, nullptr) != SQLITE_OK) {
        if (errorOut) *errorOut = wideFromUtf8(sqlite3_errmsg(db));
        return false;
    }
    while (sqlite3_step(st) == SQLITE_ROW) {
        const unsigned char* name = sqlite3_column_text(st, 1);
        if (name) have.insert(reinterpret_cast<const char*>(name));
    }
    sqlite3_finalize(st);

    for (size_t i = 0; i < count; ++i) {
        const AddedColumn& col = cols[i];
        if (have.count(col.name)) continue;
        const std::string sql =
            std::string("ALTER TABLE ") + table + " ADD COLUMN " + col.ddl + ";";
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
    if (!migrateColumns(db_, "media_files", kAddedColumns,
                        sizeof(kAddedColumns) / sizeof(kAddedColumns[0]), errorOut))
        return false;
    if (!migrateColumns(db_, "plan_actions", kPlanActionColumns,
                        sizeof(kPlanActionColumns) / sizeof(kPlanActionColumns[0]),
                        errorOut))
        return false;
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

// ---------------------------------------------------------------- plan_actions
//
// The plan is rewritten whole by the job that owns it, in one transaction: a
// half-written plan would be a list of half-decided file moves, which is exactly
// what this table exists to avoid. Rows already `done` are carried over, so the
// record of what a plan already released survives the next planning run.

bool Database::replacePlanActions(const std::wstring& script,
                                 const std::vector<PlanAction>& actions,
                                 std::wstring* errorOut) {
    if (!db_) return false;
    std::set<std::wstring> doneKeys, excludedKeys;
    {
        StmtGuard g;
        if (!prepare("SELECT action, source_path FROM plan_actions"
                     " WHERE script = ? AND status = 'done'", &g.stmt, errorOut))
            return false;
        sqlite3_bind_text(g.stmt, 1, utf8FromWide(script).c_str(), -1, SQLITE_TRANSIENT);
        while (sqlite3_step(g.stmt) == SQLITE_ROW)
            doneKeys.insert(colText(g.stmt, 0) + L"\x1f" + colText(g.stmt, 1));
    }
    {
        StmtGuard g;
        if (!prepare("SELECT action, source_path FROM plan_exclusions", &g.stmt, errorOut))
            return false;
        while (sqlite3_step(g.stmt) == SQLITE_ROW)
            excludedKeys.insert(colText(g.stmt, 0) + L"\x1f" + colText(g.stmt, 1));
    }

    if (!exec("BEGIN", errorOut)) return false;
    bool ok = true;
    // Only this script's not-yet-released rows: another job's pending plan is not
    // ours to erase, and the dashboard counts them together.
    if (run("DELETE FROM plan_actions WHERE script = ? AND status != 'done'",
            { SqlValue::of(script) }, errorOut)) {
        sqlite3_stmt* ins = nullptr;
        if (prepare("INSERT INTO plan_actions (script, action, source_path, file_id,"
                    " bytes, dest_dir, new_name, reason, group_key, status, detail,"
                    " staged_at, applied_at, fields_json, media_type, finding)"
                    " VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)",
                    &ins, errorOut)) {
            const std::string staged = nowIso();
            int carried = 0, dropped = 0;
            for (const auto& a : actions) {
                const std::wstring key = a.action + L"\x1f" + a.sourcePath;
                if (excludedKeys.count(key)) { ++dropped; continue; }   // user said no
                PlanAction out = a;
                if (doneKeys.count(key)) { ++carried; continue; }   // already applied
                if (out.status.empty()) out.status = L"pending";
                bindAll(ins, {
                    SqlValue::of(script), SqlValue::of(out.action),
                    SqlValue::of(out.sourcePath), SqlValue::of(out.fileId),
                    SqlValue::of(out.bytes), SqlValue::fromStr(out.destDir),
                    SqlValue::fromStr(out.newName), SqlValue::fromStr(out.reason),
                    SqlValue::fromStr(out.groupKey), SqlValue::of(out.status),
                    SqlValue::fromStr(out.detail),
                    SqlValue::of(wideFromUtf8(staged)), SqlValue::fromStr(out.appliedAt),
                    SqlValue::fromStr(out.fieldsJson),
                    SqlValue::fromStr(out.mediaType), SqlValue::fromStr(out.finding),
                });
                if (sqlite3_step(ins) != SQLITE_DONE) ok = false;
                sqlite3_reset(ins);
            }
            sqlite3_finalize(ins);
            if (errorOut && !ok) *errorOut = L"a plan row could not be stored";
            (void)carried; (void)dropped;   // the caller logs these numbers
        } else {
            ok = false;
        }
    } else {
        ok = false;
    }
    if (!ok) { exec("ROLLBACK"); return false; }
    return exec("COMMIT", errorOut);
}

static std::vector<PlanAction> readPlanActions(sqlite3_stmt* st) {
    std::vector<PlanAction> out;
    while (sqlite3_step(st) == SQLITE_ROW) {
        PlanAction a;
        a.id = sqlite3_column_int64(st, 0);
        a.script = colText(st, 1);
        a.action = colText(st, 2);
        a.sourcePath = colText(st, 3);
        a.fileId = colInt64Or(st, 4, 0);
        a.bytes = colInt64Or(st, 5, 0);
        a.destDir = colText(st, 6);
        a.newName = colText(st, 7);
        a.reason = colText(st, 8);
        a.groupKey = colText(st, 9);
        a.status = colText(st, 10);
        a.detail = colText(st, 11);
        a.stagedAt = colText(st, 12);
        a.appliedAt = colText(st, 13);
        a.fieldsJson = colText(st, 14);
        a.mediaType = colText(st, 15);
        a.finding = colText(st, 16);
        out.push_back(std::move(a));
    }
    return out;
}

std::vector<PlanAction> Database::planActions(const std::wstring& script,
                                              const std::wstring& statusFilter) {
    std::vector<PlanAction> out;
    if (!db_) return out;
    std::string sql = "SELECT id, script, action, source_path, file_id, bytes, dest_dir,"
                      " new_name, reason, group_key, status, detail, staged_at, applied_at,"
                      " fields_json, media_type, finding"
                      " FROM plan_actions WHERE 1=1";
    std::vector<SqlValue> params;
    if (!script.empty()) { sql += " AND script = ?"; params.push_back(SqlValue::of(script)); }
    if (!statusFilter.empty()) { sql += " AND status = ?"; params.push_back(SqlValue::of(statusFilter)); }
    // Insertion order: a season-directory rename is staged before that season's
    // moves, and releasing the plan has to keep that order.
    sql += " ORDER BY id";
    StmtGuard g;
    if (!prepare(sql, &g.stmt, nullptr)) return out;
    bindAll(g.stmt, params);
    return readPlanActions(g.stmt);
}

std::vector<std::wstring> Database::planExclusionKeys() {
    std::vector<std::wstring> out;
    StmtGuard g;
    if (!prepare("SELECT action, source_path FROM plan_exclusions", &g.stmt, nullptr))
        return out;
    while (sqlite3_step(g.stmt) == SQLITE_ROW)
        out.push_back(colText(g.stmt, 0) + L"\x1f" + colText(g.stmt, 1));
    return out;
}

long long Database::planActionCount(const std::wstring& statusFilter) {
    if (!db_) return 0;
    StmtGuard g;
    std::string sql = "SELECT count(*) FROM plan_actions";
    std::vector<SqlValue> params;
    if (!statusFilter.empty()) { sql += " WHERE status = ?"; params.push_back(SqlValue::of(statusFilter)); }
    if (!prepare(sql, &g.stmt, nullptr)) return 0;
    bindAll(g.stmt, params);
    return sqlite3_step(g.stmt) == SQLITE_ROW ? sqlite3_column_int64(g.stmt, 0) : 0;
}

std::vector<Database::PlanTally> Database::planTallies() {
    std::vector<PlanTally> out;
    StmtGuard g;
    if (!prepare("SELECT script, action, status, count(*), coalesce(sum(bytes), 0)"
                 " FROM plan_actions GROUP BY script, action, status"
                 " ORDER BY script, count(*) DESC", &g.stmt, nullptr))
        return out;
    while (sqlite3_step(g.stmt) == SQLITE_ROW) {
        PlanTally t;
        t.script = colText(g.stmt, 0);
        t.action = colText(g.stmt, 1);
        t.status = colText(g.stmt, 2);
        t.count = sqlite3_column_int64(g.stmt, 3);
        t.bytes = sqlite3_column_int64(g.stmt, 4);
        out.push_back(std::move(t));
    }
    return out;
}

std::vector<std::pair<std::wstring, long long>> Database::planDestinations(
        const std::wstring& script) {
    std::vector<std::pair<std::wstring, long long>> out;
    StmtGuard g;
    std::string sql = "SELECT coalesce(dest_dir, ''), count(*) FROM plan_actions"
                      " WHERE dest_dir IS NOT NULL AND dest_dir != ''";
    std::vector<SqlValue> params;
    if (!script.empty()) { sql += " AND script = ?"; params.push_back(SqlValue::of(script)); }
    sql += " GROUP BY coalesce(dest_dir, '') ORDER BY count(*) DESC LIMIT 8";
    if (!prepare(sql, &g.stmt, nullptr)) return out;
    bindAll(g.stmt, params);
    while (sqlite3_step(g.stmt) == SQLITE_ROW)
        out.emplace_back(colText(g.stmt, 0), sqlite3_column_int64(g.stmt, 1));
    return out;
}

bool Database::setPlanActionStatus(long long id, const std::wstring& status,
                                   const std::wstring& detail) {
    return run("UPDATE plan_actions SET status = ?, detail = ?,"
               " applied_at = CASE WHEN ? = 'pending' THEN applied_at ELSE ? END"
               " WHERE id = ?",
               { SqlValue::of(status), SqlValue::fromStr(detail), SqlValue::of(status),
                 SqlValue::of(wideFromUtf8(nowIso())), SqlValue::of(id) });
}

bool Database::setPlanActionDetail(long long id, const std::wstring& detail) {
    return run("UPDATE plan_actions SET detail = ? WHERE id = ?",
               { SqlValue::fromStr(detail), SqlValue::of(id) });
}

bool Database::deletePlanAction(long long id) {
    return run("DELETE FROM plan_actions WHERE id = ?", { SqlValue::of(id) });
}

long long Database::deletePlanActionByKey(const std::wstring& action,
                                          const std::wstring& sourcePath) {
    if (!run("DELETE FROM plan_actions WHERE action = ? AND source_path = ?",
             { SqlValue::of(action), SqlValue::of(sourcePath) }))
        return -1;
    return sqlite3_changes(db_);
}

long long Database::clearPlanActions(const std::wstring& script,
                                     const std::wstring& status) {
    if (!db_) return -1;
    std::string sql = "DELETE FROM plan_actions WHERE 1";
    std::vector<SqlValue> params;
    if (!script.empty()) { sql += " AND script = ?"; params.push_back(SqlValue::of(script)); }
    if (!status.empty()) { sql += " AND status = ?"; params.push_back(SqlValue::of(status)); }
    if (!run(sql, params)) return -1;
    return sqlite3_changes(db_);
}

bool Database::planActionById(long long id, PlanAction& out) {
    StmtGuard g;
    if (!prepare("SELECT id, script, action, source_path, file_id, bytes, dest_dir,"
                 " new_name, reason, group_key, status, detail, staged_at, applied_at,"
                 " fields_json, media_type, finding FROM plan_actions WHERE id = ?",
                 &g.stmt, nullptr))
        return false;
    sqlite3_bind_int64(g.stmt, 1, id);
    // readPlanActions does the stepping: a second step here would skip the row.
    const std::vector<PlanAction> rows = readPlanActions(g.stmt);
    if (rows.empty()) return false;
    out = rows.front();
    return true;
}

long long Database::findPlanActionByPath(const std::wstring& script,
                                         const std::wstring& sourcePath) {
    StmtGuard g;
    if (!prepare("SELECT id FROM plan_actions WHERE script = ? AND source_path = ?"
                 " ORDER BY id DESC LIMIT 1", &g.stmt, nullptr))
        return -1;
    sqlite3_bind_text(g.stmt, 1, utf8FromWide(script).c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(g.stmt, 2, utf8FromWide(sourcePath).c_str(), -1, SQLITE_TRANSIENT);
    if (sqlite3_step(g.stmt) != SQLITE_ROW) return -1;
    return sqlite3_column_int64(g.stmt, 0);
}

// -------------------------------------------------------------- plan_exclusions

bool Database::addPlanExclusion(const std::wstring& action, const std::wstring& sourcePath,
                                const std::wstring& script, const std::wstring& note) {
    return run("INSERT OR REPLACE INTO plan_exclusions (action, source_path, script,"
               " note, created_at) VALUES (?,?,?,?,?)",
               { SqlValue::of(action), SqlValue::of(sourcePath), SqlValue::fromStr(script),
                 SqlValue::fromStr(note), SqlValue::of(wideFromUtf8(nowIso())) });
}

bool Database::clearPlanExclusion(const std::wstring& action, const std::wstring& sourcePath) {
    return run("DELETE FROM plan_exclusions WHERE action = ? AND source_path = ?",
               { SqlValue::of(action), SqlValue::of(sourcePath) });
}

void Database::clearPlanExclusions() { exec("DELETE FROM plan_exclusions"); }

std::vector<std::tuple<std::wstring, std::wstring, std::wstring, std::wstring>>
Database::planExclusions() {
    std::vector<std::tuple<std::wstring, std::wstring, std::wstring, std::wstring>> out;
    StmtGuard g;
    if (!prepare("SELECT action, source_path, script, created_at FROM plan_exclusions"
                 " ORDER BY created_at", &g.stmt, nullptr))
        return out;
    while (sqlite3_step(g.stmt) == SQLITE_ROW)
        out.emplace_back(colText(g.stmt, 0), colText(g.stmt, 1), colText(g.stmt, 2),
                         colText(g.stmt, 3));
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

long long Database::rebasePaths(const std::wstring& oldPrefix, const std::wstring& newPrefix) {
    if (oldPrefix.empty() || newPrefix.empty() || oldPrefix == newPrefix) return 0;
    // LIKE only answers for ASCII, and a drive letter or share name may be spelled
    // differently in the row than in the plan, so the prefix test is redone here.
    std::vector<std::pair<long long, std::wstring>> edits;
    // The row's drive_root is rebased the same way: it names the scan root the
    // file was found under, so a renamed directory has to be rewritten there too.
    std::vector<std::pair<long long, std::wstring>> roots;
    {
        StmtGuard g;
        if (!prepare("SELECT id, file_path, drive_root FROM media_files WHERE file_path LIKE ?",
                     &g.stmt, nullptr))
            return 0;
        sqlite3_bind_text(g.stmt, 1,
                          utf8FromWide(oldPrefix + L"%").c_str(), -1, SQLITE_TRANSIENT);
        while (sqlite3_step(g.stmt) == SQLITE_ROW) {
            const long long id = sqlite3_column_int64(g.stmt, 0);
            const std::wstring path = colText(g.stmt, 1);
            const std::wstring root = colText(g.stmt, 2);
            if (path.size() > oldPrefix.size() &&
                startsWith(path, oldPrefix)) {          // case-sensitive for non-ASCII hosts
                edits.emplace_back(id, newPrefix + path.substr(oldPrefix.size()));
                roots.emplace_back(id, startsWith(root, oldPrefix)
                                           ? newPrefix + root.substr(oldPrefix.size())
                                           : root);
            }
        }
    }
    long long done = 0;
    for (size_t i = 0; i < edits.size(); ++i) {
        const long long id = edits[i].first;
        const std::wstring& newPath = edits[i].second;
        std::wstring root;
        for (const auto& [rid, r] : roots)
            if (rid == id) { root = r; break; }
        if (run("UPDATE media_files SET file_path=?, drive_root=?, updated_at=? WHERE id=?",
                { SqlValue::of(newPath), SqlValue::of(root),
                  SqlValue::of(wideFromUtf8(nowIso())), SqlValue::of(id) }))
            ++done;
    }
    return done;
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

// ------------------------------------------------------------ split plan (0.17)
//
// Column order of the two split tables, shared by the SELECTs and the row
// readers below so a column cannot be read as its neighbour.
enum SplitSourceCol {
    SS_PATH = 0, SS_FILE_ID, SS_SERIES_QUERY, SS_TVDB_SERIES, SS_TVDB_ID,
    SS_PREFIX, SS_OUT_DIR, SS_DETECT_STATUS, SS_NOTES, SS_YEAR, SS_SEASON,
    SS_EP_FIRST, SS_EP_LAST, SS_PARTS, SS_DURATION, SS_BOUNDS, SS_LENGTHS,
    SS_PLANNED_AT, SS_UPDATED_AT, SS_COUNT
};
enum SplitChunkCol {
    SC_ID = 0, SC_SOURCE, SC_WHICH, SC_SEASON, SC_EPISODE, SC_TITLE, SC_OUT_PATH,
    SC_STATUS, SC_NOTE, SC_LOG_PATH, SC_START, SC_STOP, SC_LENGTH, SC_MEASURED,
    SC_ENCODE_SECONDS, SC_PLANNED_AT, SC_UPDATED_AT, SC_COUNT
};
static const char* const kSplitSourceColumns =
    "source_path, file_id, series_query, tvdb_series, tvdb_id, prefix, out_dir,"
    " detect_status, notes, year, season, ep_first, ep_last, parts, duration,"
    " bounds, lengths, planned_at, updated_at";
static const char* const kSplitChunkColumns =
    "id, source_path, which, season, episode, title, out_path, status, note,"
    " log_path, start_sec, stop_sec, length_sec, measured, encode_seconds,"
    " planned_at, updated_at";

static SplitSourceRow rowToSplitSource(sqlite3_stmt* st) {
    SplitSourceRow r;
    r.sourcePath = colText(st, SS_PATH);
    r.fileId = colInt64Or(st, SS_FILE_ID, 0);
    r.seriesQuery = colText(st, SS_SERIES_QUERY);
    r.tvdbSeries = colText(st, SS_TVDB_SERIES);
    r.tvdbId = colInt64Or(st, SS_TVDB_ID, 0);
    r.prefix = colText(st, SS_PREFIX);
    r.outDir = colText(st, SS_OUT_DIR);
    r.detectStatus = colText(st, SS_DETECT_STATUS);
    r.notes = colText(st, SS_NOTES);
    if (auto v = colInt64(st, SS_YEAR)) r.year = static_cast<int>(*v);
    r.season = static_cast<int>(colInt64Or(st, SS_SEASON, 0));
    r.epFirst = static_cast<int>(colInt64Or(st, SS_EP_FIRST, 0));
    r.epLast = static_cast<int>(colInt64Or(st, SS_EP_LAST, 0));
    r.parts = static_cast<int>(colInt64Or(st, SS_PARTS, 0));
    r.duration = colDouble(st, SS_DURATION);
    r.bounds = colText(st, SS_BOUNDS);
    r.lengths = colText(st, SS_LENGTHS);
    r.plannedAt = colText(st, SS_PLANNED_AT);
    r.updatedAt = colText(st, SS_UPDATED_AT);
    return r;
}

static SplitChunkRow rowToSplitChunk(sqlite3_stmt* st) {
    SplitChunkRow c;
    c.id = sqlite3_column_int64(st, SC_ID);
    c.sourcePath = colText(st, SC_SOURCE);
    c.which = static_cast<int>(colInt64Or(st, SC_WHICH, 1));
    c.season = static_cast<int>(colInt64Or(st, SC_SEASON, 0));
    c.episode = static_cast<int>(colInt64Or(st, SC_EPISODE, 0));
    c.title = colText(st, SC_TITLE);
    c.outPath = colText(st, SC_OUT_PATH);
    c.status = colText(st, SC_STATUS);
    c.note = colText(st, SC_NOTE);
    c.logPath = colText(st, SC_LOG_PATH);
    c.start = colDouble(st, SC_START);
    c.stop = colDouble(st, SC_STOP);
    c.length = colDouble(st, SC_LENGTH);
    if (sqlite3_column_type(st, SC_MEASURED) != SQLITE_NULL) {
        c.measured = colDouble(st, SC_MEASURED);
        c.hasMeasured = true;
    }
    c.encodeSeconds = colDouble(st, SC_ENCODE_SECONDS);
    c.plannedAt = colText(st, SC_PLANNED_AT);
    c.updatedAt = colText(st, SC_UPDATED_AT);
    return c;
}

static std::vector<SqlValue> splitChunkValues(const SplitChunkRow& c) {
    return {
        SqlValue::of(c.sourcePath), SqlValue::of(c.which),
        SqlValue::of(c.season), SqlValue::of(c.episode),
        SqlValue::fromStr(c.title), SqlValue::fromStr(c.outPath),
        SqlValue::fromStr(c.status), SqlValue::fromStr(c.note),
        SqlValue::fromStr(c.logPath),
        SqlValue::of(c.start), SqlValue::of(c.stop), SqlValue::of(c.length),
        c.hasMeasured ? SqlValue::of(c.measured) : SqlValue::null(),
        SqlValue::of(c.encodeSeconds),
        SqlValue::fromStr(c.plannedAt), SqlValue::fromStr(c.updatedAt),
    };
}

// "?,?,?" for a statement with that many parameters.
static std::string placeholders(int count) {
    std::string s;
    for (int i = 0; i < count; ++i) {
        if (i) s += ',';
        s += '?';
    }
    return s;
}

bool Database::upsertSplitSource(const SplitSourceRow& input, std::wstring* errorOut) {
    SplitSourceRow row = input;
    // A plan is dated whether or not the caller thought about it: the grid's
    // "planned" column and a re-run's reuse test both read these, and an empty
    // one would read as "never planned".
    if (row.plannedAt.empty()) row.plannedAt = wideFromUtf8(nowIso());
    if (row.updatedAt.empty()) row.updatedAt = wideFromUtf8(nowIso());
    const std::string sql = std::string("INSERT INTO split_sources (") + kSplitSourceColumns +
        ") VALUES (" + placeholders(19) + ")"
        " ON CONFLICT(source_path) DO UPDATE SET"
        "  file_id=excluded.file_id, series_query=excluded.series_query,"
        "  tvdb_series=excluded.tvdb_series, tvdb_id=excluded.tvdb_id,"
        "  prefix=excluded.prefix, out_dir=excluded.out_dir,"
        "  detect_status=excluded.detect_status, notes=excluded.notes,"
        "  year=excluded.year, season=excluded.season, ep_first=excluded.ep_first,"
        "  ep_last=excluded.ep_last, parts=excluded.parts, duration=excluded.duration,"
        "  bounds=excluded.bounds, lengths=excluded.lengths,"
        "  updated_at=excluded.updated_at";
    // planned_at is deliberately not updated: the first plan's date is what the
    // grid's "planned" column means.
    return run(sql, {
        SqlValue::of(row.sourcePath), SqlValue::of(row.fileId),
        SqlValue::fromStr(row.seriesQuery), SqlValue::fromStr(row.tvdbSeries),
        SqlValue::of(row.tvdbId), SqlValue::fromStr(row.prefix),
        SqlValue::fromStr(row.outDir), SqlValue::fromStr(row.detectStatus),
        SqlValue::fromStr(row.notes), SqlValue::fromOptInt(row.year),
        SqlValue::of(row.season), SqlValue::of(row.epFirst), SqlValue::of(row.epLast),
        SqlValue::of(row.parts), SqlValue::of(row.duration),
        SqlValue::fromStr(row.bounds), SqlValue::fromStr(row.lengths),
        SqlValue::fromStr(row.plannedAt), SqlValue::fromStr(row.updatedAt),
    }, errorOut);
}

bool Database::getSplitSource(const std::wstring& sourcePath, SplitSourceRow& out) {
    StmtGuard g;
    std::string sql = std::string("SELECT ") + kSplitSourceColumns +
                      " FROM split_sources WHERE source_path = ?";
    if (!prepare(sql, &g.stmt, nullptr)) return false;
    sqlite3_bind_text(g.stmt, 1, utf8FromWide(sourcePath).c_str(), -1, SQLITE_TRANSIENT);
    if (sqlite3_step(g.stmt) != SQLITE_ROW) return false;
    out = rowToSplitSource(g.stmt);
    return true;
}

std::vector<SplitSourceRow> Database::splitSources() {
    std::vector<SplitSourceRow> out;
    StmtGuard g;
    std::string sql = std::string("SELECT ") + kSplitSourceColumns +
                      " FROM split_sources ORDER BY series_query, source_path";
    if (!prepare(sql, &g.stmt, nullptr)) return out;
    while (sqlite3_step(g.stmt) == SQLITE_ROW) out.push_back(rowToSplitSource(g.stmt));
    return out;
}

bool Database::replaceSplitChunks(const std::wstring& sourcePath,
                                  const std::vector<SplitChunkRow>& chunks,
                                  std::wstring* errorOut) {
    if (!db_) { if (errorOut) *errorOut = L"database not open"; return false; }
    if (!exec("BEGIN", errorOut)) return false;

    // Anything still waiting is replaced wholesale; a chunk that is already done
    // stays, whether the new plan still asks for it or not. That is what makes a
    // re-run after an interrupted batch cost nothing, and what keeps the record
    // of an output a later renumber no longer plans for.
    if (!run("DELETE FROM split_chunks WHERE source_path = ? AND status <> 'done'",
             { SqlValue::of(sourcePath) }, errorOut)) {
        exec("ROLLBACK");
        return false;
    }

    std::vector<SplitChunkRow> existing;
    {
        StmtGuard g;
        std::string sql = std::string("SELECT ") + kSplitChunkColumns +
                          " FROM split_chunks WHERE source_path = ?";
        if (!prepare(sql, &g.stmt, errorOut)) { exec("ROLLBACK"); return false; }
        sqlite3_bind_text(g.stmt, 1, utf8FromWide(sourcePath).c_str(), -1, SQLITE_TRANSIENT);
        while (sqlite3_step(g.stmt) == SQLITE_ROW) existing.push_back(rowToSplitChunk(g.stmt));
    }
    std::vector<bool> consumed(existing.size(), false);

    const std::string insertSql = std::string("INSERT INTO split_chunks (") +
        kSplitChunkColumns + ") VALUES (NULL, " + placeholders(SC_COUNT - 1) + ")";

    for (SplitChunkRow c : chunks) {
        c.sourcePath = sourcePath;
        // Match the previous row for this part first, then by output path: a
        // series renumbered by TVDB changes which episode `which` names, but not
        // the file it writes.
        long long priorId = 0;
        for (size_t i = 0; i < existing.size(); ++i) {
            if (consumed[i]) continue;
            if (existing[i].which == c.which ||
                (!existing[i].outPath.empty() && existing[i].outPath == c.outPath)) {
                priorId = existing[i].id;
                if (existing[i].status == L"done") {
                    c.status = existing[i].status;
                    c.measured = existing[i].measured;
                    c.hasMeasured = existing[i].hasMeasured;
                    c.encodeSeconds = existing[i].encodeSeconds;
                    c.logPath = existing[i].logPath;
                    c.plannedAt = existing[i].plannedAt;
                }
                consumed[i] = true;
                break;
            }
        }
        if (c.plannedAt.empty()) c.plannedAt = wideFromUtf8(nowIso());
        c.updatedAt = wideFromUtf8(nowIso());

        if (priorId) {
            if (!run("UPDATE split_chunks SET which=?, season=?, episode=?, title=?,"
                     " out_path=?, status=?, note=?, log_path=?, start_sec=?, stop_sec=?"
                     ", length_sec=?, measured=?, encode_seconds=?, planned_at=?"
                     ", updated_at=? WHERE id=?",
                     { SqlValue::of(c.which), SqlValue::of(c.season),
                       SqlValue::of(c.episode), SqlValue::fromStr(c.title),
                       SqlValue::fromStr(c.outPath), SqlValue::fromStr(c.status),
                       SqlValue::fromStr(c.note), SqlValue::fromStr(c.logPath),
                       SqlValue::of(c.start), SqlValue::of(c.stop),
                       SqlValue::of(c.length),
                       c.hasMeasured ? SqlValue::of(c.measured) : SqlValue::null(),
                       SqlValue::of(c.encodeSeconds),
                       SqlValue::fromStr(c.plannedAt), SqlValue::fromStr(c.updatedAt),
                       SqlValue::of(priorId) }, errorOut)) {
                exec("ROLLBACK");
                return false;
            }
        } else {
            std::vector<SqlValue> v = splitChunkValues(c);
            if (!run(insertSql, v, errorOut)) { exec("ROLLBACK"); return false; }
        }
    }
    return exec("COMMIT", errorOut);
}

std::vector<SplitChunkRow> Database::splitChunks(const std::wstring& statusFilter) {
    std::vector<SplitChunkRow> out;
    StmtGuard g;
    std::string sql = std::string("SELECT ") + kSplitChunkColumns + " FROM split_chunks";
    std::vector<SqlValue> params;
    if (!statusFilter.empty()) { sql += " WHERE status = ?"; params.push_back(SqlValue::of(statusFilter)); }
    sql += " ORDER BY source_path, which";
    if (!prepare(sql, &g.stmt, nullptr)) return out;
    bindAll(g.stmt, params);
    while (sqlite3_step(g.stmt) == SQLITE_ROW) out.push_back(rowToSplitChunk(g.stmt));
    return out;
}

bool Database::splitChunkById(long long id, SplitChunkRow& out) {
    StmtGuard g;
    std::string sql = std::string("SELECT ") + kSplitChunkColumns +
                      " FROM split_chunks WHERE id = ?";
    if (!prepare(sql, &g.stmt, nullptr)) return false;
    sqlite3_bind_int64(g.stmt, 1, id);
    if (sqlite3_step(g.stmt) != SQLITE_ROW) return false;
    out = rowToSplitChunk(g.stmt);
    return true;
}

bool Database::setSplitChunkOutcome(long long id, const std::wstring& status,
                                    double measured, bool hasMeasured,
                                    const std::wstring& note,
                                    const std::wstring& logPath,
                                    double encodeSeconds) {
    return run("UPDATE split_chunks SET status = ?, measured = ?, note = ?,"
               " log_path = CASE WHEN ? = '' THEN log_path ELSE ? END,"
               " encode_seconds = CASE WHEN ? = 0 THEN encode_seconds ELSE ? END,"
               " updated_at = ? WHERE id = ?",
               { SqlValue::of(status),
                 hasMeasured ? SqlValue::of(measured) : SqlValue::null(),
                 SqlValue::fromStr(note),
                 SqlValue::of(logPath), SqlValue::fromStr(logPath),
                 SqlValue::of(encodeSeconds), SqlValue::of(encodeSeconds),
                 SqlValue::of(wideFromUtf8(nowIso())), SqlValue::of(id) });
}

Database::SplitTally Database::splitTallies() {
    SplitTally t;
    if (!db_) return t;
    {
        StmtGuard g;
        if (prepare("SELECT count(*) FROM split_sources", &g.stmt, nullptr))
            if (sqlite3_step(g.stmt) == SQLITE_ROW) t.sources = sqlite3_column_int64(g.stmt, 0);
    }
    {
        StmtGuard g;
        if (prepare("SELECT status, count(*) FROM split_chunks GROUP BY status",
                    &g.stmt, nullptr)) {
            while (sqlite3_step(g.stmt) == SQLITE_ROW) {
                const std::wstring s = colText(g.stmt, 0);
                const long long n = sqlite3_column_int64(g.stmt, 1);
                if (s == L"done") t.done += n;
                else if (s == L"failed") t.failed += n;
                else t.planned += n;
            }
        }
    }
    {
        StmtGuard g;
        if (prepare("SELECT count(*) FROM split_sources WHERE detect_status = 'flag'",
                    &g.stmt, nullptr))
            if (sqlite3_step(g.stmt) == SQLITE_ROW)
                t.flagged = sqlite3_column_int64(g.stmt, 0);
    }
    return t;
}

} // namespace mo
