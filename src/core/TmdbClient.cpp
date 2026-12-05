#include "core/TmdbClient.h"

#include <nlohmann/json.hpp>

#include <chrono>
#include <thread>

namespace mo {

using nlohmann::json;

TmdbClient::TmdbClient(const Config& cfg)
    : cfg_(cfg), http_(15) {
    if (cfg.tmdbApiKey.empty() || cfg.tmdbApiKey == L"YOUR_TMDB_API_KEY_HERE") {
        lastError_ = L"TMDB_API_KEY is not set";
        ok_ = false;
    } else {
        ok_ = true;
    }
}

TmdbMovieInfo TmdbClient::searchMovie(const std::wstring& title, std::optional<int> year) {
    const auto key = std::make_pair(title, year.value_or(0));
    auto cached = cache_.find(key);
    if (cached != cache_.end()) return cached->second;

    TmdbMovieInfo info;
    info.empty = true;
    if (!ok_) { cache_[key] = info; return info; }

    std::wstring url = L"https://api.themoviedb.org/3/search/movie?api_key=" +
                       HttpClient::urlEncode(cfg_.tmdbApiKey) +
                       L"&query=" + HttpClient::urlEncode(title) +
                       L"&include_adult=false";
    if (year.has_value())
        url += L"&year=" + std::to_wstring(*year);

    std::this_thread::sleep_for(std::chrono::milliseconds(200)); // rate limit
    const auto resp = http_.get(url);
    if (!resp.ok()) {
        lastError_ = L"TMDB HTTP " + std::to_wstring(resp.status) +
                     (resp.error.empty() ? L"" : L": " + resp.error);
        cache_[key] = info;
        return info;
    }

    std::vector<SearchResult> results;
    try {
        const json j = json::parse(resp.body);
        if (j.contains("results") && j["results"].is_array()) {
            for (const auto& r : j["results"]) {
                if (!r.is_object()) continue;
                SearchResult sr;
                if (r.contains("id") && r["id"].is_number())
                    sr.id = r["id"].get<long long>();
                if (r.contains("title") && r["title"].is_string())
                    sr.name = wideFromUtf8(r["title"].get<std::string>());
                if (r.contains("release_date") && r["release_date"].is_string()) {
                    std::wstring d = wideFromUtf8(r["release_date"].get<std::string>());
                    sr.yearStr = d.substr(0, std::min<size_t>(4, d.size()));
                }
                results.push_back(std::move(sr));
            }
        }
    } catch (const json::exception&) {
        cache_[key] = info;
        return info;
    }
    if (results.empty()) { cache_[key] = info; return info; }
    info.empty = false;

    const SearchResult* best = pickBestCandidate(title, results, year);
    info.tmdbId = best->id;
    info.title = best->name;
    if (!best->yearStr.empty()) {
        bool digits = best->yearStr.size() == 4;
        for (wchar_t ch : best->yearStr)
            if (ch < L'0' || ch > L'9') { digits = false; break; }
        if (digits) info.year = std::stoi(best->yearStr);
    }
    if (!info.year) info.year = year;
    for (size_t i = 0; i < std::min<size_t>(5, results.size()); ++i)
        info.candidates.push_back(results[i].name);

    cache_[key] = info;
    return info;
}

} // namespace mo
