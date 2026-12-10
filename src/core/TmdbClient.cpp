#include "core/TmdbClient.h"

#include <nlohmann/json.hpp>

#include <chrono>
#include <thread>
#include <tuple>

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

bool TmdbClient::ping(std::wstring* detail) {
    if (!ok_) {
        if (detail) *detail = lastError_;
        return false;
    }
    // The genre list is the cheapest call the API has that needs the key, and the
    // client already caches it, so a passing test warms the run that follows.
    const bool ok = fetchGenres(false);
    if (detail) {
        if (ok)
            *detail = L"TMDB answered: " + std::to_wstring(movieGenres_.size()) +
                      L" movie genre(s)";
        else if (lastError_.empty())
            // A 200 with an unreadable body: say so rather than nothing at all.
            *detail = L"TMDB answered, but the genre list came back empty.";
        else
            *detail = lastError_;
    }
    return ok;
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

bool TmdbClient::fetchGenres(bool isTv) {
    auto& map = isTv ? tvGenres_ : movieGenres_;
    bool& done = isTv ? tvGenresFetched_ : genresFetched_;
    if (done) return !map.empty();
    done = true; // one attempt per run, even if it fails
    if (!ok_) return false;

    const std::wstring url = L"https://api.themoviedb.org/3/genre/" +
                             std::wstring(isTv ? L"tv" : L"movie") +
                             L"/list?api_key=" + HttpClient::urlEncode(cfg_.tmdbApiKey);
    std::this_thread::sleep_for(std::chrono::milliseconds(200)); // rate limit
    const auto resp = http_.get(url);
    if (!resp.ok()) {
        lastError_ = L"TMDB genre list HTTP " + std::to_wstring(resp.status);
        return false;
    }
    try {
        const json j = json::parse(resp.body);
        if (j.contains("genres") && j["genres"].is_array()) {
            for (const auto& g : j["genres"]) {
                if (!g.is_object()) continue;
                if (g.contains("id") && g["id"].is_number() &&
                    g.contains("name") && g["name"].is_string())
                    map[g["id"].get<long long>()] =
                        wideFromUtf8(g["name"].get<std::string>());
            }
        }
    } catch (const json::exception&) {
        return false;
    }
    return !map.empty();
}

TmdbGenreInfo TmdbClient::lookupGenres(const std::wstring& title, std::optional<int> year,
                                       bool isTv) {
    const auto key = std::make_tuple(title, year.value_or(0), isTv ? 1 : 0);
    auto seen = genreCache_.find(key);
    if (seen != genreCache_.end()) return seen->second;

    TmdbGenreInfo info;
    if (!ok_ || title.empty()) { genreCache_[key] = info; return info; }
    if (!fetchGenres(isTv)) { genreCache_[key] = info; return info; }
    const auto& names = isTv ? tvGenres_ : movieGenres_;

    std::wstring url = L"https://api.themoviedb.org/3/search/" +
                       std::wstring(isTv ? L"tv" : L"movie") +
                       L"?api_key=" + HttpClient::urlEncode(cfg_.tmdbApiKey) +
                       L"&query=" + HttpClient::urlEncode(title) +
                       L"&include_adult=false";
    if (year.has_value())
        url += isTv ? L"&first_air_date_year=" + std::to_wstring(*year)
                    : L"&year=" + std::to_wstring(*year);

    std::this_thread::sleep_for(std::chrono::milliseconds(200)); // rate limit
    const auto resp = http_.get(url);
    if (!resp.ok()) {
        lastError_ = L"TMDB search HTTP " + std::to_wstring(resp.status);
        genreCache_[key] = info;
        return info;
    }

    struct Hit {
        SearchResult sr;
        std::vector<long long> genreIds;
    };
    std::vector<Hit> hits;
    try {
        const json j = json::parse(resp.body);
        if (j.contains("results") && j["results"].is_array()) {
            for (const auto& r : j["results"]) {
                if (!r.is_object()) continue;
                Hit h;
                if (r.contains("id") && r["id"].is_number())
                    h.sr.id = r["id"].get<long long>();
                const char* nameKey = isTv ? "name" : "title";
                if (r.contains(nameKey) && r[nameKey].is_string())
                    h.sr.name = wideFromUtf8(r[nameKey].get<std::string>());
                const char* dateKey = isTv ? "first_air_date" : "release_date";
                if (r.contains(dateKey) && r[dateKey].is_string()) {
                    std::wstring d = wideFromUtf8(r[dateKey].get<std::string>());
                    h.sr.yearStr = d.substr(0, std::min<size_t>(4, d.size()));
                }
                if (r.contains("genre_ids") && r["genre_ids"].is_array()) {
                    for (const auto& gid : r["genre_ids"])
                        if (gid.is_number()) h.genreIds.push_back(gid.get<long long>());
                }
                hits.push_back(std::move(h));
            }
        }
    } catch (const json::exception&) {
        genreCache_[key] = info;
        return info;
    }
    if (hits.empty()) { genreCache_[key] = info; return info; }

    // Same title selection the movie job uses, so both agree on which result wins.
    std::vector<SearchResult> results;
    results.reserve(hits.size());
    for (const auto& h : hits) results.push_back(h.sr);
    const SearchResult* best = pickBestCandidate(title, results, year);
    if (!best) { genreCache_[key] = info; return info; }
    info.matched = true;
    info.tmdbId = best->id;
    info.title = best->name;

    for (size_t i = 0; i < hits.size(); ++i) {
        if (hits[i].sr.id != best->id) continue;
        for (long long gid : hits[i].genreIds) {
            auto it = names.find(gid);
            if (it == names.end()) continue; // genre list missing this id
            info.genres.push_back(it->second);
            if (toLowerAscii(it->second).find(L"animation") != std::wstring::npos)
                info.animation = true;
        }
        info.known = !info.genres.empty();
        break;
    }
    genreCache_[key] = info;
    return info;
}

} // namespace mo
