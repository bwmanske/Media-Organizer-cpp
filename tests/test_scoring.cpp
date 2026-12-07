#include "harness.h"
#include "core/Database.h"
#include "core/Ffprobe.h"
#include "core/Jobs.h"

#include <filesystem>

using namespace mo;

static void t_quality_score() {
    BEGIN_TEST("calculateQualityScore");
    Config cfg; // height x10, bitrateMbps x5, +50 audio eng, +25 subs eng
    ProbeResult p;
    p.ok = true;
    p.height = 1080;
    p.bitrate = 8000000;
    p.audio = { L"eng" };
    p.subs = { L"eng" };
    CHECK(calculateQualityScore(p, cfg) == 1080 * 10 + 8 * 5 + 50 + 25);

    p.audio = { L"spa" };
    p.subs = {};
    CHECK(calculateQualityScore(p, cfg) == 1080 * 10 + 8 * 5);

    ProbeResult zero;
    CHECK(calculateQualityScore(zero, cfg) == 0.0);

    cfg.scoreWeightHeight = 1.0;
    CHECK(calculateQualityScore(zero, cfg) == 0.0);
    p.height = 480;
    p.bitrate = 0;
    p.audio.clear();
    p.subs.clear();
    CHECK(calculateQualityScore(p, cfg) == 480.0);
}

static MediaFile mkFile(long long id, const std::wstring& path, double score,
                        long long size, const std::wstring& type = L"TV",
                        const std::wstring& hash = L"") {
    MediaFile m;
    m.id = id;
    m.filePath = path;
    m.qualityScore = score;
    m.fileSize = size;
    m.mediaType = type;
    m.quickHash = hash;
    return m;
}

static void t_dup_rank() {
    BEGIN_TEST("dupRankLess");
    // Higher score wins.
    CHECK(dupRankLess(mkFile(1, L"Z:\\a.mkv", 100, 10), mkFile(2, L"Z:\\b.mkv", 50, 999)));
    // Same score: bigger file wins.
    CHECK(dupRankLess(mkFile(1, L"Z:\\a.mkv", 100, 200), mkFile(2, L"Z:\\b.mkv", 100, 100)));
    // Tie: lexicographically smallest path wins.
    CHECK(dupRankLess(mkFile(1, L"Z:\\a.mkv", 100, 100), mkFile(2, L"Z:\\b.mkv", 100, 100)));
    CHECK(!dupRankLess(mkFile(2, L"Z:\\b.mkv", 100, 100), mkFile(1, L"Z:\\a.mkv", 100, 100)));
}

static void t_dup_groups() {
    BEGIN_TEST("buildDuplicateGroups");
    std::vector<MediaFile> rows;

    // Group 1: byte-identical copies (hash + size), different titles.
    auto a = mkFile(1, L"Q:\\one.mkv", 100, 1000, L"TV", L"aaaa");
    auto b = mkFile(2, L"Q:\\two.mkv", 200, 1000, L"MOVIE", L"aaaa");
    auto c = mkFile(3, L"Q:\\three.mkv", 100, 2000, L"TV", L"aaaa"); // size differs
    rows.push_back(a); rows.push_back(b); rows.push_back(c);

    // Group 2: same episode, no hashes (TV key), plus one already hash-grouped.
    auto d = mkFile(4, L"Q:\\s01e01-hq.mkv", 300, 5000, L"TV");
    d.parsedTitle = L"Scrubs"; d.season = 1; d.episode = 1;
    auto e = mkFile(5, L"Q:\\s01e01-lq.mkv", 200, 4000, L"TV");
    e.parsedTitle = L"Scrubs"; e.season = 1; e.episode = 1;
    auto f = mkFile(6, L"Q:\\s01e01-hash.mkv", 100, 3000, L"TV", L"aaaa");
    f.parsedTitle = L"Scrubs"; f.season = 1; f.episode = 1;
    rows.push_back(d); rows.push_back(e); rows.push_back(f);

    // Movie group by title+year.
    auto m1 = mkFile(7, L"Q:\\m1.mkv", 10, 100, L"MOVIE");
    m1.parsedTitle = L"Alien"; m1.year = 1979;
    auto m2 = mkFile(8, L"Q:\\m2.mkv", 20, 200, L"MOVIE");
    m2.parsedTitle = L"Alien"; m2.year = 1979;
    rows.push_back(m1); rows.push_back(m2);

    const auto groups = buildDuplicateGroups(rows, Config{});
    CHECK(groups.size() == 3);

    // HASH group: exactly the two files with same size AND hash; the best
    // (higher score) is first.
    const DupGroup* hashGroup = nullptr;
    const DupGroup* tvGroup = nullptr;
    const DupGroup* movieGroup = nullptr;
    for (const auto& g : groups) {
        if (g.kind == L"HASH") hashGroup = &g;
        else if (g.kind == L"TV") tvGroup = &g;
        else if (g.kind == L"MOVIE") movieGroup = &g;
    }
    CHECK(hashGroup != nullptr && tvGroup != nullptr && movieGroup != nullptr);
    if (hashGroup) {
        CHECK(hashGroup->files.size() == 2);
        CHECK_W(hashGroup->files[0].filePath, L"Q:\\two.mkv"); // score 200 wins
    }
    if (tvGroup) {
        // a and b were hash-grouped; f's hash key is a singleton (different
        // size), so it still joins the TV episode group: d + e + f.
        CHECK(tvGroup->files.size() == 3);
        CHECK_W(tvGroup->files[0].filePath, L"Q:\\s01e01-hq.mkv");
    }
    if (movieGroup) {
        CHECK(movieGroup->files.size() == 2);
        CHECK_W(movieGroup->files[0].filePath, L"Q:\\m2.mkv");
    }
}

