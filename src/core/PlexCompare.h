// src/core/PlexCompare.h - compare uncurated files against the curated Plex library
//
// Nothing here moves a file. The job answers one question per pair of copies:
// given the preferences in Settings, which copy would you rather keep? The
// answer is a CSV report plus a plan grid; acting on it is a separate step.
#pragma once

#include "core/Config.h"
#include "core/Database.h"
#include "core/Ffprobe.h"
#include "core/Jobs.h"

#include <optional>
#include <string>
#include <vector>

namespace mo {

// One copy of one title, normalized so a database row and a fresh ffprobe of
// that same row look the same to the rules.
struct CopyInfo {
    long long id = 0;
    std::wstring path;
    std::wstring kind;              // "plex" = curated library, "source" = uncurated
    std::wstring mediaType;         // TV | MOVIE
    std::wstring title;
    std::optional<int> season, episode, year;

    std::wstring videoCodec;        // h264 | hevc | ...
    std::wstring videoProfile;      // High | Main 10 | ... ("-" = probed, none reported)
    int videoLevel = 0;             // ffprobe raw level (h264 41 = 4.1, hevc 120 = 4.0)
    std::wstring videoHdr;          // "" | HDR10 | HLG | BT2020
    std::wstring pixFmt;            // yuv420p | yuv420p10le | ...
    long long height = 0;
    long long bitrate = 0;
    long long fileSize = 0;
    std::wstring quickHash;         // the scan's quick hash, for the identical case

    std::vector<AudioTrack> audio;
    std::vector<SubtitleTrack> subs;

    bool hasDetail = false;         // codec profile / track lists are present
    bool probedNow = false;         // ffprobe ran during this comparison
    std::vector<std::wstring> notes; // what the rules noticed, in words
    double score = 0;
};

// Fills the probe fields from a row (tracks are parsed back out of the compact
// text stored in media_files).
CopyInfo copyFromRow(const MediaFile& row);

// Overlays a fresh ffprobe result on a copy that was missing detail.
void applyProbe(CopyInfo& c, const ProbeResult& p);

// How far the anime subtitle rules apply to a title. "Anime" is the strong case
// - Japanese audio, a CJK title, or an Anime folder - where releases carry a
// second subtitle track for on-screen text. "Animation" is what TMDB says about
// a title like a Charlie Brown film: animated, but nothing about its subtitles
// follows from that.
enum class TitleKind { Unknown = 0, Animation = 1, Anime = 2 };

// What "better" means, built from the config. Every rule is one switch under
// File > Settings > Plex library, so a rule that reads wrong for one library can be
// turned off without recompiling.
struct CopyRules {
    bool codec = true;   // prefer H.264 High profile at level 4.1 over anything else
    bool height = true;  // prefer the target height (1080p movies, 720p TV)
    bool audio = true;   // prefer a preferred-language audio track
    bool subs = true;    // prefer the English subtitle set, incl. signs/songs tracks
    int movieHeight = 1080;
    int tvHeight = 720;
    std::vector<std::wstring> preferred; // language codes, e.g. {eng, en}

    // Scores one copy and appends the reasons to c.notes. `kind` selects the
    // subtitle rules that only make sense for animated titles (a second track
    // for on-screen text, and which subtitle track Plex should pick by default).
    double score(CopyInfo& c, TitleKind kind) const;
};

CopyRules rulesFromConfig(const Config& cfg);

// The encode the library standardizes on: H.264, High profile, level 4.1.
bool isPreferredH264(const CopyInfo& c);

// 4 = the preferred H.264 High@4.1, 3 = H.264 High at another level,
// 2 = HEVC, 1 = anything else. Ordered by how well it plays everywhere.
int codecRank(const CopyInfo& c);

// The one rule that is not a trade-off: "prefer H.264 v4.1" was stated as an
// absolute, so an H.264 High@4.1 copy beats a copy encoded with a different
// codec whatever else the second copy has going for it. Returns 1 when `a`
// wins that way, 2 when `b` does, 0 when the rule says nothing.
int codecRuleWins(const CopyInfo& a, const CopyInfo& b);

// A subtitle track that translates on-screen text (signs, songs, notices)
// rather than the dialogue - anime releases carry these as a second track.
bool isSignsTrack(const SubtitleTrack& t);

// True when a track's language is one of the preferred ones.
bool preferredLanguage(const std::wstring& lang, const std::vector<std::wstring>& preferred);

// Decides one pair whose copies are already scored: the same file twice, the
// codec override, or the higher score. Sets the verdict text, appends the notes
// that qualify it, and returns which side won so the job can count.
enum class Verdict { Tie = 0, Plex = 1, Other = 2, Identical = 3 };
struct CopyPair;
Verdict decidePair(CopyPair& pair, const CopyRules& rules);

// Two copies of the same title, with the verdict the rules came to.
struct CopyPair {
    std::wstring group;   // what matched them: "hash=..", "TV|Show|S2E4", "MOVIE|title|1979"
    CopyInfo plex;        // the curated copy
    CopyInfo other;       // the uncurated copy
    TitleKind titleKind = TitleKind::Unknown;
    std::wstring verdict; // keep Plex | keep uncurated | identical copy | tie
    std::vector<std::wstring> reasons;

    CopyInfo& winner();
    CopyInfo& loser();
};

// Groups rows with the same keying the duplicates job uses, then keeps only the
// groups holding at least one curated and one uncurated copy.
std::vector<CopyPair> buildPlexPairs(const std::vector<MediaFile>& rows, const Config& cfg);

// Cheap local test, no network: CJK-language audio, a title written in CJK, or
// an "Anime" folder in the path. Answers Anime for the cases where the anime
// subtitle rules really do apply.
TitleKind localTitleKind(const CopyInfo& c);

// The job: pairs, scores, reports. Report only - it never moves anything, and
// it says so in the summary.
JobOutcome jobComparePlex(JobContext& ctx);

} // namespace mo
