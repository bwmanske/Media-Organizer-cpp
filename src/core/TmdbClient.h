// src/core/TmdbClient.h - TMDB v3 search lookups
#pragma once

#include "core/Config.h"
#include "core/Http.h"
#include "core/TextMatch.h"

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace mo {

struct TmdbMovieInfo {
    bool empty = false;
    long long tmdbId = 0;
    std::wstring title;
    std::optional<int> year;
    std::vector<std::wstring> candidates; // top 5 result titles
};

// Genre lookup for the anime rules. `known` is the important flag: TMDB either
// resolved the genres (known=true, and animation is a real answer) or it did
// not, which must not be read as "not anime".
struct TmdbGenreInfo {
    bool matched = false;  // a TMDB title was found for this name
    bool known = false;    // its genres were resolved
    bool animation = false;
    long long tmdbId = 0;
    std::wstring title;
    std::vector<std::wstring> genres;
};

class TmdbClient {
public:
    explicit TmdbClient(const Config& cfg);

    bool ok() const { return ok_; }
    std::wstring lastError() const { return lastError_; }

    // One round trip for the Connections dialog's "Test TMDB" button: ok() knows a
    // key is present, which is not the same as the key working. This fetches the
    // genre list - the cheapest authenticated call the API has - and reports what
    // came back. `detail` gets the answer or the reason there is none.
    bool ping(std::wstring* detail = nullptr);

    TmdbMovieInfo searchMovie(const std::wstring& title, std::optional<int> year);

    // Searches TMDB and reports whether the matched title's genres include
    // Animation. The genre name list for movies or TV is fetched once per run.
    TmdbGenreInfo lookupGenres(const std::wstring& title, std::optional<int> year, bool isTv);

private:
    bool fetchGenres(bool isTv); // fills movieGenres_ / tvGenres_

    const Config& cfg_;
    HttpClient http_;
    bool ok_ = false;
    std::wstring lastError_;
    std::map<std::pair<std::wstring, int>, TmdbMovieInfo> cache_;
    std::map<long long, std::wstring> movieGenres_, tvGenres_;
    bool genresFetched_ = false, tvGenresFetched_ = false;
    std::map<std::tuple<std::wstring, int, int>, TmdbGenreInfo> genreCache_;
};

} // namespace mo
