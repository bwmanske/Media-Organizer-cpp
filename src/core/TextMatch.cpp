#include "core/TextMatch.h"

#include <algorithm>
#include <set>

namespace mo {

std::wstring normalizeTitle(const std::wstring& s) {
    std::wstring out;
    for (wchar_t ch : s) {
        wchar_t lower = ch;
        if (lower >= L'A' && lower <= L'Z') lower = static_cast<wchar_t>(lower - L'A' + L'a');
        if ((lower >= L'a' && lower <= L'z') || (lower >= L'0' && lower <= L'9'))
            out += lower;
    }
    return out;
}

// Alphanumeric tokens of the (already lowercased) original string.
static std::vector<std::wstring> titleTokens(const std::wstring& lower) {
    std::vector<std::wstring> out;
    std::wstring cur;
    for (wchar_t ch : lower) {
        const bool alnum = (ch >= L'a' && ch <= L'z') || (ch >= L'0' && ch <= L'9');
        if (alnum) cur += ch;
        else if (!cur.empty()) { out.push_back(cur); cur.clear(); }
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}

bool titlesMatch(const std::wstring& query, const std::wstring& candidate) {
    const std::wstring q = normalizeTitle(query);
    const std::wstring c = normalizeTitle(candidate);
    if (q.empty() || c.empty()) return false;
    if (q.find(c) != std::wstring::npos || c.find(q) != std::wstring::npos) return true;
    // Token overlap against the original (un-normalized) titles.
    std::set<std::wstring> qTokens, cTokens;
    for (const auto& t : titleTokens(toLowerAscii(query))) qTokens.insert(t);
    for (const auto& t : titleTokens(toLowerAscii(candidate))) cTokens.insert(t);
    if (qTokens.empty()) return false;
    size_t inter = 0;
    for (const auto& t : qTokens)
        if (cTokens.count(t)) ++inter;
    return static_cast<double>(inter) / static_cast<double>(qTokens.size()) >= 0.6;
}

bool titlesMatchStrict(const std::wstring& query, const std::wstring& candidate,
                       std::optional<int> year, std::optional<int> candidateYear,
                       bool exactOnly) {
    const std::wstring q = normalizeTitle(query);
    const std::wstring c = normalizeTitle(candidate);
    if (q.empty() || c.empty()) return false;

    bool nameOk = (q == c);
    if (!nameOk && exactOnly) return false;

    if (!nameOk) {
        std::wstring shortStr, longStr;
        double threshold;
        if (q.size() <= c.size()) {
            // The query is the shorter string: the candidate carries extra
            // content, which often marks a *different* show. Strict side.
            shortStr = q; longStr = c; threshold = 0.8;
        } else {
            // The candidate is shorter: the query carries extra content
            // (a season/part/subtitle). Lenient side.
            shortStr = c; longStr = q; threshold = 0.6;
        }
        if (shortStr.size() >= 8 && longStr.find(shortStr) != std::wstring::npos &&
            static_cast<double>(shortStr.size()) / static_cast<double>(longStr.size()) >= threshold)
            nameOk = true;
    }

    if (!nameOk) {
        // High token overlap in BOTH directions.
        std::set<std::wstring> qTokens, cTokens;
        for (const auto& t : titleTokens(toLowerAscii(query))) qTokens.insert(t);
        for (const auto& t : titleTokens(toLowerAscii(candidate))) cTokens.insert(t);
        if (!qTokens.empty() && !cTokens.empty()) {
            size_t inter = 0;
            for (const auto& t : qTokens)
                if (cTokens.count(t)) ++inter;
            nameOk = static_cast<double>(inter) / static_cast<double>(qTokens.size()) >= 0.8 &&
                     static_cast<double>(inter) / static_cast<double>(cTokens.size()) >= 0.8;
        }
    }
    if (!nameOk) return false;

    if (year.has_value() && candidateYear.has_value() && *year != *candidateYear)
        return false;
    return true;
}

static bool resultYearMatches(const SearchResult& r, std::optional<int> year) {
    if (!year.has_value()) return false;
    return r.yearStr == std::to_wstring(*year).substr(0, 4);
}

const SearchResult* pickBestCandidate(const std::wstring& query,
                                      const std::vector<SearchResult>& results,
                                      std::optional<int> year) {
    if (results.empty()) return nullptr;
    const std::wstring q = normalizeTitle(query);

    std::vector<const SearchResult*> exact;
    for (const auto& r : results)
        if (normalizeTitle(r.name) == q) exact.push_back(&r);
    if (!exact.empty()) {
        if (year.has_value())
            for (const auto* r : exact)
                if (resultYearMatches(*r, year)) return r;
        return exact[0];
    }
    if (year.has_value())
        for (const auto& r : results)
            if (resultYearMatches(r, year)) return &r;
    return &results[0];
}

} // namespace mo
