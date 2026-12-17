// src/core/SplitFiles.h - split-file encodes: one file that holds two (or three)
// episodes, and the part of that file each episode occupies.
//
// A release like
//   SuperKitties.S01E29E30.Cat.Tree.Caper.-.Showstopper.1080p.DSNP.WEB-DL...mkv
//   Daniel.Tiger's.Neighborhood.S01E01-E02-Daniel's.Birthday.AND.Picnic.1080p.mkv
// is one Matroska file with both episodes concatenated, usually with a show
// intro at the front, interstitial bumps between the episodes, and credit
// bumpers at the end. The ordinary TV organize job cannot file such a file: it
// parses as the *first* episode only, so the second episode is invisible and the
// file is renamed as if it were one episode. This module recognizes those files
// and works out, in seconds, which part of the file each episode is - which is
// what a re-encode into one file per episode needs.
//
// Three sources of truth, used in this order:
//   1. the file name - season, the two or three episode numbers, the release's
//      own title region, and where the release tags start;
//   2. TheTVDB - the real episode numbers and names for that series, plus each
//      episode's runtime. Names win over the release label, which is frequently
//      off by one ("S05E14E15" holding TVDB E15 and E16). Runtimes are ONLY ever
//      used as ratios of the content span: for kids series TVDB lists aggregate
//      block lengths, not one episode's length, so an absolute target built from
//      them is meaningless;
//   3. the file itself - ffmpeg's `blackdetect` filter over three windows of the
//      file (head, middle, tail; a whole-file scan of a 45-minute 1080p file is
//      far too slow). A real seam between two broadcast episodes is one
//      fade-to-black followed by one fade-from-black, so the candidate pool is
//      the midpoints of merged black intervals, and the ends of the content are
//      the END of the first black and the START of the last one.
//
// Where there is no black seam at all - streaming-service masters (SuperKitties,
// Paw Patrol, Daniel Tiger, Spidey, PJ Masks) have none at any threshold - the
// plan falls back to a looser soft-fade rescan around each proportional target,
// and failing that to a proportional even split. Every estimated cut is flagged
// for a human look rather than skipped: an estimated cut that is wrong by a few
// seconds is worth more than no output at all, and the flag says spot-check it.
//
// Port of the user's completed Python pipeline (907 sources -> 1,669 outputs,
// final audit good=1669 wrong=0 missing=0). The contracts that pipeline proved
// are kept here: flag rather than skip, name from TVDB not the release label,
// keep output paths unique, and never let a runtime number set an absolute cut.
#pragma once