static void t_dup_groups_series_name() {
    BEGIN_TEST("buildDuplicateGroups: TV key uses the derived series name");
    std::vector<MediaFile> rows;
    // Same episode, two file-name shapes: only the derived series name puts
    // them together (0 TV groups before the fix, 265 after).
    auto a = mkFile(1,
                    L"Q:\\Video\\Scrubs (2001) S02 E24\\scrubs - 2x12 - My Golden Girl.mkv",
                    300, 5000, L"TV");
    a.parsedTitle = L"Scrubs - My Golden Girl"; a.season = 2; a.episode = 12;
    auto b = mkFile(2,
                    L"Q:\\Video\\Scrubs (2001) S02 E24\\Scrubs S02E12.mkv",
                    200, 4000, L"TV");
    b.parsedTitle = L"Scrubs"; b.season = 2; b.episode = 12;
    rows.push_back(a); rows.push_back(b);

    Config cfg; // "advanced".dupes_use_series defaults on
    CHECK(cfg.dupesUseSeriesName);
    const auto groups = buildDuplicateGroups(rows, cfg);
    CHECK(groups.size() == 1);
    if (!groups.empty()) {
        CHECK_W(groups[0].kind, L"TV");
        CHECK_W(groups[0].key, L"Scrubs / S2E12");
        CHECK(groups[0].files.size() == 2);
    }

    // Switched off the raw titles differ, so the copies stay ungrouped.
    cfg.dupesUseSeriesName = false;
    CHECK(buildDuplicateGroups(rows, cfg).empty());
}

static void t_adopt_reparse() {
    BEGIN_TEST("adoptReparse: a re-parse may not downgrade a row");
    MediaFile row;
    row.mediaType = L"TV"; row.parsedTitle = L"Berserk";
    row.season = 1; row.episode = 5; row.year = 1997;
    row.parseSource = L"LLM"; row.status = status::PARSED;

    // Rules alone, with the LLM fallback switched back off: nothing resolved.
    ParsedName worse; // mediaType UNKNOWN, no numbers, needsReview
    CHECK(!adoptReparse(worse, row));

    // A rule parse that recovers the same episode is adopted (it is cheaper
    // and reproducible than the LLM answer it replaces).
    ParsedName same;
    same.mediaType = L"TV"; same.title = L"Berserk";
    same.season = 1; same.episode = 5; same.year = 1997; same.needsReview = false;
    CHECK(adoptReparse(same, row));

    // Fixing an unresolved row is always an improvement.
    MediaFile blank;
    blank.mediaType = L"UNKNOWN"; blank.parseSource = L"NONE";
    blank.status = status::NEEDS_REVIEW;
    CHECK(adoptReparse(same, blank));

    // Known type but still unresolved cannot replace a resolved row.
    ParsedName partial;
    partial.mediaType = L"TV"; partial.title = L"Berserk"; partial.needsReview = true;
    CHECK(!adoptReparse(partial, row));
    CHECK(adoptReparse(partial, blank));
}

