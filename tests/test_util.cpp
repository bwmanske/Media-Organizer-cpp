#include "harness.h"
#include "core/common.h"

using namespace mo;

static void t_utf8() {
    BEGIN_TEST("utf8 roundtrip");
    const std::wstring w = L"Seit 1999 - Grüße 日本語 🎬";
    const std::string u8 = utf8FromWide(w);
    CHECK_W(wideFromUtf8(u8), w);
    CHECK(wideFromUtf8("").empty());
    CHECK(utf8FromWide(L"").empty());
    // Surrogate pairs must survive.
    const std::wstring emoji = L"film \U0001F3AC end";
    CHECK_W(wideFromUtf8(utf8FromWide(emoji)), emoji);
}

static void t_strings() {
    BEGIN_TEST("string helpers");
    CHECK_W(toLowerAscii(L"AbC-Ä"), L"abc-Ä");
    CHECK_W(trimWs(L"  hi \t\n"), L"hi");
    auto parts = splitOn(L"a,,b", L',');
    CHECK(parts.size() == 3);
    CHECK_W(parts[0], L"a"); CHECK_W(parts[1], L""); CHECK_W(parts[2], L"b");
    CHECK_W(joinWith({ L"a", L"b", L"c" }, L" | "), L"a | b | c");
    CHECK(iequals(L"MKV", L".mkv") == false);
    CHECK(iequals(L"1080P", L"1080p"));
    CHECK(startsWith(L"\\\\?\\C:\\x", L"\\\\?\\"));
    CHECK(containsCi(L"Show.S01E02.1080p", L"1080P"));

    // Whole-word junk rules: "promo" must not fire on "the promotion".
    CHECK(wordContains(L"show promo x264", L"promo"));
    CHECK(!wordContains(L"the promotion 2011", L"promo"));
    CHECK(wordContains(L"show.sample.mkv", L"sample"));   // dot is a boundary
    CHECK(wordContains(L"watch online now", L"watch online"));
    CHECK(!wordContains(L"unwatch online", L"watch online"));
    CHECK(wordContains(L"trailer", L"trailer"));          // whole string
}

static void t_time() {
    BEGIN_TEST("time stamps");
    CHECK(nowIso().size() == 19 && nowIso()[4] == '-');
    CHECK(nowLogStamp().size() == 19 && nowLogStamp()[10] == ' ');
    CHECK(nowFileStamp().size() == 26); // includes microseconds
    CHECK(nowReportStamp().size() == 19);
    CHECK(mediaTypeName(TV) == std::wstring(L"TV"));
    CHECK(mediaTypeFromName(L"movie") == MOVIE);
    CHECK(mediaTypeFromName(L"junk") == UNKNOWN);
}

void tests_util() {
    t_utf8();
    t_strings();
    t_time();
}
