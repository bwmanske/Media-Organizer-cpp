#include "harness.h"
#include "core/PathSafety.h"

#include <filesystem>
#include <fstream>

using namespace mo;
namespace fs = std::filesystem;

static void t_sanitize() {
    BEGIN_TEST("sanitizeWindowsName");
    CHECK_W(sanitizeWindowsName(L"Show: Season 1/2?"), L"Show Season 12");
    CHECK_W(sanitizeWindowsName(L"name..."), L"name");
    CHECK_W(sanitizeWindowsName(L' ' + std::wstring(L"padded ") ), L"padded");
    CHECK_W(sanitizeWindowsName(L"a<b>c|d\"e"), L"abcde");
}

static void t_shorten() {
    BEGIN_TEST("shortenName");
    CHECK_W(shortenName(L"short.mkv", 20, true), L"short.mkv");
    CHECK_W(shortenName(L"abcdefghij.mkv", 12, true), L"abcdefgh.mkv"); // exactly 12 chars
    CHECK_W(shortenName(L"abcdefghij.mkv", 8, false), L"abcdefgh");
    // Extension larger than the budget: hard truncate.
    CHECK_W(shortenName(L"a.verylongextension", 5, true), L"a.ver");
}

static void t_check_lengths() {
    BEGIN_TEST("checkPathLengths");
    CHECK(checkPathLengths(L"C:\\media\\show.mkv", 260, 255).empty());

    const std::wstring longPath = L"C:\\" + std::wstring(300, L'a') + L".mkv";
    auto v = checkPathLengths(longPath, 260, 255);
    CHECK(v.size() >= 1); // full path violation (component also >255)

    const std::wstring longNameDir = L"C:\\" + std::wstring(300, L'b');
    v = checkPathLengths(longNameDir, 400, 255);
    CHECK(v.size() == 1); // component violation only

    // Long-path prefix is ignored for the full-path measurement.
    CHECK(checkPathLengths(L"\\\\?\\" + std::wstring(250, L'c'), 260, 255).empty());
}

static void t_longpath() {
    BEGIN_TEST("toLongPath");
    CHECK_W(toLongPath(L"C:\\short\\path.mkv", 260), L"C:\\short\\path.mkv");
    const std::wstring big = L"C:\\" + std::wstring(300, L'x');
    const std::wstring lp = toLongPath(big, 260);
    CHECK(startsWith(lp, L"\\\\?\\"));
    CHECK(!startsWith(lp, L"\\\\?\\\\")); // exactly one prefix
    CHECK(startsWith(toLongPath(L"\\\\?\\C:\\already", 260), L"\\\\?\\"));
    // The exact boundary, measured against the real API rather than assumed:
    // MAX_PATH is 260 including the terminating NUL, so 259 characters is the
    // longest path the unprefixed forms accept and 260 already needs the prefix.
    const std::wstring base = L"C:\\" + std::wstring(255, L'x');   // 258 chars
    CHECK(static_cast<int>(base.size()) == 258);
    CHECK_W(toLongPath(base, 260), base);                          // fits as is
    const std::wstring edge = base + L"y";                         // 259
    CHECK_W(toLongPath(edge, 260), edge);
    const std::wstring over = edge + L"z";                         // 260
    CHECK(startsWith(toLongPath(over, 260), L"\\\\?\\"));
    // A library on another machine: the UNC form needs the UNC variant of the
    // prefix, or the API reads "host" as a drive name. Short UNC paths need no
    // prefix at all, which is the common case for a mapped or addressed share.
    CHECK_W(toLongPath(L"\\\\server\\share\\Video\\show.mkv", 260),
            L"\\\\server\\share\\Video\\show.mkv");
    const std::wstring bigUnc = L"\\\\server\\share\\Video\\" + std::wstring(300, L'y');
    const std::wstring lpUnc = toLongPath(bigUnc, 260);
    CHECK(startsWith(lpUnc, L"\\\\?\\UNC\\server\\share\\Video\\"));
    CHECK(!startsWith(lpUnc, L"\\\\?\\UNC\\\\"));   // the host is not re-escaped
    CHECK(!startsWith(lpUnc, L"\\\\?\\\\"));        // and never the drive form
    // Same boundary on a share: four files in the reference library sit at
    // exactly 260 characters under \\192.168.1.3, and the scan used to skip them.
    const std::wstring uncEdge = L"\\\\server\\share\\" + std::wstring(244, L'z');
    CHECK(static_cast<int>(uncEdge.size()) == 259);
    CHECK_W(toLongPath(uncEdge, 260), uncEdge);
    CHECK(startsWith(toLongPath(uncEdge + L"q", 260), L"\\\\?\\UNC\\server\\share\\"));
}

