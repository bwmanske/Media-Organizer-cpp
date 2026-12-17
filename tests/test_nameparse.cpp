#include "harness.h"
#include "core/Config.h"
#include "core/Database.h"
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

static void t_season_episode_spellings() {
    BEGIN_TEST("rule parse: season/episode spellings");
    // Anime releases spell the episode marker out: "... S01EP11 ...". The
    // season and the episode both have to survive, or the file is filed as
    // unparseable even though the name says exactly where it goes.
    auto p = ruleParse(L"No Longer Allowed in Another World S01EP11 I Cannot Die "
                       L"Until I've Finished Writing Your Story 1080p AMZN WEB-DL "
                       L"Multi-Audio DDP2.0 H.264-TBMovies.mkv");
    CHECK_W(p.mediaType, L"TV");
    CHECK(p.season == 1 && p.episode == 11);
    CHECK_W(p.title, L"No Longer Allowed in Another World I Cannot Die Until "
                     L"I've Finished Writing Your Story");
    CHECK(!p.needsReview);

    p = ruleParse(L"Some Show S01 EP 04.mkv");
    CHECK_W(p.mediaType, L"TV");
    CHECK(p.season == 1 && p.episode == 4);
    CHECK_W(p.title, L"Some Show");

    // Cartoon shorts are catalogued by the year the short came out, so the
    // season slot holds a 4-digit year: "S1950E01" is the 1950 set, episode 1.
    p = ruleParse(L"Tom.And.Jerry.S1950E01.Little.Quacker.1080p.BluRay.10bit."
                  L"EAC3.1.0.x265-iVy.mkv");
    CHECK_W(p.mediaType, L"TV");
    CHECK(p.season == 1950 && p.episode == 1);
    CHECK_W(p.title, L"Tom And Jerry Little Quacker");
    CHECK(!p.needsReview);

    p = ruleParse(L"Looney Tunes S2024 EP12.mkv");
    CHECK(p.season == 2024 && p.episode == 12);

    // Only a plausible year is accepted as a 4-digit season, so a stray
    // 4-digit number is not turned into one.
    p = ruleParse(L"Some Show S1234E01.mkv");
    CHECK(!p.season.has_value() && !p.episode.has_value());
    CHECK_W(p.mediaType, L"UNKNOWN");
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

static void t_title_edges() {
    BEGIN_TEST("rule parse: separator and version leftovers");
    // A separator glued to the next word once SxxExx is removed (134 rows in
    // this library started their title with '-').
    auto p = ruleParse(L"S01e01-And You Thought There Is Never a Girl Online.mkv");
    CHECK_W(p.mediaType, L"TV");
    CHECK(p.season == 1 && p.episode == 1);
    CHECK_W(p.title, L"And You Thought There Is Never a Girl Online");

    // Scene version suffix kept in the title (25 rows) - cut off.
    p = ruleParse(L"KonoSuba - S01E02 - Expulsion Into the Crimson Night - v3.mkv");
    CHECK_W(p.title, L"KonoSuba - Expulsion Into the Crimson Night");
}

static void t_series_name_derivation() {
    BEGIN_TEST("series name derivation: split + folder chain");
    auto sp = splitShowAndEpisode(L"Futurama - The Series Has Landed");
    CHECK_W(sp.first, L"Futurama");
    CHECK_W(sp.second, L"The Series Has Landed");

    // No separated dash: the whole title is the series guess.
    sp = splitShowAndEpisode(L"Seinfeld");
    CHECK_W(sp.first, L"Seinfeld");
    CHECK(sp.second.empty());

    // Leftover edges and a version suffix do not end up in the guess.
    sp = splitShowAndEpisode(L"-Futurama - The Series Has Landed - v2");
    CHECK_W(sp.first, L"Futurama");
    CHECK_W(sp.second, L"The Series Has Landed");

    const std::wstring path =
        L"Q:\\Video\\Futurama (1999) S04 E24\\Futurama - 4x10 - The Series Has Landed.mkv";
    const std::wstring raw = L"Futurama - The Series Has Landed";
    SeriesNameOptions opt; // defaults: split + folder lookup, raw last
    const auto cands = seriesNameCandidates(path, raw, opt);
    CHECK(!cands.empty());
    CHECK_W(cands[0], L"Futurama");
    bool hasRaw = false;
    for (const auto& c : cands)
        if (c == raw) hasRaw = true;
    CHECK(hasRaw); // the raw title stays in the list, as the last resort

    // Both switches off: only the raw title is queried (pre-0.2.3 behaviour).
    opt.folderLookup = false;
    opt.splitTitles = false;
    const auto off = seriesNameCandidates(path, raw, opt);
    CHECK(off.size() == 1);
    CHECK_W(off[0], raw);

    opt.rawTitleFirst = true;
    opt.splitTitles = true;
    opt.folderLookup = true;
    const auto rawFirst = seriesNameCandidates(path, raw, opt);
    CHECK_W(rawFirst[0], raw);

    // What the season directory says.
    const FolderHints h = folderHints(path, 2);
    CHECK(!h.series.empty());
    CHECK_W(h.series[0], L"Futurama");
    CHECK(h.season && *h.season == 4);
    CHECK(h.episodeCount && *h.episodeCount == 24);
    CHECK(h.year && *h.year == 1999);

    // Library layout folders never become a series name.
    const FolderHints g = folderHints(L"H:\\Video\\Unsorted\\mystery.mkv", 2);
    CHECK(g.series.empty());
    // levels=0 means "do not look at the folders at all".
    CHECK(folderHints(path, 0).series.empty());

    // A real folder whose name contains both a subtitle dash and the season
    // markers: "From Bureaucrat to Villainess - Dad's Been Reincarnated!
    //  (2025) S01 E12 (complete)".
    const FolderHints b = folderHints(
        L"H:\\Overflow\\Video\\Anime Series (complete)\\From Bureaucrat to Villainess - "
        L"Dad's Been Reincarnated! (2025) S01 E12 (complete)\\S01e01-Dad.mkv", 2);
    CHECK_W(b.series.empty() ? L"-" : b.series.front(),
            L"From Bureaucrat to Villainess - Dad's Been Reincarnated!");
    CHECK(b.season && *b.season == 1);
    CHECK(b.episodeCount && *b.episodeCount == 12);
    CHECK(b.year && *b.year == 2025);
}

static void t_folder_season_parse() {
    BEGIN_TEST("parse: season taken from the folder");
    Database db;
    Config cfg; // parse_folder_seasons defaults on
    CHECK(cfg.parseFolderSeasons);

    // Anime-style episode-only name inside a season directory.
    auto p = parseFilename(db, nullptr,
                           L"Q:\\Video\\Futurama (1999) S04 E24\\Futurama - 10.mkv", cfg);
    CHECK_W(p.mediaType, L"TV");
    CHECK(p.season == 4 && p.episode == 10);
    CHECK(!p.needsReview);
    CHECK(p.year && *p.year == 1999);

    // A bare number inside a season directory is the episode.
    p = parseFilename(db, nullptr,
                      L"Q:\\Video\\And You Thought There Is Never a Girl Online! "
                      L"(2016) S01 E12\\07 - A Cat and a Girl.mkv",
                      cfg);
    CHECK_W(p.mediaType, L"TV");
    CHECK(p.season == 1 && p.episode == 7);
    CHECK_W(p.title, L"A Cat and a Girl");
    CHECK(p.confidence >= 0.8);

    // The same with an "Episode NN - Title" name, which the rules alone leave
    // unresolved (667 of the 684 unparsable files sit in a series folder).
    p = parseFilename(db, nullptr,
                      L"Q:\\Video\\And You Thought There Is Never a Girl Online! "
                      L"(2016) S01 E12\\Episode 11 - I Thought We Could Win.mkv",
                      cfg);
    CHECK_W(p.mediaType, L"TV");
    CHECK(p.season == 1 && p.episode == 11);
    CHECK_W(p.title, L"I Thought We Could Win");
    CHECK(!p.needsReview);

    // A season folder alone is not enough to invent an episode.
    p = parseFilename(db, nullptr,
                      L"Q:\\Video\\Futurama (1999) S04 E24\\special.mkv", cfg);
    CHECK(!p.season && !p.episode);

    // Switched off, both stay unresolved as before.
    cfg.parseFolderSeasons = false;
    p = parseFilename(db, nullptr,
                      L"Q:\\Video\\Futurama (1999) S04 E24\\Futurama - 10.mkv", cfg);
    CHECK_W(p.mediaType, L"UNKNOWN");
    CHECK(p.needsReview);
}

static void t_season_dir_names() {
    BEGIN_TEST("parse: season directory names");
    // The shape this program writes: strict and loose agree.
    const auto strict = parseSeasonDirName(L"Scrubs (2001) S02 E24");
    const auto loose = parseSeasonDirNameLoose(L"Scrubs (2001) S02 E24");
    CHECK(strict.has_value() && loose.has_value());
    if (strict && loose) {
        CHECK_W(strict->show, L"Scrubs");
        CHECK(strict->year == 2001 && strict->season == 2 && strict->eps == 24);
        CHECK_W(loose->show, L"Scrubs");
        CHECK(loose->year == 2001 && loose->season == 2 && loose->eps == 24);
    }

    // What only the loose parser accepts. Measured on the real library: of the
    // 236 directories holding TV rows, 46 match strictly and 218 loosely.
    struct Case { const wchar_t* dir; const wchar_t* show; int year, season, eps; };
    const Case cases[] = {
        { L"Dragon Ball Z Kai () S01 E", L"Dragon Ball Z Kai", 0, 1, 0 }, // empty year, no count
        { L"Dr. STONE (2019) S01 E", L"Dr. STONE", 2019, 1, 0 },          // no episode count
        { L"The Dangers in My Heart (2023) S01 E12 (complete)",
          L"The Dangers in My Heart", 2023, 1, 12 },                      // trailing note
        { L"Chainsmoker Cat (2026) S01 E12 (uncensored)", L"Chainsmoker Cat", 2026, 1, 12 },
        { L"Bewitched Season 2 1080p h265", L"Bewitched", 0, 2, 0 },      // spelled out, encode noise
        { L"Bewitched Season 1", L"Bewitched", 0, 1, 0 },
        { L"The Office (US) (2005) S03 E01", L"The Office (US)", 2005, 3, 1 }, // brackets in the name
        { L"Scrubs 2001 S1", L"Scrubs", 2001, 1, 0 },                     // bare year
        { L"Futurama S04 E24 (1999)", L"Futurama", 1999, 4, 24 },         // year after the season
        { L"Show S02 24", L"Show", 0, 2, 24 },                            // bare count
    };
    for (const auto& c : cases) {
        const auto p = parseSeasonDirNameLoose(c.dir);
        CHECK(p.has_value());
        if (!p) continue;
        CHECK_W(p->show, c.show);
        CHECK(p->year == c.year);
        CHECK(p->season == c.season);
        CHECK(p->eps == c.eps);
    }

    // Names the strict form rejects and the loose one accepts, and vice versa
    // never: loose is a superset for the fields the strict form would find.
    CHECK(!parseSeasonDirName(L"Bewitched Season 2 1080p h265").has_value());
    CHECK(!parseSeasonDirName(L"Dragon Ball Z Kai () S01 E").has_value());

    // Not season directories at all, in either form.
    for (const wchar_t* dir : { L"Random Folder", L"Video", L"TV", L"Season 1999",
                                L"2", L"" }) {
        CHECK(!parseSeasonDirNameLoose(dir).has_value());
        CHECK(!parseSeasonDirName(dir).has_value());
    }

    // A bare "Season 2" carries no show name: the caller matches it by season.
    const auto bare = parseSeasonDirNameLoose(L"Season 2");
    CHECK(bare.has_value());
    if (bare) { CHECK(bare->show.empty()); CHECK(bare->season == 2); }
}

static void t_episode_number_spellings() {
    BEGIN_TEST("rule parse: the episode number on its own");
    // "Episode NN" with no season word anywhere: the season is the folder's job,
    // and reading the number here is what lets that happen. 117 of the names this
    // library could not read are spelled this way.
    auto p = ruleParse(L"[CsRmX] Slow Start Episode 01 [BDRip 1080p HEVC FLAC].mkv");
    CHECK(p.episode == 1);
    CHECK(!p.season);
    CHECK_W(p.title, L"Slow Start");   // the "[BDRip" left by cutting at "1080p" is gone

    p = ruleParse(L"The Apothecary Diaries - Episode 25 - Maomao and Maomao "
                  L"1080p BDRip x265 FLAC 2.0 Kira [SEV].mkv");
    CHECK(p.episode == 25);
    CHECK_W(p.title, L"The Apothecary Diaries - Maomao and Maomao");

    // The "Show - NN - Episode Title" convention: the number sits between two
    // dashes instead of ending the name.
    p = ruleParse(L"[Anime Time] Dark Gathering - 001 - Yayoi Hozuki.mkv");
    CHECK(p.episode == 1);
    CHECK_W(p.title, L"Dark Gathering - Yayoi Hozuki");

    p = ruleParse(L"Fairy Tail 100 Years Quest - 017 - Strength To Live.mkv");
    CHECK(p.episode == 17);

    // A number between dashes is an episode number, not a year and not part of a
    // hyphenated title: "Apollo 13 - The True Story" has no dash before the 13.
    p = ruleParse(L"Apollo 13 - The True Story.mkv");
    CHECK(!p.episode);

    // Trailing brackets the release wrote space-separated - this library's download
    // manager appends " [8F3C21D0]" to thousands of names.
    p = ruleParse(L"CASTLE TOWN DANDELION - 09 (BD 1080P HI10 FLAC) [B6B9A1EF].MKV");
    CHECK(p.episode == 9);
    CHECK_W(p.title, L"CASTLE TOWN DANDELION");

    // None of these is a resolved row on its own: an episode with no season is
    // still a row for the folder step or the review queue.
    p = ruleParse(L"Dark Gathering - 001 - Yayoi Hozuki.mkv");
    CHECK_W(p.mediaType, L"UNKNOWN");
    CHECK(p.needsReview);
}

static void t_folder_layout() {
    BEGIN_TEST("parse: what the folders say the file is");
    Database db;
    Config cfg;

    // A bare trailing number inside a season directory is the episode (the name
    // says "01", the folder says S01).
    auto p = parseFilename(db, nullptr,
                           L"H:\\Overflow\\Video\\Anime Series (complete)\\Assault Lily Bouquet "
                           L"(2020) S01 E12\\Assault Lily Bouquet 01 [BD 1080p HEVC FLAC].mkv",
                           cfg);
    CHECK_W(p.mediaType, L"TV");
    CHECK(p.season == 1 && p.episode == 1);
    CHECK_W(p.title, L"Assault Lily Bouquet");
    CHECK(!p.needsReview);

    // The season spelled with the four digits of the year that season aired, read
    // from the *folder* - the file name here says nothing but a number.
    p = parseFilename(db, nullptr,
                      L"P:\\Animation Series\\Tom And Jerry (1940) S1940 1080p BluRay "
                      L"10bit EAC3 1 0 x265-iVy\\Tom And Jerry 02.mkv", cfg);
    CHECK_W(p.mediaType, L"TV");
    CHECK(p.season && *p.season == 1940 && p.episode == 2);

    // The same season marker in the strict season-directory name the TV job
    // recognizes when it looks for the folder it already wrote.
    const auto dir = parseSeasonDirName(L"Tom And Jerry (1950) S1950 E14");
    CHECK(dir.has_value());
    if (dir) {
        CHECK_W(dir->show, L"Tom And Jerry");
        CHECK(dir->year == 1950 && dir->season == 1950 && dir->eps == 14);
    }

    // A movie-layout folder with nothing in the name: typed MOVIE, no year
    // invented - the movies job asks TMDB and takes the year from the answer.
    p = parseFilename(db, nullptr,
                      L"H:\\Overflow\\Video\\Legacy Video\\Encode HD 3\\The Lost Boys.mkv", cfg);
    CHECK_W(p.mediaType, L"MOVIE");
    CHECK(p.year == std::nullopt);
    CHECK(!p.needsReview);
    CHECK(p.confidence > 0.0 && p.confidence < 1.0);
    CHECK_W(p.title, L"The Lost Boys");

    // "Encode HD 720p" and "Encode HD Queue" are the same folder family, and none
    // of them names a series.
    const FolderHints h = folderHints(
        L"H:\\Overflow\\Video\\Legacy Video\\Encode HD Queue\\Whisky Galore.mkv", 2);
    CHECK(h.series.empty());

    // "Video" is the root of both halves of the library, so it decides nothing, and
    // neither does the "Anime Series (unsorted)" folder above it.
    // an anime in a TV-layout folder is not typed a movie just for being under it.
    p = parseFilename(db, nullptr,
                      L"H:\\Overflow\\Video\\Anime Series (unsorted)\\Isekai Shoukan "
                      L"wa Nidome Desu 01.mkv", cfg);
    CHECK_W(p.mediaType, L"UNKNOWN");

    // A movie whose name ends in a number is still a movie: the trailing-number
    // rule only speaks inside a season directory.
    p = parseFilename(db, nullptr, L"H:\\Video\\Movies\\Apollo 13.mkv", cfg);
    CHECK_W(p.mediaType, L"MOVIE");
    CHECK(!p.episode);

    // Switched off, the folder says nothing and the row is unresolved as it was.
    cfg.parseMovieFolders = false;
    p = parseFilename(db, nullptr,
                      L"H:\\Overflow\\Video\\Legacy Video\\Encode HD 3\\The Lost Boys.mkv", cfg);
    CHECK_W(p.mediaType, L"UNKNOWN");
    CHECK(p.needsReview);
    CHECK_W(p.title, L"The Lost Boys");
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
    t_season_episode_spellings();
    t_movie_patterns();
    t_release_scrub();
    t_title_edges();
    t_unresolved();
    t_series_name_derivation();
    t_folder_season_parse();
    t_season_dir_names();
    t_episode_number_spellings();
    t_folder_layout();
    t_cache_json();
}
