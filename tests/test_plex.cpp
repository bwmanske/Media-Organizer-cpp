// tests/test_plex.cpp - the copy-preference rules and Plex pairing
#include "harness.h"
#include "core/Database.h"
#include "core/PlexCompare.h"

#include <filesystem>

using namespace mo;
namespace fs = std::filesystem;

// Builds a copy the rules can judge without touching a file system.
static CopyInfo makeCopy(const std::wstring& kind, const std::wstring& mediaType,
                         const std::wstring& codec, const std::wstring& profile,
                         int level, long long height) {
    CopyInfo c;
    c.kind = kind;
    c.mediaType = mediaType;
    c.title = L"Example";
    c.videoCodec = codec;
    c.videoProfile = profile;
    c.videoLevel = level;
    c.height = height;
    c.hasDetail = true;
    return c;
}

static CopyRules defaultRules() {
    CopyRules r;
    r.codec = r.height = r.audio = r.subs = true;
    r.movieHeight = 1080;
    r.tvHeight = 720;
    r.preferred = { L"eng", L"en" };
    return r;
}

static void t_codec_preference() {
    BEGIN_TEST("plex codec");
    const CopyInfo fav = makeCopy(L"plex", L"MOVIE", L"h264", L"High", 41, 1080);
    const CopyInfo hevc = makeCopy(L"source", L"MOVIE", L"hevc", L"Main 10", 150, 2160);
    const CopyInfo h264Other = makeCopy(L"source", L"MOVIE", L"h264", L"Main", 41, 1080);
    const CopyInfo highOtherLevel = makeCopy(L"source", L"MOVIE", L"h264", L"High", 50, 1080);

    CHECK(isPreferredH264(fav));
    CHECK(!isPreferredH264(hevc));
    CHECK(!isPreferredH264(highOtherLevel)); // right profile, wrong level
    CHECK(isPreferredH264(makeCopy(L"plex", L"MOVIE", L"h264", L"high", 41, 720)));

    CHECK(codecRank(fav) == 4);
    CHECK(codecRank(highOtherLevel) == 3);
    CHECK(codecRank(hevc) == 2);
    CHECK(codecRank(h264Other) == 1);
    CHECK(codecRank(makeCopy(L"source", L"MOVIE", L"av1", L"Main", 80, 1080)) == 1);

    const CopyRules r = defaultRules();
    CopyInfo favC = fav, hevcC = hevc;
    CHECK(r.score(favC, TitleKind::Unknown) > r.score(hevcC, TitleKind::Unknown));

    // "Prefer H.264 v4.1" was stated as an absolute, so it is not a trade-off:
    // a copy in another codec cannot win on subtitles or bitrate.
    CHECK(codecRuleWins(fav, hevc) == 1);
    CHECK(codecRuleWins(hevc, fav) == 2);
    // Between two H.264 encodes the rule says nothing, and the score decides.
    CHECK(codecRuleWins(fav, highOtherLevel) == 0);
    CHECK(codecRuleWins(hevc, makeCopy(L"plex", L"MOVIE", L"hevc", L"Main", 120, 1080)) == 0);

    // Same two encodes at the same height: the whole gap is the codec rule, and
    // switching it off leaves the two copies equal.
    const CopyInfo hevcSameHeight = makeCopy(L"source", L"MOVIE", L"hevc", L"Main 10", 150, 1080);
    CopyInfo a = fav, b = hevcSameHeight;
    CHECK(r.score(a, TitleKind::Unknown) > r.score(b, TitleKind::Unknown));
    CopyRules off = defaultRules();
    off.codec = false;
    CopyInfo c = fav, d = hevcSameHeight;
    CHECK(off.score(c, TitleKind::Unknown) == off.score(d, TitleKind::Unknown));

    // Bigger is not better: 1080p is the movie target, so a 2160p HEVC copy does
    // not beat a 1080p H.264 one on size either.
    CopyInfo e = fav, f = hevc;
    CHECK(off.score(e, TitleKind::Unknown) > off.score(f, TitleKind::Unknown));
}

