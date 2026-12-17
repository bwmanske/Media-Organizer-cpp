#include "core/TvdbClient.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <thread>

namespace mo {

using nlohmann::json;

static std::optional<int> parseYear4(const std::wstring& s) {
    const std::wstring t = s.substr(0, std::min<size_t>(4, s.size()));
    if (t.size() != 4) return std::nullopt;
    for (wchar_t ch : t)
        if (ch < L'0' || ch > L'9') return std::nullopt;
    return std::stoi(t);
}

// TVDB v4 sends ids as strings, in two shapes: "tvdb_id": "73871" and
// "id": "series-73871"; older payloads use JSON numbers. The last run of
// digits covers all three.
static long long extractId(const std::string& s) {
    long long last = 0;
    size_t i = 0;
    while (i < s.size()) {
        if (s[i] >= '0' && s[i] <= '9') {
            size_t j = i;
            while (j < s.size() && s[j] >= '0' && s[j] <= '9') ++j;
            last = std::strtoll(s.substr(i, j - i).c_str(), nullptr, 10);
            i = j;
        } else {
            ++i;
        }
    }
    return last;
}

static long long jsonId(const json& v) {
    if (v.is_number()) return v.get<long long>();
    if (v.is_string()) return extractId(v.get<std::string>());
    return 0;
}

// A TVDB episode length in minutes. The API usually reports a number, but a
// payload has been seen to spell it ("25") and to leave it null; anything that
// is not a positive number is "unknown" (0), which the split-file cut search
// reads as "no ratio", not as "an episode of no length".
static int jsonRuntimeMinutes(const json& ep) {
    if (!ep.contains("runtime")) return 0;
    const json& v = ep["runtime"];
    if (v.is_number()) {
        const double d = v.get<double>();
        return d > 0.0 ? static_cast<int>(d) : 0;
    }
    if (v.is_string()) {
        const long long n = extractId(v.get<std::string>());
        return n > 0 && n < 100000 ? static_cast<int>(n) : 0;
    }
    return 0;
}

std::vector<SearchResult> parseTvdbSearchResults(const std::string& body) {
    std::vector<SearchResult> results;
    json j;
    try {
        j = json::parse(body);
    } catch (const json::exception&) {
        return results;
    }
    if (!j.contains("data") || !j["data"].is_array()) return results;
    for (const auto& r : j["data"]) {
        if (!r.is_object()) continue;
        SearchResult sr;
        if (r.contains("tvdb_id")) sr.id = jsonId(r["tvdb_id"]);
        if (!sr.id && r.contains("id")) sr.id = jsonId(r["id"]);
        if (r.contains("name") && r["name"].is_string())
            sr.name = wideFromUtf8(r["name"].get<std::string>());
        if (r.contains("year") && r["year"].is_string())
            sr.yearStr = wideFromUtf8(r["year"].get<std::string>());
        else if (r.contains("year") && r["year"].is_number())
            sr.yearStr = std::to_wstring(r["year"].get<long long>());
        results.push_back(std::move(sr));
    }
    return results;
}

TvdbClient::TvdbClient(const Config& cfg, Database& db)
    : cfg_(cfg), db_(db), http_(15) {
    login(cfg.tvdbApiKey, cfg.tvdbPin);
}

bool TvdbClient::login(const std::wstring& apiKey, const std::wstring& pin) {
    loginOk_ = false;
    if (apiKey.empty() || apiKey == L"YOUR_THETVDB_V4_API_KEY_HERE") {
        lastError_ = L"TVDB_API_KEY is not set";
        return false;
    }
    json body;
    body["apikey"] = utf8FromWide(apiKey);
    if (!pin.empty()) body["pin"] = utf8FromWide(pin);
    const auto resp = http_.postJson(baseUrl_ + L"/login", body.dump());
    if (resp.status == 0) {
        lastError_ = resp.error;
        return false;
    }
    try {
        const json j = json::parse(resp.body);
        if (j.contains("data") && j["data"].is_object() &&
            j["data"].contains("token") && j["data"]["token"].is_string()) {
            token_ = wideFromUtf8(j["data"]["token"].get<std::string>());
            loginOk_ = !token_.empty();
            if (!loginOk_) lastError_ = L"TheTVDB login returned an empty token";
        } else {
            lastError_ = L"TheTVDB login failed (HTTP " + std::to_wstring(resp.status) + L")";
        }
    } catch (const json::exception&) {
        lastError_ = L"TheTVDB login returned invalid JSON (HTTP " +
                     std::to_wstring(resp.status) + L")";
    }
    return loginOk_;
}

HttpResponse TvdbClient::get(const std::wstring& pathAndQuery) {
    std::this_thread::sleep_for(std::chrono::milliseconds(200)); // rate limit
    return http_.get(baseUrl_ + pathAndQuery,
                     { { L"Authorization", L"Bearer " + token_ } });
}

std::vector<SearchResult> TvdbClient::orderCandidates(
        const std::wstring& title, const std::vector<SearchResult>& results,
        std::optional<int> year) const {
    const std::wstring q = normalizeTitle(title);
    std::vector<const SearchResult*> exact, yearMatch, rest;
    for (const auto& r : results) {
        if (normalizeTitle(r.name) == q) exact.push_back(&r);
        else if (year.has_value() && r.yearStr == std::to_wstring(*year).substr(0, 4))
            yearMatch.push_back(&r);
        else rest.push_back(&r);
    }
    // Ties inside `exact` are broken by the query year.
    if (year.has_value()) {
        std::stable_sort(exact.begin(), exact.end(),
                         [&](const SearchResult* a, const SearchResult* b) {
                             const int am = a->yearStr == std::to_wstring(*year) ? 0 : 1;
                             const int bm = b->yearStr == std::to_wstring(*year) ? 0 : 1;
                             return am < bm;
                         });
    }
    std::vector<SearchResult> out;
    for (auto* p : exact) out.push_back(*p);
    for (auto* p : yearMatch) out.push_back(*p);
    for (auto* p : rest) out.push_back(*p);
    return out;
}

bool TvdbClient::titleMatchesSeries(const std::wstring& title,
                                    const std::wstring& officialName,
                                    const EngInfo& eng, std::optional<int> year,
                                    std::optional<int> candYear,
                                    bool exactOnly) const {
    std::vector<std::wstring> names{ officialName };
    if (!eng.engName.empty()) names.push_back(eng.engName);
    for (const auto& a : eng.aliases) names.push_back(a);
    for (const auto& name : names)
        if (titlesMatchStrict(title, name, year, candYear, exactOnly))
            return true;
    return false;
}

TvdbSeriesInfo TvdbClient::lookupSeries(const std::wstring& title,
                                        std::optional<int> year) {
    const auto cacheKey = std::make_pair(title, year.value_or(0));
    auto cached = seriesCache_.find(cacheKey);
    if (cached != seriesCache_.end()) return cached->second;

    TvdbSeriesInfo info;
    info.empty = true;
    if (!loginOk_) { seriesCache_[cacheKey] = info; return info; }

    const auto resp = get(L"/search?query=" + HttpClient::urlEncode(title) +
                          L"&type=series");
    if (!resp.ok()) {
        lastError_ = L"TVDB search HTTP " + std::to_wstring(resp.status);
        seriesCache_[cacheKey] = info;
        return info;
    }
    const std::vector<SearchResult> results = parseTvdbSearchResults(resp.body);
    if (results.empty()) { seriesCache_[cacheKey] = info; return info; }
    info.empty = false;

    for (size_t i = 0; i < std::min<size_t>(5, results.size()); ++i)
        info.candidates.push_back(results[i].name);

    const auto ordered = orderCandidates(title, results, year);

    std::map<long long, EngInfo> engLocal;
    auto engFor = [&](long long tvdbId) -> const EngInfo& {
        auto it = engLocal.find(tvdbId);
        if (it == engLocal.end()) {
            auto [name, aliases] = getSeriesEnglish(tvdbId);
            it = engLocal.emplace(tvdbId, EngInfo{ name, aliases }).first;
        }
        return it->second;
    };

    // Two passes: exact matches always win over containment/fuzzy ones.
    for (bool exactOnly : { true, false }) {
        for (const auto& cand : ordered) {
            const long long tvdbId = cand.id;
            if (tvdbId <= 0) continue; // unusable id: nothing to look up, and a
                                       // (0, season) cache entry would collide
                                       // across every series in the run
            const std::wstring officialName = cand.name.empty() ? title : cand.name;
            const auto candYear = parseYear4(cand.yearStr);
            const EngInfo& eng = engFor(tvdbId);
            if (!titleMatchesSeries(title, officialName, eng, year, candYear, exactOnly))
                continue;

            const auto extResp = get(L"/series/" + std::to_wstring(tvdbId) +
                                     L"/extended?meta=episodes");
            if (extResp.ok()) {
                try {
                    const json j = json::parse(extResp.body);
                    if (j.contains("data") && j["data"].is_object() &&
                        j["data"].contains("episodes") && j["data"]["episodes"].is_array()) {
                        for (const auto& ep : j["data"]["episodes"]) {
                            if (!ep.is_object()) continue;
                            int sNum = 0, eNum = 0;
                            bool haveS = ep.contains("seasonNumber") && ep["seasonNumber"].is_number();
                            bool haveE = ep.contains("number") && ep["number"].is_number();
                            if (haveS) sNum = ep["seasonNumber"].get<int>();
                            if (haveE) eNum = ep["number"].get<int>();
                            if (haveS && haveE && sNum > 0) {
                                info.seasonCounts[sNum]++;
                                TvdbEpisode e;
                                if (ep.contains("id") && ep["id"].is_number())
                                    e.id = ep["id"].get<long long>();
                                if (ep.contains("name") && ep["name"].is_string())
                                    e.name = wideFromUtf8(ep["name"].get<std::string>());
                                if (ep.contains("nameLanguage") && ep["nameLanguage"].is_string())
                                    e.nameLanguage = wideFromUtf8(ep["nameLanguage"].get<std::string>());
                                e.runtimeMinutes = jsonRuntimeMinutes(ep);
                                info.episodesMap[{sNum, eNum}] = e;
                            }
                        }
                    }
                } catch (const json::exception&) { /* keep empty maps */ }
            }
            info.tvdbId = tvdbId;
            info.name = officialName;
            info.engName = eng.engName;
            info.engAliases = eng.aliases;
            info.year = candYear;
            info.matched = true;
            seriesCache_[cacheKey] = info;
            return info;
        }
    }

    // No candidate matched: return the best candidate's identity unmatched.
    info.tvdbId = ordered[0].id;
    info.name = ordered[0].name.empty() ? title : ordered[0].name;
    info.year = parseYear4(ordered[0].yearStr);
    seriesCache_[cacheKey] = info;
    return info;
}

std::pair<std::wstring, std::vector<std::wstring>>
TvdbClient::getSeriesEnglish(long long tvdbId) {
    auto cached = engSeriesCache_.find(tvdbId);
    if (cached != engSeriesCache_.end())
        return { cached->second.engName, cached->second.aliases };

    // Persistent cache.
    std::wstring dbName;
    std::vector<std::wstring> dbAliases;
    if (db_.tvdbSeriesEngGet(tvdbId, dbName, dbAliases)) {
        EngInfo info{ dbName, dbAliases };
        engSeriesCache_[tvdbId] = info;
        return { info.engName, info.aliases };
    }

    EngInfo info;
    bool definitive = true;
    const auto trans = get(L"/series/" + std::to_wstring(tvdbId) + L"/translations/eng");
    if (trans.ok()) {
        try {
            const json j = json::parse(trans.body);
            if (j.contains("data") && j["data"].is_object() &&
                j["data"].contains("name") && j["data"]["name"].is_string())
                info.engName = wideFromUtf8(j["data"]["name"].get<std::string>());
        } catch (const json::exception&) { definitive = false; }
    } else if (trans.status != 404) {
        definitive = false;
    }

    const auto ext = get(L"/series/" + std::to_wstring(tvdbId) + L"/extended?meta=translations");
    if (ext.ok()) {
        try {
            const json j = json::parse(ext.body);
            if (j.contains("data") && j["data"].is_object() &&
                j["data"].contains("aliases") && j["data"]["aliases"].is_array()) {
                for (const auto& a : j["data"]["aliases"]) {
                    if (a.is_object() && a.contains("language") && a["language"].is_string() &&
                        a["language"].get<std::string>() == "eng" &&
                        a.contains("name") && a["name"].is_string())
                        info.aliases.push_back(wideFromUtf8(a["name"].get<std::string>()));
                }
            }
        } catch (const json::exception&) { definitive = false; }
    } else if (ext.status != 404) {
        definitive = false;
    }

    info.engName = trimWs(info.engName);
    engSeriesCache_[tvdbId] = info;
    if (definitive)
        db_.tvdbSeriesEngPut(tvdbId, info.engName, info.aliases);
    return { info.engName, info.aliases };
}

std::wstring TvdbClient::getEnglishEpisodeName(long long episodeId,
                                               const TvdbEpisode* fallbackData) {
    auto cached = engEpCache_.find(episodeId);
    if (cached != engEpCache_.end()) return cached->second;

    std::wstring dbName;
    if (db_.tvdbEpisodeEngGet(episodeId, dbName)) {
        engEpCache_[episodeId] = dbName;
        return dbName;
    }

    std::wstring engName;
    bool definitive = true;
    const auto trans = get(L"/episodes/" + std::to_wstring(episodeId) + L"/translations/eng");
    if (trans.ok()) {
        try {
            const json j = json::parse(trans.body);
            if (j.contains("data") && j["data"].is_object() &&
                j["data"].contains("name") && j["data"]["name"].is_string())
                engName = wideFromUtf8(j["data"]["name"].get<std::string>());
        } catch (const json::exception&) { definitive = false; }
    } else if (trans.status != 404) {
        definitive = false; // transient failure: retry on next run
    }

    if (engName.empty() && fallbackData && iequals(fallbackData->nameLanguage, L"eng"))
        engName = fallbackData->name;

    engName = trimWs(engName);
    const std::wstring upper = toLowerAscii(engName);
    if (upper == L"tba" || upper == L"tbd" || upper == L"to be announced")
        engName.clear();

    engEpCache_[episodeId] = engName;
    if (definitive)
        db_.tvdbEpisodeEngPut(episodeId, engName);
    return engName;
}

std::vector<TvdbEpisode> TvdbClient::allEpisodes(long long tvdbId) {
    if (tvdbId <= 0) return {};
    const auto cached = epListCache_.find(tvdbId);
    if (cached != epListCache_.end()) return cached->second;

    std::vector<TvdbEpisode> out;
    bool complete = true;
    for (int page = 0; page < 60; ++page) {
        const auto resp = get(L"/series/" + std::to_wstring(tvdbId) +
                              L"/episodes/default?page=" + std::to_wstring(page));
        if (!resp.ok()) { complete = false; break; }
        bool hasNext = false;
        try {
            const json j = json::parse(resp.body);
            if (j.contains("data") && j["data"].is_object() &&
                j["data"].contains("episodes") && j["data"]["episodes"].is_array()) {
                for (const auto& ep : j["data"]["episodes"]) {
                    if (!ep.is_object()) continue;
                    TvdbEpisode e;
                    e.id = ep.contains("id") ? jsonId(ep["id"]) : 0;
                    if (ep.contains("seasonNumber")) {
                        const long long s = jsonId(ep["seasonNumber"]);
                        if (s >= 0 && s <= 100) e.seasonNumber = static_cast<int>(s);
                    }
                    if (ep.contains("number")) {
                        const long long n = jsonId(ep["number"]);
                        if (n >= 0 && n <= 100000) e.number = static_cast<int>(n);
                    }
                    if (ep.contains("name") && ep["name"].is_string())
                        e.name = wideFromUtf8(ep["name"].get<std::string>());
                    if (ep.contains("nameLanguage") && ep["nameLanguage"].is_string())
                        e.nameLanguage = wideFromUtf8(ep["nameLanguage"].get<std::string>());
                    e.runtimeMinutes = jsonRuntimeMinutes(ep);
                    out.push_back(std::move(e));
                }
            }
            // v4 puts the next page's URL in links.next, and null when the list
            // is done. Anything else (a malformed payload) ends the walk with
            // what has been read, and `complete` stays false so the partial list
            // is not cached as if it were the whole season.
            if (j.contains("links") && j["links"].is_object() &&
                j["links"].contains("next") && !j["links"]["next"].is_null())
                hasNext = true;
        } catch (const json::exception&) {
            complete = false;
            break;
        }
        if (!hasNext) break;
        // TVDB rate-limits hard; the pipeline this replaces learned that the
        // hard way across a 900-file batch.
        std::this_thread::sleep_for(std::chrono::milliseconds(400));
    }
    if (complete) epListCache_[tvdbId] = out;
    return out;
}

} // namespace mo