static void t_season_dir() {
    BEGIN_TEST("season dir names");
    auto p = parseSeasonDirName(L"The Office (2005) S02 E12");
    CHECK(p.has_value());
    if (p) {
        CHECK_W(p->show, L"The Office");
        CHECK(p->year == 2005 && p->season == 2 && p->eps == 12);
    }
    CHECK(!parseSeasonDirName(L"Random Folder"));
    CHECK(!parseSeasonDirName(L"Show (2005) S2"));
    CHECK(parseSeasonDirName(L"Scrubs (2001) S1 E123").has_value());
}

static void t_template() {
    BEGIN_TEST("formatTemplate");
    auto fmt = [](const wchar_t* t) {
        return formatTemplate(t, { { L"show", L"Alias" }, { L"year", L"2001" },
                                   { L"season", L"2" }, { L"ep_count", L"10" },
                                   { L"ext", L".mkv" }, { L"episode", L"3" },
                                   { L"episode_name", L"The Wedding" } });
    };
    CHECK_W(fmt(L"{show} ({year}) S{season:02d} E{ep_count:02d}"),
            L"Alias (2001) S02 E10");
    CHECK_W(fmt(L"{show} S{season:02d}E{episode:02d} - {episode_name}{ext}"),
            L"Alias S02E03 - The Wedding.mkv");
    CHECK_W(fmt(L"{show} {year} {unknown}"), L"Alias 2001 {unknown}");
    CHECK_W(fmt(L"{ep_count}"), L"10"); // no padding requested
}

static void t_year_from_dirs() {
    BEGIN_TEST("yearFromDirs");
    CHECK(yearFromDirs(L"H:\\TV\\The Office (2005) S02 E12\\file.mkv") == 2005);
    CHECK(!yearFromDirs(L"H:\\TV\\The Office S02\\file.mkv"));
    CHECK(!yearFromDirs(L"H:\\TV\\Show (1899)\\file.mkv")); // implausible
    // outermost first
    CHECK(yearFromDirs(L"H:\\Box (1999)\\Inner (2005)\\file.mkv") == 1999);
}

static void t_fs_helpers() {
    BEGIN_TEST("filesystem helpers");
    CHECK_W(dirNameOf(L"C:\\a\\b.mkv"), L"C:\\a");
    CHECK_W(baseNameOf(L"C:\\a\\b.mkv"), L"b.mkv");
    CHECK_W(extLowerOf(L"C:\\a\\B.MKV"), L".mkv");
    CHECK_W(joinPath(L"C:\\a", L"b"), L"C:\\a\\b");
    CHECK_W(joinPath(L"C:\\a\\", L"b"), L"C:\\a\\b");

    const fs::path tmp = fs::temp_directory_path() / (L"mo_test_" + nowReportStamp());
    CHECK(createDirectories(tmp.wstring()));
    CHECK(isDirectory(tmp.wstring()));
    std::ofstream(tmp / "x.bin") << "hello";
    CHECK(pathExists((tmp / "x.bin").wstring()));
    CHECK(fileSizeOf((tmp / "x.bin").wstring()) == 5);
    CHECK(fileMtimeOf((tmp / "x.bin").wstring()).has_value());
    CHECK(deleteFile((tmp / "x.bin").wstring()));
    std::error_code ec;
    fs::remove_all(tmp, ec);
}

void tests_path() {
    t_sanitize();
    t_shorten();
    t_check_lengths();
    t_longpath();
    t_season_dir();
    t_template();
    t_year_from_dirs();
    t_fs_helpers();
}