static void t_size_preference() {
    BEGIN_TEST("plex size");
    const CopyRules r = defaultRules();
    // Movies aim at 1080p, TV episodes at 720p.
    CopyInfo m1080 = makeCopy(L"plex", L"MOVIE", L"h264", L"High", 41, 1080);
    CopyInfo m720 = makeCopy(L"source", L"MOVIE", L"h264", L"High", 41, 720);
    CHECK(r.score(m1080, TitleKind::Unknown) > r.score(m720, TitleKind::Unknown));

    CopyInfo t720 = makeCopy(L"plex", L"TV", L"h264", L"High", 41, 720);
    CopyInfo t1080 = makeCopy(L"source", L"TV", L"h264", L"High", 41, 1080);
    CHECK(r.score(t720, TitleKind::Unknown) > r.score(t1080, TitleKind::Unknown));

    // A very small copy still loses to one that is merely below target.
    CopyInfo t480 = makeCopy(L"source", L"TV", L"h264", L"High", 41, 480);
    CopyInfo t720b = makeCopy(L"plex", L"TV", L"h264", L"High", 41, 720);
    CHECK(r.score(t720b, TitleKind::Unknown) > r.score(t480, TitleKind::Unknown));
    const double gapBelow = r.score(t720b, TitleKind::Unknown) -
                            r.score(t480, TitleKind::Unknown);
    CopyInfo t1080b = makeCopy(L"plex", L"TV", L"h264", L"High", 41, 1080);
    CHECK(gapBelow > r.score(t1080b, TitleKind::Unknown) - r.score(t480, TitleKind::Unknown));

    // Switched off, height changes nothing.
    CopyRules noHeight = defaultRules();
    noHeight.height = false;
    CopyInfo a = m1080, b = m720;
    CHECK(noHeight.score(a, TitleKind::Unknown) == noHeight.score(b, TitleKind::Unknown));
}

static void t_audio_preference() {
    BEGIN_TEST("plex audio");
    const CopyRules r = defaultRules();
    CopyInfo eng = makeCopy(L"plex", L"MOVIE", L"h264", L"High", 41, 1080);
    eng.audio = { { L"eng", L"eac3", true } };
    CopyInfo fre = makeCopy(L"source", L"MOVIE", L"h264", L"High", 41, 1080);
    fre.audio = { { L"fre", L"ac3", true } };
    CHECK(r.score(eng, TitleKind::Unknown) > r.score(fre, TitleKind::Unknown));

    // A two-letter preference still matches the three-letter tag the file stores.
    CHECK(preferredLanguage(L"eng", { L"en" }));
    CHECK(preferredLanguage(L"en", { L"eng" }));
    CHECK(preferredLanguage(L"fra", { L"fre" })); // the 639-2/B spelling in the config
    CHECK(!preferredLanguage(L"und", { L"eng" }));

    // An untagged language is not held against a copy: most of the curated
    // library is store-bought m4v, and a missing tag says nothing.
    CopyInfo untagged = makeCopy(L"plex", L"MOVIE", L"h264", L"High", 41, 1080);
    untagged.audio = { { L"und", L"aac", true } };
    CopyInfo noAudio = makeCopy(L"plex", L"MOVIE", L"h264", L"High", 41, 1080);
    CHECK(r.score(untagged, TitleKind::Unknown) == r.score(noAudio, TitleKind::Unknown));

    CopyRules off = defaultRules();
    off.audio = false;
    CopyInfo a = eng, b = fre;
    CHECK(off.score(a, TitleKind::Unknown) == off.score(b, TitleKind::Unknown));
}

