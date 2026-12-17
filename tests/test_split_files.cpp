// tests/test_split_files.cpp - split-file encodes: the name, the cut plan, the
// episode naming, and the two tables that stage the plan.
//
// The numbers here come from the completed Python pipeline (work/cutpoints.csv):
// a real two-episode file with a 7-minute first episode, a three-episode
// Daniel Tiger release, and the streaming masters that have no black seam at all.
#include "harness.h"
#include "core/Config.h"
#include "core/Database.h"
#include "core/SplitFiles.h"

#include <cmath>
#include <filesystem>
#include <windows.h>

namespace fs = std::filesystem;
using namespace mo;

namespace {

bool closeTo(double a, double b, double tol = 0.05) {
    return std::fabs(a - b) <= tol;
}

bool hasNote(const std::vector<std::wstring>& notes, const std::wstring& phrase) {
    for (const auto& n : notes)
        if (n.find(phrase) != std::wstring::npos) return true;
    return false;
}

SplitNameInfo nameOf(const std::wstring& file) {
    return parseSplitName(baseNameOf(file), baseNameOf(dirNameOf(file)));
}

TvdbEpisode ep(int season, int number, const std::wstring& title, int runtimeMinutes = 0) {
    TvdbEpisode e;
    e.seasonNumber = season;
    e.number = number;
    e.name = title;
    e.runtimeMinutes = runtimeMinutes;
    return e;
}

std::map<std::pair<int, int>, TvdbEpisode> episodeMap(
        const std::vector<TvdbEpisode>& list) {
    std::map<std::pair<int, int>, TvdbEpisode> out;
    for (const auto& e : list) out[{ e.seasonNumber, e.number }] = e;
    return out;
}

// ---------------------------------------------------------------------------
// 1. The name
// ---------------------------------------------------------------------------
void testName() {
    BEGIN_TEST("split name: the SuperKitties example the feature started from");
    const SplitNameInfo n = parseSplitName(
        L"SuperKitties.S01E29E30.Cat.Tree.Caper.-.Showstopper.1080p.DSNP.WEB-DL."
        L"DDP5.1.H.264-LAZY", L"SuperKitties.S01.1080p.DSNP");
    CHECK(n.multiEpisode);
    CHECK_W(n.prefix, L"SuperKitties");
    CHECK_W(n.titleRegion, L"Cat.Tree.Caper.-.Showstopper");
    CHECK(n.season == 1);
    CHECK(n.firstEpisode == 29);
    CHECK(n.lastEpisode == 30);
    CHECK(n.parts == 2);
    CHECK_W(n.seriesQuery, L"SuperKitties");
    // Everything from the resolution tag on is release chatter, and it must not
    // reach the series query or the title region.
    CHECK(n.titleRegion.find(L"1080p") == std::wstring::npos);
    CHECK(!n.prefixFromFolder);

    BEGIN_TEST("split name: one episode is not a split file");
    const SplitNameInfo one = parseSplitName(
        L"SuperKitties.S01E29.Cat.Tree.Caper.1080p.DSNP.WEB-DL.mkv", L"x");
    CHECK(!one.multiEpisode);
    CHECK(one.parts == 1);
    CHECK(one.firstEpisode == 29);
    CHECK(one.lastEpisode == 29);

    BEGIN_TEST("split name: the separators between the two episode numbers");
    for (const wchar_t* stem : { L"Show.S01E01E02.Title.1080p",
                                 L"Show.S01E01-E02.Title.1080p",
                                 L"Show.S01E01 - E02.Title.1080p",
                                 L"Show.S01E01.E02.Title.1080p" }) {
        const SplitNameInfo hit = parseSplitName(stem, L"Show S01");
        CHECK(hit.multiEpisode);
        CHECK(hit.firstEpisode == 1 && hit.lastEpisode == 2 && hit.parts == 2);
        CHECK_W(hit.prefix, L"Show");
    }

    BEGIN_TEST("split name: three episodes");
    const SplitNameInfo t = parseSplitName(
        L"S03E21-E23-Tiger Family Trip AND Visiting Grandpere AND The Tiger "
        L"Family Goes Back Home",
        L"The New Woody Woodpecker Show (1999) S03 1080p PCOCK.WEB-DL.AAC2.0.H.264-iVy");
    CHECK(t.multiEpisode);
    CHECK(t.parts == 3);
    CHECK(t.firstEpisode == 21 && t.lastEpisode == 23);
    CHECK(t.season == 3);
    // No prefix in the file name: the folder carries the series, without its
    // year, its resolution chatter or its own season token.
    CHECK(t.prefixFromFolder);
    CHECK_W(t.prefix, L"The.New.Woody.Woodpecker.Show");
    CHECK_W(t.seriesQuery, L"The New Woody Woodpecker Show");
    CHECK(t.year && *t.year == 1999);
    CHECK_W(t.titleRegion,
            L"Tiger Family Trip AND Visiting Grandpere AND The Tiger Family Goes "
            L"Back Home");

    BEGIN_TEST("split name: a year inside the prefix is kept for naming, kept out of TVDB");
    const SplitNameInfo a = parseSplitName(L"Aquaman.1967.S01E01E02.Title.1080p", L"x");
    CHECK(a.multiEpisode);
    CHECK(a.year && *a.year == 1967);
    CHECK_W(a.prefix, L"Aquaman.1967");
    CHECK_W(a.seriesQuery, L"Aquaman");

    BEGIN_TEST("split name: not a split file at all");
    CHECK(parseSplitName(L"Big.Buck.Bunny.2008.1080p.Bluray", L"Movies").core.empty());
    // A season folder token with no episode numbers is a season, not a split file.
    CHECK(!parseSplitName(L"Show S01 The Beginning", L"Show S01").multiEpisode);
    CHECK(!isMultiEpisodeName(
        L"\\srv\\share\\TV\\Show\\Season 01\\Show.S01E29.Title.mkv"));
    CHECK(isMultiEpisodeName(
        L"\\srv\\share\\TV\\Show\\Season 01\\Show.S01E29E30.Title.mkv"));
    CHECK(isMultiEpisodeName(
        L"\\srv\\share\\TV\\Show\\Season 01\\Show.S01E29-E30.Title.mkv"));

    BEGIN_TEST("split name: part count is bounded");
    CHECK(splitPartCount(1, 2) == 2);
    CHECK(splitPartCount(1, 3) == 3);
    CHECK(splitPartCount(5, 5) == 2);    // a label naming one episode is not split
    CHECK(splitPartCount(1, 9) == 4);    // more than that is a numbering slip
    CHECK(splitPartCount(30, 29) == 2);  // a backwards range cannot cut backwards
}

// ---------------------------------------------------------------------------
// 2. Black frames and the cut plan
// ---------------------------------------------------------------------------
void testBlackFrames() {
    BEGIN_TEST("blackdetect output parses");
    const auto ivs = parseBlackDetect(
        "[Parsed_blackdetect_0 @ 0x55b1] black_start:31.417 black_end:32.083 "
        "black_duration:0.666\n"
        "[Parsed_blackdetect_0 @ 0x55b1] black_start:472.000 black_end:475.250 "
        "black_duration:3.250\n"
        "frame= 1234 fps= 12 q=-0.0 size=N/A time=00:22:19.44\n");
    CHECK(ivs.size() == 2);
    if (ivs.size() == 2) {
        CHECK(closeTo(ivs[0].start, 31.417));
        CHECK(closeTo(ivs[0].end, 32.083));
        CHECK(closeTo(ivs[1].start, 472.0));
    }
    CHECK(parseBlackDetect("no filters reported anything").empty());

    BEGIN_TEST("black intervals merge across a short gap only");
    std::vector<BlackInterval> in{ {100.0, 101.0}, {102.0, 104.0}, {470.0, 472.0} };
    const auto merged = mergeBlackIntervals(in, 2.0);
    CHECK(merged.size() == 2);
    if (merged.size() == 2) {
        CHECK(closeTo(merged[0].start, 100.0));
        CHECK(closeTo(merged[0].end, 104.0));
        CHECK(closeTo(merged[1].start, 470.0));
    }
    // Unordered input still merges (three windows are concatenated, not sorted).
    const auto merged2 = mergeBlackIntervals({ {470.0, 472.0}, {100.0, 101.0} }, 2.0);
    CHECK(merged2.size() == 2);
    CHECK(mergeBlackIntervals({}, 2.0).empty());

    BEGIN_TEST("scan windows: head, middle, tail - or the whole short file");
    CutOptions o;
    const auto wide = blackScanWindows(2700.0, o);
    CHECK(wide.size() == 3);
    if (wide.size() == 3) {
        CHECK(closeTo(wide[0].start, 0.0));
        CHECK(closeTo(wide[0].end, 240.0));
        CHECK(closeTo(wide[1].start, 2700.0 / 2.0 - 240.0));
        CHECK(closeTo(wide[1].end, 2700.0 / 2.0 + 240.0));
        CHECK(closeTo(wide[2].start, 2700.0 - 240.0));
        CHECK(closeTo(wide[2].end, 2700.0));
    }
    const auto whole = blackScanWindows(600.0, o);
    CHECK(whole.size() == 1);
    if (!whole.empty()) {
        CHECK(closeTo(whole[0].start, 0.0));
        CHECK(closeTo(whole[0].end, 600.0));
    }
    CHECK(blackScanWindows(0.0, o).empty());

    BEGIN_TEST("the config decides the detector's thresholds");
    Config cfg;
    cfg.splitBlackSeconds = 1.2;
    cfg.splitBlackPixelPercent = 20;
    cfg.splitScanWindowSeconds = 300;
    cfg.splitScanTimeoutSeconds = 900;
    cfg.splitAllowEstimatedCuts = false;
    const CutOptions c = cutOptionsFrom(cfg);
    CHECK(closeTo(c.minBlackSeconds, 1.2));
    CHECK(c.pixelThresholdPercent == 20);
    CHECK(closeTo(c.windowSeconds, 300.0));
    CHECK(c.scanTimeoutSeconds == 900);
    CHECK(!c.allowEstimatedCuts);
}

void testCutPlan() {
    CutOptions o;

    BEGIN_TEST("cut plan: two episodes with a real seam, an intro and credits");
    // The first real SuperKitties-style cut: a 7-minute episode, then a longer one.
    const CutPlan p = planCutBounds(
        1339.88, 2, {11.0, 11.0},
        { {30.0, 31.417}, {472.0, 475.25}, {1270.0, 1276.0} }, o);
    CHECK(p.ok);
    CHECK_W(p.status, L"ok");
    CHECK(p.notes.empty());
    CHECK(p.bounds.size() == 3);
    if (p.bounds.size() == 3) {
        // The content starts at the END of the first black, and ends at the START
        // of the last one.
        CHECK(closeTo(p.bounds[0], 31.417));
        CHECK(closeTo(p.bounds[1], 473.625));   // the middle of the seam's black
        CHECK(closeTo(p.bounds[2], 1270.0));
    }
    CHECK(p.lengths.size() == 2);
    if (p.lengths.size() == 2) {
        CHECK(closeTo(p.lengths[0], 442.208));
        CHECK(closeTo(p.lengths[1], 796.375));
    }

    BEGIN_TEST("cut plan: no intro found keeps the front of the file, and says so");
    const CutPlan p2 = planCutBounds(
        1339.88, 2, {11.0, 11.0}, { {472.0, 475.25}, {1270.0, 1276.0} }, o);
    CHECK(p2.ok);
    CHECK_W(p2.status, L"flag");
    CHECK(hasNote(p2.notes, L"file start"));
    if (p2.bounds.size() == 3) CHECK(closeTo(p2.bounds[0], 0.0));

    BEGIN_TEST("cut plan: credits found in the tail, and the last one wins");
    // A bumper inside the tail window must not cut the final episode short of its
    // own ending: the LAST black in the window is the end of the content.
    const CutPlan p3 = planCutBounds(
        1339.88, 2, {11.0, 11.0},
        { {30.0, 31.417}, {472.0, 475.25}, {1120.0, 1124.0}, {1270.0, 1276.0} }, o);
    CHECK(p3.ok);
    if (p3.bounds.size() == 3) CHECK(closeTo(p3.bounds[2], 1270.0));

    BEGIN_TEST("cut plan: three episodes, two real seams");
    const CutPlan p4 = planCutBounds(
        2700.0, 3, {11.0, 11.0, 11.0},
        { {20.0, 21.0}, {890.0, 892.0}, {1780.0, 1782.0}, {2600.0, 2610.0} }, o);
    CHECK(p4.ok);
    CHECK_W(p4.status, L"ok");
    CHECK(p4.bounds.size() == 4);
    if (p4.bounds.size() == 4) {
        CHECK(closeTo(p4.bounds[0], 21.0));
        CHECK(closeTo(p4.bounds[1], 891.0));
        CHECK(closeTo(p4.bounds[2], 1781.0));
        CHECK(closeTo(p4.bounds[3], 2600.0));
    }

    BEGIN_TEST("cut plan: a streaming master with no black at all splits by proportion");
    // SuperKitties, Paw Patrol, Daniel Tiger, Spidey and PJ Masks masters have no
    // frame black enough for the filter. The plan is still made, and flagged.
    const CutPlan p5 = planCutBounds(1340.0, 2, {}, {}, o);
    CHECK(p5.ok);
    CHECK_W(p5.status, L"flag");
    CHECK(hasNote(p5.notes, L"no blacks"));
    CHECK(hasNote(p5.notes, L"proportions"));
    CHECK(p5.bounds.size() == 3);
    if (p5.bounds.size() == 3) {
        CHECK(closeTo(p5.bounds[0], 0.0));
        CHECK(closeTo(p5.bounds[1], 670.0));
        CHECK(closeTo(p5.bounds[2], 1340.0));
    }

    BEGIN_TEST("cut plan: estimated cuts switched off leaves the file unplanned");
    CutOptions strict = o;
    strict.allowEstimatedCuts = false;
    const CutPlan p6 = planCutBounds(1340.0, 2, {}, {}, strict);
    CHECK(!p6.ok);
    CHECK_W(p6.status, L"flag");
    CHECK(p6.bounds.empty());
    CHECK(p6.error.find(L"estimated cuts are switched off") != std::wstring::npos);

    BEGIN_TEST("cut plan: a soft fade found by the looser second pass");
    int softCalls = 0;
    double softLo = 0.0, softHi = 0.0;
    // A stand-in for the second ffmpeg pass: whatever window it is asked about,
    // it answers with that window's soft fades. The first (strict) pass found
    // nothing at all in this file, which is what a soft-fade master looks like.
    const SoftScanFn soft = [&](double start, double end) {
        ++softCalls;
        softLo = start;
        softHi = end;
        std::vector<BlackInterval> out;
        if (start <= 330.0) out.push_back({120.0, 122.0});            // soft intro
        if (end >= 1200.0) out.push_back({1290.0, 1294.0});           // soft ending
        if (start <= 669.0 && end >= 669.0) out.push_back({668.0, 670.0}); // seam
        return out;
    };
    const CutPlan p7 = planCutBounds(1340.0, 2, {}, {}, o, soft);
    CHECK(p7.ok);
    CHECK(p7.bounds.size() == 3);
    if (p7.bounds.size() == 3) {
        CHECK(closeTo(p7.bounds[0], 122.0));   // the soft intro, then the seam
        CHECK(closeTo(p7.bounds[1], 669.0));
        CHECK(closeTo(p7.bounds[2], 1290.0));
    }
    CHECK(hasNote(p7.notes, L"soft fade"));
    // The soft pass is asked about a window around the proportional target, not
    // about the whole file: re-scanning everything at the loose threshold would
    // find every dim shot in the episode.
    CHECK(softCalls >= 1);
    CHECK(softHi - softLo <= 2.0 * 130.0 + 1.0);
    CHECK(softLo < 669.0 && softHi > 669.0);

    BEGIN_TEST("cut plan: a soft seam outside the content span is refused");
    const SoftScanFn bad = [](double start, double) {
        // Only the seam window is asked, and what it reports sits past the end of
        // the content: a real black, but one that belongs to the credits.
        if (start > 1000.0) return std::vector<BlackInterval>{};
        return std::vector<BlackInterval>{ {1310.0, 1315.0} };
    };
    const CutPlan p8 = planCutBounds(1340.0, 2, {}, {}, o, bad);
    CHECK(p8.ok);
    // The soft seam is rejected and the proportional split stands, with its note.
    if (p8.bounds.size() == 3) CHECK(closeTo(p8.bounds[1], 670.0));
    CHECK(hasNote(p8.notes, L"proportions"));

    BEGIN_TEST("cut plan: candidates that fit the shape badly are rejected");
    // Two blacks far to one side of both targets describe bumpers, not seams: the
    // proportional split is the safer answer, and it says which it used.
    const CutPlan p9 = planCutBounds(
        2700.0, 3, {11.0, 11.0, 11.0},
        { {20.0, 21.0}, {300.0, 302.0}, {340.0, 342.0}, {2600.0, 2610.0} }, o);
    CHECK(p9.ok);
    CHECK(hasNote(p9.notes, L"proportions"));
    if (p9.bounds.size() == 4) CHECK(closeTo(p9.bounds[1], 21.0 + (2600.0 - 21.0) / 3.0));

    BEGIN_TEST("cut plan: a file too short to split reports an error");
    const CutPlan p10 = planCutBounds(40.0, 2, {}, {}, o);
    CHECK(!p10.ok);
    CHECK_W(p10.status, L"error");
    // The message says what was too short, and what it needed: "too short" on its
    // own left the number in a log line somewhere else.
    CHECK(p10.error.find(L"content span too short to split") != std::wstring::npos);
    CHECK(p10.error.find(L"40") != std::wstring::npos);
    CHECK(p10.error.find(L"160") != std::wstring::npos);
    const CutPlan p11 = planCutBounds(0.0, 2, {}, {}, o);
    CHECK(!p11.ok);
    const CutPlan p12 = planCutBounds(1340.0, 1, {}, {}, o);
    CHECK(!p12.ok);

    BEGIN_TEST("cut plan: one black gap on a short file is cut, not reported");
    // The limitation this replaces: the intro window reaches 260 s in and the tail
    // window starts 250 s before the end, so on a 5-minute file the one gap in the
    // file answers both searches. Measured from that gap to itself the content span
    // is negative, and the row stopped as an error row. It is one seam.
    const CutPlan p10b = planCutBounds(300.0, 2, {}, { {148.0, 152.0} }, o);
    CHECK(p10b.ok);
    CHECK_W(p10b.status, L"flag");
    CHECK(hasNote(p10b.notes, L"cut there"));
    CHECK(p10b.bounds.size() == 3);
    if (p10b.bounds.size() == 3) {
        CHECK(closeTo(p10b.bounds[0], 0.0));      // both edges fall back to the file
        CHECK(closeTo(p10b.bounds[1], 150.0));    // the gap's middle, where it is
        CHECK(closeTo(p10b.bounds[2], 300.0));
    }

    BEGIN_TEST("cut plan: a short file keeps its intro when the tail edge does not fit");
    // Two blacks, but the tail window is not a tail on a short file: the second gap
    // is the seam, not the credits. The intro cut is the one worth keeping - the
    // front of the file is where an intro is - and the end of the file is the end.
    const CutPlan p10c = planCutBounds(300.0, 2, {}, { {5.0, 8.0}, {148.0, 152.0} }, o);
    CHECK(p10c.ok);
    CHECK_W(p10c.status, L"flag");
    CHECK(hasNote(p10c.notes, L"credits edge dropped"));
    CHECK(p10c.bounds.size() == 3);
    if (p10c.bounds.size() == 3) {
        CHECK(closeTo(p10c.bounds[0], 8.0));
        CHECK(closeTo(p10c.bounds[1], 150.0));
        CHECK(closeTo(p10c.bounds[2], 300.0));
    }

    BEGIN_TEST("cut plan: two edges far apart are still both used on a long file");
    // The ordinary case must not be touched by the short-file fallback: an intro
    // black and a credits black on a real episode keep both edges.
    const CutPlan p10d = planCutBounds(
        900.0, 2, {}, { {20.0, 22.0}, {450.0, 454.0}, {860.0, 870.0} }, o);
    CHECK(p10d.ok);
    CHECK_W(p10d.status, L"ok");
    CHECK(p10d.notes.empty());
    if (p10d.bounds.size() == 3) {
        CHECK(closeTo(p10d.bounds[0], 22.0));
        CHECK(closeTo(p10d.bounds[1], 452.0));
        CHECK(closeTo(p10d.bounds[2], 860.0));
    }

    BEGIN_TEST("runtime ratios are relative, and one unknown makes them even");
    const auto even = runtimeRatios({11.0, 11.0});
    CHECK(even.size() == 2 && closeTo(even[0], 0.5));
    const auto skew = runtimeRatios({10.0, 30.0});
    CHECK(skew.size() == 2 && closeTo(skew[0], 0.25) && closeTo(skew[1], 0.75));
    // An episode TVDB does not list cannot be given a length of zero.
    const auto unknown = runtimeRatios({11.0, 0.0});
    CHECK(unknown.size() == 2 && closeTo(unknown[0], 0.5) && closeTo(unknown[1], 0.5));
    CHECK(runtimeRatios({}).empty());

    BEGIN_TEST("seam targets follow the span, not the clock");
    const auto t = seamTargets(30.0, 1230.0, {0.25, 0.75});
    CHECK(t.size() == 1 && closeTo(t[0], 330.0));
    const auto t3 = seamTargets(0.0, 900.0, {1.0 / 3.0, 1.0 / 3.0, 1.0 / 3.0});
    CHECK(t3.size() == 2 && closeTo(t3[0], 300.0) && closeTo(t3[1], 600.0));
    CHECK(seamTargets(0.0, 900.0, {1.0}).empty());
}

// ---------------------------------------------------------------------------
// 3. What each part is called
// ---------------------------------------------------------------------------
void testNaming() {
    BEGIN_TEST("an episode title becomes the dot form the release naming uses");
    CHECK_W(sanitizeEpisodeTitle(L"He Followed Me Home."), L"He.Followed.Me.Home");
    CHECK_W(sanitizeEpisodeTitle(L"Cat/Tree: Caper?" ), L"Cat-Tree.Caper");
    CHECK_W(sanitizeEpisodeTitle(L"  Too   Many  Spaces  "), L"Too.Many.Spaces");
    CHECK_W(sanitizeEpisodeTitle(L""), L"");

    BEGIN_TEST("the episode token, widened when the number needs it");
    CHECK_W(episodeToken(1, 29), L"S01E29");
    CHECK_W(episodeToken(12, 5), L"S12E05");
    CHECK_W(episodeToken(1, 100), L"S01E100");

    BEGIN_TEST("a release's title region splits into the two episode titles");
    auto sp = splitTitleRegion(L"Cat.Tree.Caper.-.Showstopper");
    CHECK_W(sp.first, L"Cat Tree Caper");
    CHECK_W(sp.second, L"Showstopper");
    // Daniel Tiger releases spell the two titles with AND between them.
    sp = splitTitleRegion(L"Daniel's Birthday AND Picnic");
    CHECK_W(sp.first, L"Daniel's Birthday");
    CHECK_W(sp.second, L"Picnic");
    sp = splitTitleRegion(L"Meet the Reaper Skeletons in the Water Closet & Opposite Day");
    CHECK_W(sp.first, L"Meet the Reaper Skeletons in the Water Closet");
    CHECK_W(sp.second, L"Opposite Day");
    // An ampersand inside one dotted token still separates the titles.
    sp = splitTitleRegion(L"Get.Out.of.My.Head!&Look.Alive!");
    CHECK_W(sp.first, L"Get Out of My Head!");
    CHECK_W(sp.second, L"Look Alive!");
    // Two separators of the same kind: which title is which is not decidable.
    CHECK(splitTitleRegion(L"A.-.B.-.C").first.empty());
    CHECK(splitTitleRegion(L"just one title").first.empty());

    BEGIN_TEST("the output folder mirrors the source under \"<root> - Output\"");
    const std::wstring src =
        L"\\srv\\share\\Overflow\\Split File Encodes\\Show S01\\Show.S01E01E02.mkv";
    CHECK_W(splitOutputDir(src, L"\\srv\\share\\Overflow\\Split File Encodes", L""),
            L"\\srv\\share\\Overflow\\Split File Encodes - Output\\Show S01");
    CHECK_W(splitOutputDir(src, L"\\srv\\share\\Overflow\\Split File Encodes",
                           L"D:\\Split Out"),
            L"D:\\Split Out\\Show S01");
    // Not found under a root at all: the outputs sit beside their source.
    CHECK_W(splitOutputDir(src, L"", L""),
            L"\\srv\\share\\Overflow\\Split File Encodes\\Show S01 - Output");

    BEGIN_TEST("episodes are matched, renumbered by TVDB when the titles say so");
    // The release label says S01E29E30; the titles TVDB has for those names are
    // E30 and E31. The titles win, and the row says it was renumbered.
    const auto eps = episodeMap({
        ep(1, 30, L"Cat Tree Caper", 11),
        ep(1, 31, L"Showstopper", 11),
    });
    SplitNameInfo n;
    n.prefix = L"SuperKitties";
    n.titleRegion = L"Cat.Tree.Caper.-.Showstopper";
    n.season = 1;
    n.firstEpisode = 29;
    n.lastEpisode = 30;
    n.parts = 2;
    n.multiEpisode = true;
    std::vector<std::wstring> notes;
    const auto refs = matchSplitEpisodes(eps, n, notes);
    CHECK(refs.size() == 2);
    if (refs.size() == 2) {
        CHECK(refs[0].episode == 30 && refs[1].episode == 31);
        CHECK_W(refs[0].name, L"Cat Tree Caper");
        CHECK_W(refs[0].nameFrom, L"TVDB");
        CHECK(refs[0].runtimeMinutes == 11);
    }
    CHECK(hasNote(notes, L"renumbered"));

    BEGIN_TEST("no TVDB list: the numbering the label spells, the names the release says");
    notes.clear();
    const auto fallback = matchSplitEpisodes({}, n, notes);
    CHECK(fallback.size() == 2);
    if (fallback.size() == 2) {
        CHECK(fallback[0].episode == 29 && fallback[1].episode == 30);
        CHECK_W(fallback[0].name, L"Cat Tree Caper");
        CHECK_W(fallback[1].name, L"Showstopper");
        CHECK_W(fallback[0].nameFrom, L"filename");
    }
    CHECK(hasNote(notes, L"not listed on TVDB"));

    BEGIN_TEST("a partial TVDB list still numbers by the label and names from TVDB");
    notes.clear();
    const auto partial = matchSplitEpisodes(
        episodeMap({ ep(1, 29, L"Cat Tree Caper", 11), ep(1, 30, L"Showstopper", 12) }),
        n, notes);
    CHECK(partial.size() == 2);
    if (partial.size() == 2) {
        CHECK(partial[0].episode == 29 && partial[1].episode == 30);
        CHECK_W(partial[0].name, L"Cat Tree Caper");
        CHECK_W(partial[1].nameFrom, L"TVDB");
    }

    BEGIN_TEST("too many title matches is reported, not guessed at");
    notes.clear();
    SplitNameInfo three = n;
    three.lastEpisode = 31;
    three.parts = 3;
    const auto many = matchSplitEpisodes(episodeMap({
        ep(1, 30, L"Cat Tree Caper"), ep(1, 31, L"Showstopper"),
    }), three, notes);
    CHECK(many.size() == 3);
    // No numbering could be confirmed for three parts, so the label's stands.
    if (many.size() == 3) {
        CHECK(many[0].episode == 29 && many[2].episode == 31);
        CHECK_W(many[0].nameFrom, L"filename");
    }
    CHECK(hasNote(notes, L"titles found for only two"));
}

void testChunks() {
    BEGIN_TEST("one chunk per episode, named <prefix>.SxxExx-<Title>.mp4");
    SplitNameInfo n;
    n.prefix = L"SuperKitties";
    n.season = 1;
    n.firstEpisode = 29;
    n.lastEpisode = 30;
    n.parts = 2;
    std::vector<SplitEpisodeRef> refs{
        {1, 29, L"Cat Tree Caper", L"TVDB", 11},
        {1, 30, L"Showstopper", L"TVDB", 11},
    };
    const auto chunks = buildChunks(n, L"\\out\\Show S01", refs);
    CHECK(chunks.size() == 2);
    if (chunks.size() == 2) {
        CHECK_W(chunks[0].outPath,
                L"\\out\\Show S01\\SuperKitties.S01E29-Cat.Tree.Caper.mp4");
        CHECK_W(chunks[1].outPath,
                L"\\out\\Show S01\\SuperKitties.S01E30-Showstopper.mp4");
        CHECK(chunks[0].which == 1 && chunks[1].which == 2);
        CHECK(chunks[0].title == L"Cat.Tree.Caper");
    }

    BEGIN_TEST("the same output path is never planned twice");
    // TVDB does list one episode name under two numbers; two encodes writing one
    // file would leave whichever ran last as the only survivor.
    std::vector<SplitEpisodeRef> dup{
        {1, 5, L"I Am Sacagawea", L"TVDB", 11},
        {1, 6, L"I Am Sacagawea", L"TVDB", 11},
    };
    SplitNameInfo n2 = n;
    n2.season = 1;
    n2.firstEpisode = 5;
    n2.lastEpisode = 6;
    const auto twins = buildChunks(n2, L"\\out", dup);
    CHECK(twins.size() == 2);
    if (twins.size() == 2) CHECK(twins[0].outPath != twins[1].outPath);

    BEGIN_TEST("no prefix: the episode token opens the name");
    SplitNameInfo bare = n;
    bare.prefix.clear();
    const auto bareChunks = buildChunks(bare, L"\\out",
                                        { {1, 29, L"Cat Tree Caper", L"TVDB", 11},
                                          {1, 30, L"", L"filename", 0} });
    CHECK(bareChunks.size() == 2);
    if (bareChunks.size() == 2) {
        CHECK_W(baseNameOf(bareChunks[0].outPath), L"S01E29-Cat.Tree.Caper.mp4");
        CHECK_W(baseNameOf(bareChunks[1].outPath), L"S01E30.mp4");
    }
}

void testTables() {
    BEGIN_TEST("the tab's tables and the report have one shape");
    CHECK(splitSourceColumns().size() == 11);
    CHECK(splitChunkColumns().size() == 10);

    SplitSourceRow src;
    src.sourcePath = L"\\srv\\a.mkv";
    src.seriesQuery = L"Show";
    src.tvdbSeries = L"Show#1234";
    src.outDir = L"\\srv\\x - Output";
    src.detectStatus = L"flag";
    src.notes = L"content taken from file start";
    src.season = 1;
    src.epFirst = 29;
    src.epLast = 30;
    src.parts = 2;
    src.duration = 1339.88;
    src.bounds = L"31.42,473.63,1270.00";
    src.lengths = L"442.2,796.4";
    SplitChunkRow c;
    c.sourcePath = src.sourcePath;
    c.which = 1;
    c.season = 1;
    c.episode = 29;
    c.title = L"Cat.Tree.Caper";
    c.outPath = L"\\srv\\x - Output\\Show.S01E29-Cat.Tree.Caper.mp4";
    c.status = L"planned";
    c.start = 31.417;
    c.stop = 473.625;
    c.length = 442.208;
    const auto cells = splitSourceCells(src, {c});
    CHECK(cells.size() == splitSourceColumns().size());
    CHECK_W(cells[0], L"Show#1234");
    CHECK_W(cells[2], L"S01E29");
    CHECK_W(cells[9], L"flag");
    CHECK_W(cells[6], L"31.42,473.63,1270.00");
    const auto chunkCells = splitChunkCells(c);
    CHECK(chunkCells.size() == splitChunkColumns().size());
    CHECK_W(chunkCells[0], L"S01E29");
    CHECK_W(chunkCells[5], L"442.2");
    CHECK_W(chunkCells[7], L"planned");
    // A finished chunk shows what the output actually measured, beside the plan.
    c.hasMeasured = true;
    c.measured = 443.9;
    CHECK(splitChunkCells(c)[8].find(L"measured 443.9") != std::wstring::npos);
}

void testDatabase() {
    BEGIN_TEST("the split plan round-trips through the database");
    const fs::path dir = scratchDir(L"mo_split_db");
    std::error_code ec;
    fs::create_directories(dir, ec);
    Database db;
    std::wstring err;
    CHECK(db.open((dir / L"mo.db").wstring(), &err));
    CHECK(db.initSchema(&err));

    SplitSourceRow src;
    src.sourcePath = L"\\srv\\share\\Show.S01E29E30.mkv";
    src.seriesQuery = L"Show";
    src.tvdbSeries = L"Show#1234";
    src.prefix = L"Show";
    src.outDir = L"\\srv\\share - Output";
    src.detectStatus = L"flag";
    src.notes = L"content taken from file start";
    src.year = 1967;
    src.season = 1;
    src.epFirst = 29;
    src.epLast = 30;
    src.parts = 2;
    src.duration = 1339.88;
    src.bounds = L"31.417,473.625,1270.000";
    src.lengths = L"442.2,796.4";
    CHECK(db.upsertSplitSource(src, &err));

    SplitSourceRow back;
    CHECK(db.getSplitSource(src.sourcePath, back));
    CHECK_W(back.tvdbSeries, L"Show#1234");
    CHECK_W(back.bounds, L"31.417,473.625,1270.000");
    CHECK_W(back.detectStatus, L"flag");
    CHECK(back.year && *back.year == 1967);
    CHECK(closeTo(back.duration, 1339.88));
    CHECK(back.parts == 2 && back.epLast == 30);
    CHECK(!back.plannedAt.empty());
    // The key is the path: a second pass updates rather than duplicates.
    src.detectStatus = L"ok";
    CHECK(db.upsertSplitSource(src, &err));
    CHECK(db.splitSources().size() == 1);
    CHECK_W(db.splitSources().front().detectStatus, L"ok");
    CHECK(!db.getSplitSource(L"\\srv\\share\\nope.mkv", back));

    std::vector<SplitChunkRow> chunks;
    for (int i = 1; i <= 2; ++i) {
        SplitChunkRow c;
        c.sourcePath = src.sourcePath;
        c.which = i;
        c.season = 1;
        c.episode = 28 + i;
        c.title = i == 1 ? L"Cat.Tree.Caper" : L"Showstopper";
        c.outPath = L"\\srv\\share - Output\\Show.S01E" + std::to_wstring(28 + i) +
                    L".mp4";
        c.status = L"planned";
        c.start = i == 1 ? 31.417 : 473.625;
        c.stop = i == 1 ? 473.625 : 1270.0;
        c.length = i == 1 ? 442.2 : 796.4;
        chunks.push_back(c);
    }
    CHECK(db.replaceSplitChunks(src.sourcePath, chunks, &err));
    CHECK(db.splitChunks().size() == 2);
    const auto planned = db.splitChunks(L"planned");
    CHECK(planned.size() == 2);
    auto tallies = db.splitTallies();
    CHECK(tallies.sources == 1);
    CHECK(tallies.planned == 2 && tallies.done == 0 && tallies.flagged == 0);

    // An encode pass records the first chunk; the next plan keeps that record.
    long long firstId = 0;
    for (const auto& c : db.splitChunks())
        if (c.which == 1) firstId = c.id;
    CHECK(firstId != 0);
    CHECK(db.setSplitChunkOutcome(firstId, L"done", 442.5, true, L"",
                                  L"\\log\\encode-1.log", 95.0));
    SplitChunkRow done;
    CHECK(db.splitChunkById(firstId, done));
    CHECK_W(done.status, L"done");
    CHECK(done.hasMeasured && closeTo(done.measured, 442.5));
    CHECK(closeTo(done.encodeSeconds, 95.0));

    // A re-plan (here: TVDB renumbered the second episode) must not undo the work.
    chunks[1].episode = 31;
    chunks[1].outPath = L"\\srv\\share - Output\\Show.S01E31.mp4";
    chunks[1].note = L"renumbered by TVDB";
    CHECK(db.replaceSplitChunks(src.sourcePath, chunks, &err));
    const auto after = db.splitChunks();
    CHECK(after.size() == 2);
    int doneCount = 0;
    for (const auto& c : after) {
        if (c.status == L"done") {
            ++doneCount;
            CHECK(c.which == 1);
            CHECK(c.hasMeasured && closeTo(c.measured, 442.5));
        } else {
            CHECK(c.episode == 31);
            CHECK(c.note.find(L"renumbered") != std::wstring::npos);
        }
    }
    CHECK(doneCount == 1);
    const auto t2 = db.splitTallies();
    CHECK(t2.planned == 1 && t2.done == 1);

    // A done chunk the new plan no longer asks for keeps its record of the file
    // it made, so the output is not lost track of - and the re-planned chunk
    // starts over as "planned".
    CHECK(db.replaceSplitChunks(src.sourcePath, { chunks[1] }, &err));
    const auto finalRows = db.splitChunks();
    CHECK(finalRows.size() == 2);
    bool keptDone = false, rePlanned = false;
    for (const auto& c : finalRows) {
        if (c.status == L"done" && c.which == 1) keptDone = true;
        if (c.status == L"planned" && c.episode == 31) rePlanned = true;
    }
    CHECK(keptDone);
    CHECK(rePlanned);

    db.close();
    fs::remove_all(dir, ec);
}

} // namespace

void tests_split_files() {
    testName();
    testBlackFrames();
    testCutPlan();
    testNaming();
    testChunks();
    testTables();
    testDatabase();
}