#include "core/Config.h"
#include "core/Database.h"
#include "core/Jobs.h"
#include "core/TvdbClient.h"

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace mo {

// ---------------------------------------------------------------------------
// 1. The name
// ---------------------------------------------------------------------------
// What a split-file release name says. `fileStem` is the name without its
// extension; `folderName` is the directory the file sits in, which is where the
// series name lives for releases named "S01E01-E02-Title.mkv" with no prefix.
struct SplitNameInfo {
    bool multiEpisode = false;    // two or more episodes in this file
    std::wstring prefix;          // scene-style series prefix, dots kept
    std::wstring seriesQuery;     // prefix without the year, dots -> spaces
    std::optional<int> year;
    int season = 0;
    int firstEpisode = 0;
    int lastEpisode = 0;
    int parts = 0;                // episodes in the file; >= 2 when multiEpisode
    std::wstring titleRegion;     // what the release calls the episodes
    std::wstring core;            // name up to the first resolution tag
    bool prefixFromFolder = false;// prefix came from the folder, not the file
};

// The junk/release-tag zone starts at the first resolution token (1080p, 720p,
// 480p): everything before it is the part worth parsing.
SplitNameInfo parseSplitName(const std::wstring& fileStem, const std::wstring& folderName);

// True when a file's own name says it holds more than one episode. Cheap and
// offline: it is the test the TV organize job uses to keep its hands off a file
// it would otherwise rename as a single episode and hide the second one inside.
bool isMultiEpisodeName(const std::wstring& filePath);

// How many episodes "E29..E30" spells: last - first + 1, clamped to [2,4]. A
// release claiming 6 episodes in one file is a numbering accident, not a
// six-episode tape, and the pipeline never met one above 3.
int splitPartCount(int firstEpisode, int lastEpisode);

// ---------------------------------------------------------------------------
// 2. Black frames
// ---------------------------------------------------------------------------
struct BlackInterval {
    double start = 0.0;
    double end = 0.0;
};

// ffmpeg's blackdetect lines ("black_start:31.416667 black_end:32.083333
// black_duration:0.666666"), as absolute file times. The caller must pass the
// filter -ss/-t window offsets through `-copyts` so these stay file-relative.
std::vector<BlackInterval> parseBlackDetect(const std::string& ffmpegOutput);

// Overlapping or near-touching intervals become one: a cut's fade-out and
// fade-in are often reported as two intervals a fraction of a second apart.
std::vector<BlackInterval> mergeBlackIntervals(const std::vector<BlackInterval>& intervals,
                                               double maxGapSeconds = 2.0);

// The tuning of the cut search, straight from the working pipeline.
struct CutOptions {
    double minBlackSeconds = 0.6;      // blackdetect d=
    int pixelThresholdPercent = 10;    // blackdetect pix_th, as a percentage
    double windowSeconds = 240.0;      // how much of the file each window covers
    double fullScanSeconds = 900.0;    // shorter files are scanned whole
    // Intro: the first black that starts after the countdown/logos and ends
    // before the episode could plausibly have run out of breath.
    double introStartMin = 5.0, introStartMax = 200.0, introEndMax = 260.0;
    double tailWindow = 250.0;         // the last black must be in the last ...
    double endGuardSeconds = 3.0;      //   ... seconds, short of the end
    double edgePadding = 80.0;         // no seam within this of either end of content
    double minSeamGap = 100.0;         // seams must be at least this far apart
    double maxTargetErrorFraction = 0.30; // pool rejected when it fits the shape badly
    // The softer second pass, for files that cut on a soft fade (no frame is
    // ever fully black): longer black required, looser pixel threshold.
    double softMinBlackSeconds = 1.0;
    int softPixelThresholdPercent = 25;
    // The softer pass looks at a slightly wider window than the first one, because
    // a soft fade's black run is longer and starts later.
    double introSoftWindow = 330.0;
    double tailSoftWindow = 280.0;
    double softSeamMaxOffset = 130.0;   // how far from the target a soft seam may be
    bool allowEstimatedCuts = true;    // off = only real seams are planned
    int scanTimeoutSeconds = 2400;     // one ffmpeg window scan
};
CutOptions cutOptionsFrom(const Config& cfg);

// Which parts of the file to scan: head / middle / tail windows, or the whole
// file when it is short enough that a full scan is the cheaper answer.
struct ScanWindow {
    double start = 0.0;
    double end = 0.0;
};
std::vector<ScanWindow> blackScanWindows(double duration, const CutOptions& opt);

// Runs one ffmpeg blackdetect pass. `errorOut` says why an empty result was not
// a "no blacks here" answer (ffmpeg missing, timeout, unreadable file).
std::vector<BlackInterval> scanBlackFrames(const std::wstring& path, const ScanWindow& window,
                                           double minBlackSeconds, int pixelThresholdPercent,
                                           int timeoutSeconds, std::wstring* errorOut);

// Re-scans a window with the softer thresholds, for files that cut on a soft
// fade where no frame is ever black enough for the first pass. Supplied by the
// ffmpeg caller, so planCutBounds can be tested without one.
using SoftScanFn = std::function<std::vector<BlackInterval>(double start, double end)>;

// The plan for one file: parts+1 boundary times, which is what a re-encode needs.
struct CutPlan {
    bool ok = false;
    std::wstring error;             // set when no plan could be made at all
    double duration = 0.0;
    int parts = 0;
    std::vector<double> bounds;     // parts + 1 times, first <= ... <= last
    std::vector<double> lengths;    // parts lengths, bounds[i+1] - bounds[i]
    std::vector<std::wstring> notes;
    std::wstring status;            // ok | flag | error
};

// Pure: given the black intervals already found in the scanned windows, and the
// per-episode runtimes as TVDB reports them (minutes; 0 = unknown, used as
// ratios only), produce the bounds. Every fallback leaves a note, and a plan
// with notes has status "flag".
// `softScan` is the second, looser pass; empty means the plan has no way to look
// again and must fall back to a proportion, or report that it cannot cut here.
CutPlan planCutBounds(double duration, int parts, const std::vector<double>& runtimes,
                      const std::vector<BlackInterval>& intervals, const CutOptions& opt,
                      const SoftScanFn& softScan = SoftScanFn());

// The ratio targets themselves: where each internal seam would sit if the
// episodes ran in the proportions the runtimes describe. Also what the encode
// audit compares a measured chunk against.
std::vector<double> seamTargets(double spanStart, double spanEnd,
                                const std::vector<double>& ratios);

// Runtime minutes/seconds as ratios summing to 1; all-zero or empty input gives
// an even split.
std::vector<double> runtimeRatios(const std::vector<double>& runtimes);

// ---------------------------------------------------------------------------
// 3. What each part is, and where its file goes
// ---------------------------------------------------------------------------
// TVDB episode name -> the dot-separated form the release naming uses:
// "He Followed Me Home." -> "He.Followed.Me.Home". Slashes become dashes and
// the characters Windows forbids are dropped.
std::wstring sanitizeEpisodeTitle(const std::wstring& name);

// "S01E29" (episode zero-padded to at least two digits, keeping a longer label).
std::wstring episodeToken(int season, int episode);

// The fallback when TVDB cannot name the episodes: the release's own title
// region, split on a lone separator ("." separated "A & B", "A - B", "A AND B").
// {first, second}; empty first when the region cannot be split.
std::pair<std::wstring, std::wstring> splitTitleRegion(const std::wstring& region);

// One episode that this file holds, as the plan decided it: TVDB numbering when
// the title region matched, the label's numbering otherwise.
struct SplitEpisodeRef {
    int season = 0;
    int episode = 0;
    std::wstring name;      // title, unsanitized
    std::wstring nameFrom;  // TVDB | filename
    int runtimeMinutes = 0; // TVDB's length for this episode, 0 = unknown
};

// Which episodes a file holds, in file order, with names. Pure: it reads the
// TVDB episode list the caller fetched (keyed by season and episode number) and
// the parsed name, so every numbering rule is unit-testable. `notesOut` collects
// what it decided - renumbered, not found, region differs - for the row's notes.
std::vector<SplitEpisodeRef> matchSplitEpisodes(
    const std::map<std::pair<int, int>, TvdbEpisode>& episodes,
    const SplitNameInfo& name,
    std::vector<std::wstring>& notesOut);

// Where the per-episode files for one source go: the source's path mirrored
// under "<scan root> - Output", or under split_output_root when that is set.
std::wstring splitOutputDir(const std::wstring& sourcePath, const std::wstring& scanRoot,
                            const std::wstring& overrideRoot);

// The chunk list: one entry per episode, named
// <prefix>.S01E29-<Title>.mp4 under `outDir`, with unique paths enforced.
struct SplitChunk {
    int which = 1;
    int season = 0;
    int episode = 0;
    std::wstring title;
    std::wstring outPath;
    std::wstring nameFrom;
    int partIndex = 0;   // 0-based index into the cut bounds
};
std::vector<SplitChunk> buildChunks(const SplitNameInfo& name, const std::wstring& outDir,
                                    const std::vector<SplitEpisodeRef>& episodes);

// ---------------------------------------------------------------------------
// 3b. The tables that show a plan
// ---------------------------------------------------------------------------
// The Split Files tab and the CSV report show the same two shapes: one row per
// source file (what the cut search found) and one row per planned output (what an
// encode pass would make). They are declared here and built there once, so the
// grid, the report and the database cannot grow into three different shapes - and
// so the tab can show what an earlier run staged after the program is restarted.
const std::vector<std::wstring>& splitSourceColumns();
const std::vector<std::wstring>& splitChunkColumns();
// "S01E29,S01E30": the episodes a source turned out to hold, in file order. The
// job's log line and the source row's "episodes" column are both this.
std::wstring splitEpisodeLabel(const std::vector<SplitChunkRow>& parts);

std::vector<std::wstring> splitSourceCells(const SplitSourceRow& src,
                                           const std::vector<SplitChunkRow>& parts);
std::vector<std::wstring> splitChunkCells(const SplitChunkRow& c);

// ---------------------------------------------------------------------------
// 4. The job (script name "split_detect")
// ---------------------------------------------------------------------------
// Finds the split files under advanced.split_roots (and any already in the
// inventory), probes and reconciles them, and works out the cut bounds.
//
// Dry run writes the report and touches nothing. Apply mode also stages the
// plan in split_sources / split_chunks, which is what the encode job reads; it
// writes no media. A source whose planned outputs are already on disk with the
// right durations comes back "done" instead of "planned", so a re-run after an
// interrupted batch does no work twice.
JobOutcome jobSplitDetect(JobContext& ctx);

// The script name this job records in reports, logs and the split tables.
extern const wchar_t* const kSplitScript;

// The rows the job stages live in the database (core/Database.h: split_sources
// and split_chunks) - the plan the encode job reads, and the state that makes a
// re-run after an interrupted batch do no work twice.

} // namespace mo