// What the measurement on the real library said: 272 of 278 curated copies are
// store-bought m4v with English audio and no subtitle track at all. That is not
// worse, and the rules must not treat it as worse.
static void t_missing_subtitles_is_not_a_penalty() {
    BEGIN_TEST("plex no subtitles");
    const CopyRules r = defaultRules();
    CopyInfo m4v = makeCopy(L"plex", L"MOVIE", L"h264", L"High", 41, 1080);
    m4v.audio = { { L"eng", L"aac", true } };
    CopyInfo mkv = makeCopy(L"source", L"MOVIE", L"h264", L"High", 40, 1080);
    mkv.audio = { { L"eng", L"ac3", true } };
    mkv.subs = { { L"eng", L"English [SDH]", true, false } };

    // The encode decides this pair: the 4.1 copy is the one this library wants,
    // and the other copy's subtitle track is not enough to overturn it.
    CHECK(r.score(m4v, TitleKind::Unknown) > r.score(mkv, TitleKind::Unknown));

    // Two copies with audio you cannot follow: there a subtitle track really is
    // the difference between watchable and not.
    CopyInfo subLess = makeCopy(L"plex", L"MOVIE", L"h264", L"High", 41, 1080);
    subLess.audio = { { L"jpn", L"aac", true } };
    CopyInfo subbed = makeCopy(L"source", L"MOVIE", L"h264", L"High", 41, 1080);
    subbed.audio = { { L"jpn", L"aac", true } };
    subbed.subs = { { L"eng", L"English", true, false } };
    CHECK(r.score(subbed, TitleKind::Unknown) > r.score(subLess, TitleKind::Unknown));
}

static void t_anime_subtitles() {
    BEGIN_TEST("plex anime subtitles");
    const CopyRules r = defaultRules();

    // Rule: anime wants English dialogue subs plus a second English track for
    // on-screen text, and the English track should be the one that turns on.
    CopyInfo full = makeCopy(L"plex", L"TV", L"h264", L"High", 41, 720);
    full.audio = { { L"jpn", L"flac", true }, { L"eng", L"ac3", false } };
    full.subs = { { L"eng", L"Dialogue", true, false },
                  { L"eng", L"Signs/Songs", false, false } };

    CopyInfo bare = makeCopy(L"source", L"TV", L"h264", L"High", 41, 720);
    bare.audio = { { L"jpn", L"flac", true }, { L"eng", L"ac3", false } };
    bare.subs = { { L"eng", L"", true, false } };

    CHECK(r.score(full, TitleKind::Anime) > r.score(bare, TitleKind::Anime));
    // ... and this is specifically the anime rules: without them the two are
    // equally acceptable.
    CHECK(r.score(full, TitleKind::Unknown) == r.score(bare, TitleKind::Unknown));
    // TMDB calling a title "Animation" is not enough to demand a signs track:
    // a Charlie Brown film is not an anime release.
    CHECK(r.score(full, TitleKind::Animation) == r.score(bare, TitleKind::Animation));

    // Signs/songs detection, from the track titles real releases carry.
    CHECK(isSignsTrack({ L"eng", L"Signs", false, false }));
    CHECK(isSignsTrack({ L"eng", L"Signs/Songs [Astral]", false, false }));
    CHECK(isSignsTrack({ L"eng", L"English Signs/Songs [CR]", false, false }));
    CHECK(isSignsTrack({ L"eng", L"Creditless", false, false }));
    CHECK(!isSignsTrack({ L"eng", L"Dialogue [Vivid]", true, false }));
    CHECK(!isSignsTrack({ L"eng", L"", true, false }));
    CHECK(!isSignsTrack({ L"eng", L"JPBD", false, false }));

    // Rule: Japanese audio is fine when English is the default subtitle track.
    CopyInfo dubFriendly = makeCopy(L"plex", L"TV", L"h264", L"High", 41, 720);
    dubFriendly.audio = { { L"jpn", L"flac", true } };
    dubFriendly.subs = { { L"eng", L"Dialogue", true, false },
                         { L"eng", L"Signs", false, false } };
    CopyInfo noDefault = makeCopy(L"source", L"TV", L"h264", L"High", 41, 720);
    noDefault.audio = { { L"jpn", L"flac", true } };
    noDefault.subs = { { L"eng", L"Dialogue", false, false },
                       { L"spa", L"Dialogue", true, false },
                       { L"eng", L"Signs", false, false } };
    CHECK(r.score(dubFriendly, TitleKind::Anime) > r.score(noDefault, TitleKind::Anime));

    // Rule: with an English dub, the signs/songs track should be the default.
    CopyInfo engDubSigns = makeCopy(L"plex", L"TV", L"h264", L"High", 41, 720);
    engDubSigns.audio = { { L"eng", L"ac3", true } };
    engDubSigns.subs = { { L"eng", L"Signs", true, false },
                         { L"eng", L"Dialogue", false, false } };
    CopyInfo engDubPlain = makeCopy(L"source", L"TV", L"h264", L"High", 41, 720);
    engDubPlain.audio = { { L"eng", L"ac3", true } };
    engDubPlain.subs = { { L"eng", L"Dialogue", true, false },
                         { L"eng", L"Signs", false, false } };
    CHECK(r.score(engDubSigns, TitleKind::Anime) > r.score(engDubPlain, TitleKind::Anime));

    // No disposition.default flag anywhere: the first track is what a player
    // turns on, and that is what the rule has to judge.
    CopyInfo firstIsSigns = makeCopy(L"plex", L"TV", L"h264", L"High", 41, 720);
    firstIsSigns.audio = { { L"eng", L"ac3", false } };
    firstIsSigns.subs = { { L"eng", L"Signs", false, false },
                          { L"eng", L"Dialogue", false, false } };
    CopyInfo firstIsDialogue = makeCopy(L"source", L"TV", L"h264", L"High", 41, 720);
    firstIsDialogue.audio = { { L"eng", L"ac3", false } };
    firstIsDialogue.subs = { { L"eng", L"Dialogue", false, false },
                             { L"eng", L"Signs", false, false } };
    CHECK(r.score(firstIsSigns, TitleKind::Anime) > r.score(firstIsDialogue, TitleKind::Anime));

    // Switched off, none of the subtitle rules apply.
    CopyRules off = defaultRules();
    off.subs = false;
    CopyInfo a = full, b = bare;
    CHECK(off.score(a, TitleKind::Anime) == off.score(b, TitleKind::Anime));
}

