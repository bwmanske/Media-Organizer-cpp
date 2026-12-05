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
    t_unresolved();
    t_cache_json();
}
