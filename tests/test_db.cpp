#include "harness.h"
#include "core/Database.h"
#include "core/PathSafety.h"

#include <filesystem>

using namespace mo;
namespace fs = std::filesystem;

static void t_crud() {
    BEGIN_TEST("database crud");
    const fs::path tmp = fs::temp_directory_path() / (L"mo_db_" + nowReportStamp());
    Database db;
    std::wstring err;
    CHECK(db.open((tmp / "inv.db").wstring(), &err));
    CHECK(db.initSchema(&err));

    ScanRecord rec;
    rec.driveRoot = L"Q:\\Video";
    rec.filePath = L"Q:\\Video\\Breaking Bad S01E01.mkv";
    rec.fileSize = 123456;
    rec.fileMtime = 1700000000.0;
    rec.mediaType = L"TV";
    rec.parsedTitle = L"Breaking Bad";
    rec.season = 1;
    rec.episode = 1;
    rec.year = std::nullopt;
    rec.status = L"PARSED";
    const long long id = db.upsertScannedFile(rec);
    CHECK(id > 0);

    // Upsert again with the same path: same row, updated fields.
    rec.fileSize = 999;
    const long long id2 = db.upsertScannedFile(rec);
    CHECK(id2 == id);
    CHECK(db.countFiles() == 1);

    MediaFile row;
    CHECK(db.getFileById(id, row));
    CHECK(row.fileSize == 999);
    CHECK_W(row.parsedTitle, L"Breaking Bad");
    CHECK(row.season == 1 && row.episode == 1);
    CHECK(!row.year.has_value());

    CHECK(db.findFileByPath(rec.filePath) == id);
    CHECK(!db.findFileByPath(L"Q:\\nope").has_value());

    CHECK(db.updateFile(id, { { "status", SqlValue::of(std::wstring(L"MOVED")) },
                              { "official_name", SqlValue::of(std::wstring(L"Breaking Bad")) } }));
    CHECK(db.getFileById(id, row));
    CHECK_W(row.status, L"MOVED");
    CHECK(!row.updatedAt.empty());

    auto parsed = db.getFiles("status = ?", { SqlValue::of(std::wstring(L"MOVED")) });
    CHECK(parsed.size() == 1);
    CHECK(db.getFiles("status = ?", { SqlValue::of(std::wstring(L"SCANNED")) }).empty());

    db.close();
    std::error_code ec;
    fs::remove_all(tmp, ec);
}

static void t_caches_and_audit() {
    BEGIN_TEST("caches and actions_log");
    const fs::path tmp = fs::temp_directory_path() / (L"mo_db2_" + nowReportStamp());
    Database db;
    CHECK(db.open((tmp / "inv.db").wstring()));
    CHECK(db.initSchema());

    // LLM cache: a failed parse stores "{}" and still counts as a hit.
    std::wstring out;
    CHECK(!db.llmCacheGet(L"weird.mkv", out));
    db.llmCachePut(L"weird.mkv", L"{}");
    CHECK(db.llmCacheGet(L"weird.mkv", out));
    CHECK_W(out, L"{}");
    db.llmCachePut(L"weird.mkv", L"{\"title\": \"X\"}");
    CHECK(db.llmCacheGet(L"weird.mkv", out));
    CHECK(out.find(L"\"X\"") != std::wstring::npos);

    // TVDB caches round trip (aliases are JSON-encoded).
    std::vector<std::wstring> aliases;
    CHECK(!db.tvdbSeriesEngGet(77, out, aliases));
    db.tvdbSeriesEngPut(77, L"English Name", { L"Alias One", L"Alias \"Two\"" });
    CHECK(db.tvdbSeriesEngGet(77, out, aliases));
    CHECK_W(out, L"English Name");
    CHECK(aliases.size() == 2);
    CHECK_W(aliases[0], L"Alias One");
    CHECK_W(aliases[1], L"Alias \"Two\"");

    CHECK(!db.tvdbEpisodeEngGet(500, out));
    db.tvdbEpisodeEngPut(500, L"Pilot");
    CHECK(db.tvdbEpisodeEngGet(500, out));
    CHECK_W(out, L"Pilot");
    db.tvdbEpisodeEngPut(500, L""); // empty cached name is a definitive "none"
    CHECK(db.tvdbEpisodeEngGet(500, out));
    CHECK(out.empty());

    // actions_log round trip.
    CHECK(db.logAction(L"test", L"DRY_RUN", L"MOVE", L"C:\\a.mkv", L"-> C:\\b.mkv", true));
    CHECK(db.logAction(L"test", L"APPLY", L"MOVE_FAILED", L"C:\\c.mkv", L"boom", false));
    auto actions = db.recentActions(10);
    CHECK(actions.size() == 2);
    CHECK_W(actions[0].action, L"MOVE_FAILED"); // newest first
    CHECK(!actions[0].success);
    CHECK(actions[1].success);

    db.close();
    std::error_code ec;
    fs::remove_all(tmp, ec);
}

void tests_db() {
    t_crud();
    t_caches_and_audit();
}
