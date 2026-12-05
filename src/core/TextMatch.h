// src/core/TextMatch.h - title matching used for metadata acceptance
// (port of common.titles_match / titles_match_strict / pick_best_candidate)
#pragma once

#include "core/common.h"

#include <optional>
#include <string>
#include <vector>

namespace mo {

// Loose check that two titles refer to the same show/movie. Used for
// matching existing on-disk directory names against official names.
bool titlesMatch(const std::wstring& query, const std::wstring& candidate);

// Strict check used when ACCEPTING a metadata match. See specs/ for the
// full rule set; the thresholds are directional and a year disagreement
// rejects the match.
bool titlesMatchStrict(const std::wstring& query, const std::wstring& candidate,
                       std::optional<int> year = std::nullopt,
                       std::optional<int> candidateYear = std::nullopt,
                       bool exactOnly = false);

// One API search result (TVDB or TMDB).
struct SearchResult {
    long long id = 0;
    std::wstring name;      // "name" (TVDB) or "title" (TMDB)
    std::wstring yearStr;   // leading 4 chars of year / release_date
};

// Chooses the best result for a title query: exact normalized match (year
// breaks ties), else first year match, else first result.
const SearchResult* pickBestCandidate(const std::wstring& query,
                                      const std::vector<SearchResult>& results,
                                      std::optional<int> year = std::nullopt);

// Normalizes a title: lowercase with everything outside [a-z0-9] removed.
std::wstring normalizeTitle(const std::wstring& s);

} // namespace mo