static void t_title_kind() {
    BEGIN_TEST("plex title kind");
    CopyInfo jpn = makeCopy(L"plex", L"TV", L"h264", L"High", 41, 720);
    jpn.audio = { { L"jpn", L"flac", true } };
    CHECK(localTitleKind(jpn) == TitleKind::Anime);

    CopyInfo cjk = makeCopy(L"plex", L"TV", L"h264", L"High", 41, 720);
    cjk.title = L"マイ・セカンド・アオハル";
    cjk.audio = { { L"eng", L"ac3", true } };
    CHECK(localTitleKind(cjk) == TitleKind::Anime);

    CopyInfo korean = makeCopy(L"plex", L"TV", L"h264", L"High", 41, 720);
    korean.audio = { { L"kor", L"aac", true } };
    CHECK(localTitleKind(korean) == TitleKind::Anime);

    CopyInfo folder = makeCopy(L"plex", L"TV", L"h264", L"High", 41, 720);
    folder.path = L"F:\\Video\\TV\\TV Anime Series\\Show Name (2021) S01E01.mkv";
    folder.audio = { { L"eng", L"ac3", true } };
    CHECK(localTitleKind(folder) == TitleKind::Anime);

    // The word in the file name is not a folder, and an empty or bare path is
    // not a loop.
    CopyInfo fileNameOnly = makeCopy(L"plex", L"TV", L"h264", L"High", 41, 720);
    fileNameOnly.path = L"F:\\Video\\TV\\Anime Summer (2019) S01E01.mkv";
    fileNameOnly.audio = { { L"eng", L"ac3", true } };
    CHECK(localTitleKind(fileNameOnly) == TitleKind::Unknown);
    CopyInfo noPath = makeCopy(L"plex", L"TV", L"h264", L"High", 41, 720);
    CHECK(localTitleKind(noPath) == TitleKind::Unknown);
    noPath.path = L"Anime.mkv";
    CHECK(localTitleKind(noPath) == TitleKind::Unknown);

    // Live action with English audio and a Latin title: nothing local says
    // anime, which is why TMDB is asked, and TMDB only ever answers "animation".
    CopyInfo live = makeCopy(L"plex", L"TV", L"h264", L"High", 41, 720);
    live.title = L"The Office";
    live.audio = { { L"eng", L"ac3", true } };
    CHECK(localTitleKind(live) == TitleKind::Unknown);

    // A dubbed release carries the original language among its audio tracks:
    // "Song of the South" on disc here has English by default plus Portuguese,
    // Spanish, Japanese, German, Italian, French and Hungarian. That is not
    // anime, so the CJK track only counts when it is the one you hear.
    CopyInfo dubbed = makeCopy(L"plex", L"MOVIE", L"h264", L"High", 41, 1080);
    dubbed.title = L"Song of the South";
    dubbed.audio = { { L"eng", L"ac3", true }, { L"por", L"ac3", false },
                     { L"spa", L"ac3", false }, { L"jpn", L"ac3", false },
                     { L"ger", L"ac3", false }, { L"ita", L"ac3", false },
                     { L"fre", L"ac3", false }, { L"hun", L"ac3", false } };
    CHECK(localTitleKind(dubbed) == TitleKind::Unknown);

    // Same track list with the Japanese track first (what a player picks): the
    // audio you hear is Japanese, so it counts again.
    CopyInfo jpFirst = dubbed;
    jpFirst.audio = { { L"jpn", L"ac3", true }, { L"eng", L"ac3", false },
                      { L"por", L"ac3", false }, { L"spa", L"ac3", false },
                      { L"ger", L"ac3", false }, { L"ita", L"ac3", false },
                      { L"fre", L"ac3", false }, { L"hun", L"ac3", false } };
    CHECK(localTitleKind(jpFirst) == TitleKind::Anime);

    // Half the tracks Japanese with nothing marked default is also a signal.
    CopyInfo half = makeCopy(L"plex", L"MOVIE", L"h264", L"High", 41, 1080);
    half.title = L"In the Mood for Love";
    half.audio = { { L"chi", L"aac", false }, { L"chi", L"aac", false },
                   { L"eng", L"aac", false } };
    CHECK(localTitleKind(half) == TitleKind::Anime);
}