static void t_derive_name() {
    BEGIN_TEST("deriveDecisionName");
    Decision d;
    MediaFile row = mkFile(1, L"Q:\\weird.mkv", 0, 0, L"TV");
    row.parsedTitle = L"Alias"; row.season = 1; row.episode = 2;
    CHECK_W(deriveDecisionName(d, row, L".mkv"), L"Alias S01E02.mkv");

    row.mediaType = L"MOVIE";
    row.season.reset(); row.episode.reset(); row.year = 1999;
    CHECK_W(deriveDecisionName(d, row, L".mkv"), L"Alias (1999).mkv");

    d.newTitle = L"New Show"; d.season = 3; d.episode = 7;
    row.mediaType = L"TV";
    CHECK_W(deriveDecisionName(d, row, L".avi"), L"New Show S03E07.avi");

    row.mediaType = L"UNKNOWN";
    d = Decision{};
    row.parsedTitle = L"Something";
    CHECK_W(deriveDecisionName(d, row, L".mp4"), L"Something.mp4");
}

static void t_review_context() {
    BEGIN_TEST("reviewContextJson");
    const std::wstring j = reviewContextJson(L"ffprobe", L"{\"height\": 1080}");
    CHECK(j.find(L"\"ffprobe\"") != std::wstring::npos);
    CHECK(j.find(L"1080") != std::wstring::npos);
    // Non-JSON value falls back to a string.
    const std::wstring f = reviewContextJson(L"note", L"plain text");
    CHECK(f.find(L"\"note\"") != std::wstring::npos);
}

static void t_tv_row_selection() {
    BEGIN_TEST("tvRowSelection: which TV rows the tv job may act on");
    namespace fs = std::filesystem;
    const fs::path tmp = fs::temp_directory_path() / (L"mo_tvsel_" + nowReportStamp());
    Database db;
    std::wstring err;
    CHECK(db.open((tmp / "inv.db").wstring(), &err));
    CHECK(db.initSchema(&err));

    auto add = [&](const wchar_t* path, const wchar_t* type, const wchar_t* status,
                   const wchar_t* reason) {
        ScanRecord rec;
        rec.driveRoot = L"Q:\\Video";
        rec.filePath = path;
        rec.fileSize = 1000;
        rec.fileMtime = 1700000000.0;
        rec.mediaType = type;
        rec.parsedTitle = L"Show";
        rec.season = 1;
        rec.episode = 1;
        rec.status = status;
        const long long id = db.upsertScannedFile(rec);
        if (reason && *reason)
            db.updateFile(id, { { "review_reason", SqlValue::of(std::wstring(reason)) } });
    };
    add(L"Q:\\Video\\a.mkv", L"TV", L"PARSED", L"");
    add(L"Q:\\Video\\b.mkv", L"TV", L"PLANNED", L"");
    add(L"Q:\\Video\\c.mkv", L"TV", L"NEEDS_REVIEW", L"No TVDB API key");
    add(L"Q:\\Video\\d.mkv", L"TV", L"NEEDS_REVIEW", L"No metadata match");
    add(L"Q:\\Video\\e.mkv", L"TV", L"NEEDS_REVIEW", L"Ambiguous metadata match");
    add(L"Q:\\Video\\f.mkv", L"TV", L"NEEDS_REVIEW", L"Low-confidence parse");
    add(L"Q:\\Video\\g.mkv", L"TV", L"MOVED", L"");
    add(L"Q:\\Video\\h.mkv", L"MOVIE", L"PARSED", L"");

    // Off (the default): the two metadata failures stay parked. A missing key
    // is always retryable, a parse the job cannot fix never is.
    // Off (the default): the two metadata failures stay parked. A missing key
    // is always retryable, a parse the job cannot fix never is.
    const auto off = tvRowSelection(false);
    const auto offRows = db.getFiles(off.first, off.second);
    const auto onSel = tvRowSelection(true);
    const auto onRows = db.getFiles(onSel.first, onSel.second);
    CHECK(offRows.size() == 3);
    // On: both metadata piles come back for another pass.
    CHECK(onRows.size() == 5);

    db.close();
    std::error_code ec;
    fs::remove_all(tmp, ec);
}

void tests_scoring() {
    t_quality_score();
    t_dup_rank();
    t_dup_groups();
    t_dup_groups_series_name();
    t_adopt_reparse();
    t_derive_name();
    t_review_context();
    t_tv_row_selection();
}
