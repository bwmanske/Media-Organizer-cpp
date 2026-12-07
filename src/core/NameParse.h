// src/core/NameParse.h - filename parsing pipeline (RULE -> LLM -> review)
//
// The Python version used the third-party `guessit` library for stage 1.
// This port implements a deliberately conservative rule parser covering the
// common release-naming patterns; anything it cannot resolve with certainty
// falls through to the LLM fallback and the review queue, exactly like the
// Python pipeline. The full rule set is specified in specs/.
#pragma once

#include "core/PathSafety.h"
#include "core/common.h"

#include <optional>
#include <string>

namespace mo {

class Database;
class LlmClient;
struct Config;

struct ParsedName {
    std::wstring mediaType = L"UNKNOWN";   // TV | MOVIE | UNKNOWN
    std::wstring title;
    std::optional<int> season;
    std::optional<int> episode;
    std::optional<int> year;
    std::wstring source = L"NONE";         // RULE | LLM | LLM-CACHE | NONE
    double confidence = 0.0;
    bool needsReview = true;
};

// Stage 1: deterministic rule parsing of one file name (no extension).
ParsedName ruleParse(const std::wstring& filename);

// ---------------------------------------------------------------------------
// Series-name derivation (deterministic: file name + folder chain only, no
// network and no LLM). See docs/engineEvaluation.md: the TV job used to send
// the whole parsed title to TheTVDB, so a file named
// "Futurama - 2x10 - The Series Has Landed" was searched for as
// "Futurama The Series Has Landed" and only 38 of the 719 such rows (5.3%)
// matched, while 1,860 of the 3,089 unmatched TV rows sit in a folder that
// states the series name.
// ---------------------------------------------------------------------------

// "Futurama - The Series Has Landed" -> {"Futurama", "The Series Has Landed"}.
// A title without a separated dash comes back as {title, L""}; leftover edge
// separators and scene version suffixes (" - v3") are trimmed off first.
std::pair<std::wstring, std::wstring> splitShowAndEpisode(const std::wstring& title);

// What the folders around a file say about it. `series` is nearest folder
// first; generic names ("Video", "TV", drive roots) are skipped.
struct FolderHints {
    std::vector<std::wstring> series;
    std::optional<int> season;        // from a "<Show> (YYYY) S01 E12" folder
    std::optional<int> episodeCount;
    std::optional<int> year;
};
FolderHints folderHints(const std::wstring& filePath, int levels);

struct SeriesNameOptions {
    bool splitTitles = true;
    bool folderLookup = true;
    int folderLevels = 2;
    bool rawTitleFirst = false;
};

// Ordered, de-duplicated series-name guesses for a TV row: the part before
// " - ", then the folder chain, then the raw title (first guess = best). Used
// as the TVDB query list and as the TV duplicate-group key.
std::vector<std::wstring> seriesNameCandidates(const std::wstring& filePath,
                                               const std::wstring& title,
                                               const SeriesNameOptions& opt);

// Loose variant of PathSafety's strict parseSeasonDirName: it fills the same
// SeasonDirName fields, but a folder still counts when the year or the episode
// count is missing, when a "(complete)"-style note or an empty "()" hangs off
// the end, when the season is spelled "Season 2", or when encode markers trail
// it ("Bewitched Season 2 1080p h265"). A bare "Season 2" folder comes back with
// an empty `show`: the caller matches it on the season number alone.
std::optional<SeasonDirName> parseSeasonDirNameLoose(const std::wstring& dirname);

// Full pipeline: rules, then cached LLM result, then live LLM call, then
// "needs review". `fullPath` supplies the directory-year fallback.
ParsedName parseFilename(Database& db, LlmClient* llm,
                         const std::wstring& fullPath, const Config& cfg);

// Cache (de)serialization for the llm_cache table.
std::wstring parsedNameToJson(const ParsedName& p);
bool parsedNameFromJson(const std::wstring& jsonText, ParsedName& out);

} // namespace mo