static MediaFile makeRow(const std::wstring& path, const std::wstring& kind,
                         const std::wstring& title, std::optional<int> season,
                         std::optional<int> episode, std::optional<int> year,
                         long long size, const std::wstring& hash) {
    MediaFile m;
    m.filePath = path;
    m.sourceKind = kind;
    m.mediaType = season ? L"TV" : L"MOVIE";
    m.parsedTitle = title;
    m.season = season;
    m.episode = episode;
    m.year = year;
    m.fileSize = size;
    m.quickHash = hash;
    m.status = L"PARSED";
    return m;
}

static void t_pairing() {
    BEGIN_TEST("plex pairing");
    std::vector<MediaFile> rows;
    rows.push_back(makeRow(L"F:\\Video\\TV\\Show (2010) S01E01.mkv", L"plex",
                           L"Show", 1, 1, 2010, 100, L"aaaa"));
    rows.push_back(makeRow(L"H:\\Overflow\\Video\\Show S01E01.mkv", L"source",
                           L"Show", 1, 1, std::nullopt, 200, L"bbbb"));
    // A movie pair, keyed by title and year.
    rows.push_back(makeRow(L"F:\\Video\\Movies\\Film (1979).mkv", L"plex",
                           L"Film", std::nullopt, std::nullopt, 1979, 300, L"cccc"));
    rows.push_back(makeRow(L"Q:\\Video\\Film.1979.mkv", L"source",
                           L"Film", std::nullopt, std::nullopt, 1979, 400, L"dddd"));
    // Nothing uncurated to pair this one with.
    rows.push_back(makeRow(L"F:\\Video\\Movies\\Alone (2001).mkv", L"plex",
                           L"Alone", std::nullopt, std::nullopt, 2001, 50, L"eeee"));

    Config cfg;
    const auto pairs = buildPlexPairs(rows, cfg);
    CHECK(pairs.size() == 2);
    for (const auto& p : pairs) {
        CHECK(p.plex.kind == L"plex");
        CHECK(p.other.kind == L"source");
    }
    // Byte-identical copies still pair, and that is what "identical copy" means.
    std::vector<MediaFile> same;
    same.push_back(makeRow(L"F:\\Video\\Movies\\Twin (2005).mkv", L"plex", L"Twin",
                           std::nullopt, std::nullopt, 2005, 700, L"ffff"));
    same.push_back(makeRow(L"Q:\\Video\\Twin (2005).mkv", L"source", L"Twin",
                           std::nullopt, std::nullopt, 2005, 700, L"ffff"));
    const auto twins = buildPlexPairs(same, cfg);
    CHECK(twins.size() == 1);
    CHECK(twins[0].plex.quickHash == twins[0].other.quickHash);
}

