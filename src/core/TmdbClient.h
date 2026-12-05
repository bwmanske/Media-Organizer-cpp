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

class TmdbClient {
public:
    explicit TmdbClient(const Config& cfg);

    bool ok() const { return ok_; }
    std::wstring lastError() const { return lastError_; }

    TmdbMovieInfo searchMovie(const std::wstring& title, std::optional<int> year);

private:
    const Config& cfg_;
    HttpClient http_;
    bool ok_ = false;
    std::wstring lastError_;
    std::map<std::pair<std::wstring, int>, TmdbMovieInfo> cache_;
};

} // namespace mo
