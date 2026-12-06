// src/core/TvdbClient.h - TheTVDB v4 authentication + metadata lookups
#pragma once

#include "core/Config.h"
#include "core/Database.h"
#include "core/Http.h"
#include "core/TextMatch.h"

#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace mo {

struct TvdbEpisode {
    long long id = 0;
    std::wstring name;        // localized name from the extended endpoint
    std::wstring nameLanguage;
};

struct TvdbSeriesInfo {
    bool empty = false;       // no search results at all
    bool matched = false;     // a candidate passed the strict title match
    long long tvdbId = 0;
    std::wstring name;        // official (possibly non-English) name
    std::wstring engName;
    std::vector<std::wstring> engAliases;
    std::optional<int> year;
    std::map<int, int> seasonCounts;                    // season -> episode count
    std::map<std::pair<int, int>, TvdbEpisode> episodesMap; // (season,ep) -> ep
    std::vector<std::wstring> candidates;               // top 5 search names
};

// Parses a v4 /search payload. Separate (and unit-tested) because the API
// serialises ids as strings - "tvdb_id": "73871" and "id": "series-73871" -
// and reading them as JSON numbers left every series id at 0, which silently
// disabled the episode/translation lookups that need it.
std::vector<SearchResult> parseTvdbSearchResults(const std::string& body);

class TvdbClient {
public:
    TvdbClient(const Config& cfg, Database& db);

    bool loginOk() const { return loginOk_; }
    std::wstring lastError() const { return lastError_; }

    // Search + two-pass (exact then fuzzy) strict matching on official name,
    // English name and English aliases. Keyed by series id.
    TvdbSeriesInfo lookupSeries(const std::wstring& title, std::optional<int> year);

    // Official English name + aliases (persisted in tvdb_series_eng_cache).
    std::pair<std::wstring, std::vector<std::wstring>> getSeriesEnglish(long long tvdbId);

    // Verified English episode name (persisted in tvdb_ep_cache). "" = none.
    std::wstring getEnglishEpisodeName(long long episodeId,
                                       const TvdbEpisode* fallbackData);

private:
    struct EngInfo { std::wstring engName; std::vector<std::wstring> aliases; };

    bool login(const std::wstring& apiKey, const std::wstring& pin);
    HttpResponse get(const std::wstring& pathAndQuery);
    std::vector<SearchResult> orderCandidates(const std::wstring& title,
                                              const std::vector<SearchResult>& results,
                                              std::optional<int> year) const;
    bool titleMatchesSeries(const std::wstring& title, const std::wstring& officialName,
                            const EngInfo& eng, std::optional<int> year,
                            std::optional<int> candYear, bool exactOnly) const;

    const Config& cfg_;
    Database& db_;
    HttpClient http_;
    std::wstring baseUrl_ = L"https://api4.thetvdb.com/v4";
    std::wstring token_;
    bool loginOk_ = false;
    std::wstring lastError_;
    std::map<std::pair<std::wstring, int>, TvdbSeriesInfo> seriesCache_;
    std::map<long long, EngInfo> engSeriesCache_;
    std::map<long long, std::wstring> engEpCache_;
};

} // namespace mo
