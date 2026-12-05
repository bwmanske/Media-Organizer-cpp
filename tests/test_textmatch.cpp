#include "harness.h"
#include "core/TextMatch.h"

using namespace mo;

static std::optional<int> Y(int v) { return std::optional<int>(v); }

static void t_normalize() {
    BEGIN_TEST("normalizeTitle");
    CHECK_W(normalizeTitle(L"Dr. STONE!"), L"drstone");
    CHECK_W(normalizeTitle(L"Mobile Suit Gundam-san"), L"mobilesuitgundamsan");
    CHECK_W(normalizeTitle(L"日本語"), L"");
}

static void t_loose() {
    BEGIN_TEST("titlesMatch");
    CHECK(titlesMatch(L"Dr.STONE", L"Dr. STONE"));
    CHECK(titlesMatch(L"Breaking Bad", L"Breaking Bad Season 2"));
    CHECK(titlesMatch(L"Rick and Morty", L"rick morty")); // token overlap >= 0.6
    CHECK(!titlesMatch(L"", L"x"));
    CHECK(!titlesMatch(L"zzz", L""));
}

static void t_strict() {
    BEGIN_TEST("titlesMatchStrict");
    // Exact match.
    CHECK(titlesMatchStrict(L"The Office", L"the office"));
    // Rejects containment pairs from the Python docstring.
    CHECK(!titlesMatchStrict(L"Medalist", L"The Medalists"));
    CHECK(!titlesMatchStrict(L"Mobile Suit Gundam", L"Mobile Suit Gundam GQuuuuuuX"));
    CHECK(!titlesMatchStrict(L"Wicked", L"Wicked City"));
    CHECK(!titlesMatchStrict(L"Tom & Jerry", L"Tom & Jerry The Movie"));
    // High token overlap in both directions required:
    CHECK(!titlesMatchStrict(L"To Love", L"Ready to Love"));
    // Year disagreement rejects even when names match.
    CHECK(!titlesMatchStrict(L"The Office", L"The Office", Y(2005), Y(2001)));
    CHECK(titlesMatchStrict(L"The Office", L"The Office", Y(2005), Y(2005)));
    // One year missing: name-only decision.
    CHECK(titlesMatchStrict(L"The Office", L"The Office", Y(2005), std::nullopt));
    // A single short word is not enough: "House" vs "House Season 8" fails
    // both the containment (min length 8) and token-overlap rules.
    CHECK(!titlesMatchStrict(L"House Season 8", L"House"));
    // The containment rule (from the Python version) accepts a candidate that
    // is a prefix of the query when the length ratio >= 0.6.
    CHECK(titlesMatchStrict(L"Breaking Bad", L"Breaking")); // 8/11 >= 0.6
    CHECK(!titlesMatchStrict(L"Breaking Bad", L"Break"));   // too little overlap
    // Token overlap >= 0.8 in BOTH directions is accepted.
    CHECK(titlesMatchStrict(L"The Big Bang Theory", L"Big Bang Theory, The"));
    // exactOnly mode: exact only, but year still enforced.
    CHECK(titlesMatchStrict(L"Seinfeld", L"Seinfeld", std::nullopt, std::nullopt, true));
    CHECK(!titlesMatchStrict(L"Gundam", L"Mobile Suit Gundam", std::nullopt, std::nullopt, true));
    CHECK(!titlesMatchStrict(L"Samurai Girls", L"Samurai Girls", Y(2024), Y(2008)));
}

static void t_pick() {
    BEGIN_TEST("pickBestCandidate");
    std::vector<SearchResult> results = {
        { 10, L"Fringe Thing", L"2001" },
        { 20, L"Fringe", L"2008" },
        { 30, L"Fringe", L"2012" },
    };
    const SearchResult* best = pickBestCandidate(L"Fringe", results, Y(2012));
    CHECK(best && best->id == 30);
    best = pickBestCandidate(L"Fringe", results, Y(2008));
    CHECK(best && best->id == 20);
    best = pickBestCandidate(L"Fringe", results, std::nullopt);
    CHECK(best && best->id == 20); // first exact
    best = pickBestCandidate(L"Nope", results, std::nullopt);
    CHECK(best && best->id == 10); // fall back to first
    std::vector<SearchResult> empty;
    CHECK(pickBestCandidate(L"x", empty) == nullptr);
}

void tests_textmatch() {
    t_normalize();
    t_loose();
    t_strict();
    t_pick();
}