static void t_verdict() {
    BEGIN_TEST("plex verdict");
    CopyRules rules;
    rules.preferred = { L"eng" };

    CopyPair p;
    p.plex = makeCopy(L"plex", L"MOVIE", L"h264", L"High", 41, 1080);
    p.other = makeCopy(L"source", L"MOVIE", L"hevc", L"Main 10", 120, 2160);
    p.plex.fileSize = 5000;
    p.other.fileSize = 9000;

    // The codec rule decides before the score is consulted: a 4K HEVC copy with
    // everything else going for it still loses to the encode the library uses.
    p.plex.score = 10;
    p.other.score = 300;
    CHECK(decidePair(p, rules) == Verdict::Plex);
    CHECK_W(p.verdict, L"keep Plex");
    CHECK_W(p.reasons.back(), L"the H.264 High 4.1 copy wins by rule");

    // Same quick hash: the same file twice, so the rules have nothing to say.
    p.reasons.clear();
    p.plex.quickHash = p.other.quickHash = L"abcd1234";
    CHECK(decidePair(p, rules) == Verdict::Identical);
    CHECK_W(p.verdict, L"identical copy");

    // Equal scores, neither copy the preferred encode: a tie, no override.
    p.reasons.clear();
    p.plex.quickHash.clear();
    p.other.quickHash.clear();
    p.plex.videoProfile = L"Main";
    p.plex.score = p.other.score = 40;
    CHECK(decidePair(p, rules) == Verdict::Tie);
    CHECK_W(p.verdict, L"tie");

    // Hashing the curated library is switchable, and then two copies of one file
    // only look equally large. The report has to say the verdict is unverified.
    p.reasons.clear();
    p.other.videoCodec = L"h264";
    p.plex.fileSize = p.other.fileSize = 5000;
    p.plex.score = 100;
    p.other.score = 90;
    CHECK(decidePair(p, rules) == Verdict::Plex);
    bool flagged = false;
    for (const auto& r : p.reasons)
        if (r.find(L"same size, unverified") != std::wstring::npos) flagged = true;
    CHECK(flagged);

    // Confirmed different sizes: no such note, the copies are different files.
    p.reasons.clear();
    p.other.fileSize = 5001;
    CHECK(decidePair(p, rules) == Verdict::Plex);
    for (const auto& r : p.reasons)
        CHECK(r.find(L"same size, unverified") == std::wstring::npos);
}

static void t_genre_cache() {
    BEGIN_TEST("plex genre cache");
    const fs::path tmp = fs::temp_directory_path() / (L"mo_genre_" + nowReportStamp());
    Database db;
    std::wstring err;
    CHECK(db.open((tmp / "g.db").wstring(), &err));
    CHECK(db.initSchema(&err));

    int anime = -999;
    std::wstring genres;
    CHECK(!db.tmdbGenreGet(L"TV|Show|2010", anime, genres)); // nothing asked yet
    db.tmdbGenrePut(L"TV|Show|2010", 1, L"Animation|Comedy");
    CHECK(db.tmdbGenreGet(L"TV|Show|2010", anime, genres));
    CHECK(anime == 1);
    CHECK_W(genres, L"Animation|Comedy");

    // "Could not tell" is stored separately from "no": a title TMDB does not
    // know must not be read as not-anime on the next run, nor asked again.
    db.tmdbGenrePut(L"MOVIE|Unknown Thing|0", -1, L"");
    CHECK(db.tmdbGenreGet(L"MOVIE|Unknown Thing|0", anime, genres));
    CHECK(anime == -1);

    db.tmdbGenrePut(L"MOVIE|Live Action|1995", 0, L"Drama");
    CHECK(db.tmdbGenreGet(L"MOVIE|Live Action|1995", anime, genres));
    CHECK(anime == 0);
    std::error_code ec;
    fs::remove_all(tmp, ec);
}

void tests_plex() {
    t_codec_preference();
    t_size_preference();
    t_audio_preference();
    t_missing_subtitles_is_not_a_penalty();
    t_anime_subtitles();
    t_title_kind();
    t_pairing();
    t_verdict();
    t_genre_cache();
}
