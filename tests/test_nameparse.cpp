#include "harness.h"
#include "core/NameParse.h"

using namespace mo;

static void t_tv_patterns() {
    BEGIN_TEST("rule parse: TV patterns");
    auto p = ruleParse(L"Breaking.Bad.S01E02.1080p.NF.WEBDL.mkv");
    CHECK_W(p.mediaType, L"TV");
    CHECK(p.season == 1 && p.episode == 2);
    CHECK_W(p.title, L"Breaking Bad");
    CHECK(!p.needsReview && p.source == L"RULE");

    p = ruleParse(L"The Office s2e10.avi");
    CHECK(p.season == 2 && p.episode == 10);
    CHECK_W(p.title, L"The Office");

    p = ruleParse(L"Seinfeld 3x04.mp4");
    CHECK(p.season == 3 && p.episode == 4);
    CHECK_W(p.title, L"Seinfeld");

    p = ruleParse(L"Futurama Season 2 Episode 11 - Problem with Popplers.mkv");
    CHECK(p.season == 2 && p.episode == 11);
    CHECK_W(p.title, L"Futurama - Problem with Popplers");

    p = ruleParse(L"[SomeGroup] Show Name - 07 [1080p][AAC].mkv");
    CHECK(p.episode == 7); // anime style: episode only -> unresolved until LLM/review
    CHECK(p.needsReview);
    CHECK_W(p.title, L"Show Name");
}

static void t_movie_patterns() {
    BEGIN_TEST("rule parse: movie patterns");
    auto p = ruleParse(L"The Matrix (1999) 1080p BluRay x264.mkv");
    CHECK_W(p.mediaType, L"MOVIE");
    CHECK(p.year == 1999);
    CHECK_W(p.title, L"The Matrix");

    p = ruleParse(L"Inception.2010.720p.mkv");
    CHECK(p.year == 2010);
    CHECK_W(p.title, L"Inception");

    p = ruleParse(L"Big 2010 [group] (2011).mkv"); // first bracketed year wins
    CHECK(p.year == 2011);
}

static void t_release_scrub() {
    BEGIN_TEST("rule parse: release-naming scrub");
    // Release cruft must not stay in the title: it is what makes TVDB/TMDB
    // lookups miss on a real library.
    auto p = ruleParse(L"The.Last.Boy.Scout.1991.1080p.BluRay.x264-CiNEFiLE.mkv");
    CHECK_W(p.mediaType, L"MOVIE");
    CHECK(p.year == 1991);
    CHECK_W(p.title, L"The Last Boy Scout");

    p = ruleParse(L"Mischief.1985.1080p.AMZN.WEBRip.DD5.1.x264-EVO.mkv");
    CHECK_W(p.title, L"Mischief");

    p = ruleParse(L"2.5.Dimensional.Seduction.2024.S01E09.BDRip-1080p.x265.FLAC.EAC3.Dual.Audio-Freehold.mkv");
    CHECK(p.season == 1 && p.episode == 9);
    CHECK_W(p.title, L"2 5 Dimensional Seduction");

    // Mid-title bracket blocks are encode flags, not part of the title.
    p = ruleParse(L"Chained Soldier (2024) - S01E11v2 - Death Match Aoba Excite [Bluray-1080p][Opus 2.0][Dual Audio].mkv");
    CHECK_W(p.mediaType, L"TV");
    CHECK(p.season == 1 && p.episode == 11); // 'v2' suffix must not break SxxExx
    CHECK_W(p.title, L"Chained Soldier - Death Match Aoba Excite");

    p = ruleParse(L"Kaguya-sama Love Is War - S03E12v2 [BD 1080p HEVC 10bit FLAC] [Dual-Audio].mkv");
    CHECK_W(p.mediaType, L"TV");
    CHECK(p.season == 3 && p.episode == 12);

    // Real titles survive: only encode noise is cut away.
    p = ruleParse(L"300 (2006).mkv");
    CHECK_W(p.title, L"300");
    p = ruleParse(L"Reservoir Dogs 1992.mkv");
    CHECK_W(p.title, L"Reservoir Dogs");
    p = ruleParse(L"A Knight Alone 2014.mkv");
    CHECK_W(p.title, L"A Knight Alone");
}

static void t_unresolved() {
    BEGIN_TEST("rule parse: unresolved inputs");
    auto p = ruleParse(L"some random video file.mkv");
    CHECK(p.needsReview && p.source == L"RULE");
    CHECK_W(p.mediaType, L"UNKNOWN");

    p = ruleParse(L"S01E02.mkv"); // no title at all
    CHECK(p.needsReview);
    CHECK(p.season == 1 && p.episode == 2);
    CHECK(p.title.empty());

    p = ruleParse(L"12345.mkv");
    CHECK(p.needsReview);
    CHECK(p.title.empty() || p.title == L"12345");
}

static void t_cache_json() {
    BEGIN_TEST("LLM cache JSON");
    ParsedName p;
    p.mediaType = L"TV"; p.title = L"Alias"; p.season = 3; p.episode = 9;
    p.confidence = 0.8;
    const std::wstring j = parsedNameToJson(p);
    ParsedName back;
    CHECK(parsedNameFromJson(j, back));
    CHECK_W(back.mediaType, L"TV");
    CHECK_W(back.title, L"Alias");
    CHECK(back.season == 3 && back.episode == 9 && back.confidence == 0.8);

    // Failed parse serializes as {} and parses to an empty title.
    ParsedName failed;
    const std::wstring fj = parsedNameToJson(failed);
    CHECK_W(fj, L"{}");
    ParsedName back2;
    CHECK(parsedNameFromJson(fj, back2));
    CHECK(back2.title.empty());

    CHECK(!parsedNameFromJson(L"not json", back2));
}

void tests_nameparse() {
    t_tv_patterns();
    t_movie_patterns();
    t_release_scrub();
    t_unresolved();
    t_cache_json();
}
