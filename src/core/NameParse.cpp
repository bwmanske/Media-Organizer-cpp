#include "core/NameParse.h"
#include "core/Config.h"
#include "core/Database.h"
#include "core/LlmClient.h"
#include "core/PathSafety.h"

#include <nlohmann/json.hpp>

#include <regex>
#include <set>

namespace mo {

using nlohmann::json;

// ---------------------------------------------------------------------------
// Stage 1: conservative rule parser
// ---------------------------------------------------------------------------
//
// Supported season/episode forms (case-insensitive):
//   S01E02, s1e2, S01 E02, S01-E02, 1x02, "Season 1" + "Episode 2"/"Ep 2"
// Episode-only form (anime style "Show - 05"): fills `episode` only and is
// treated as unresolved (the show is unknown until LLM/review), matching the
// pipeline philosophy of never guessing when uncertain.
// Year forms: "(1999)", "[1999]" anywhere, or a standalone 4-digit year as
// the final token (1900-2100).
// Title = filename minus matched tokens, leading "[group]" / "(group)"
// brackets, and trailing release tags (1080p, x264, WEB-DL, ...).
static const std::set<std::wstring> kReleaseTags = {
    L"1080p", L"720p", L"480p", L"2160p", L"4k", L"uhd", L"fhd", L"hd",
    L"x264", L"x265", L"h264", L"h265", L"avc", L"hevc",
    L"web", L"webdl", L"webrip", L"bdrip", L"brrip", L"bluray", L"blu",
    L"ray", L"remux", L"hdtv", L"dvd", L"dvdrip", L"dvdscr", L"dvdr",
    L"proper", L"repack", L"internal", L"ac3", L"dts", L"aac", L"mp3",
    L"flac", L"subs", L"sub", L"multi", L"dual", L"audio", L"hdr",
    L"hdr10", L"10bit", L"8bit", L"xvid", L"divx", L"ntsc", L"pal",
    L"1080i", L"720i",
    // Common streaming-network tags.
    L"nf", L"amzn", L"hulu", L"hmax", L"atvp", L"plex", L"dsnp", L"cra",
};

static bool isResolutionToken(const std::wstring& tok) {
    static const std::wregex re(LR"(\d{3,4}[pi])");
    return std::regex_match(tok, re);
}

// Strong release-naming markers: tokens that only describe the encode. This
// list is deliberately narrower than kReleaseTags - it excludes generic words
// ("web", "hd", "audio", "sub") so real titles survive - and it is used to cut
// a title at the first marker. Leaving these in the title is the single
// biggest cause of failed TVDB/TMDB lookups: measured on this library, TMDB
// matched 0/40 raw titles versus 33/40 titles cut at the first marker.
static const std::set<std::wstring> kEncodeMarkers = {
    L"x264", L"x265", L"h264", L"h265", L"h.264", L"h.265", L"hevc", L"avc",
    L"xvid", L"divx", L"web-dl", L"webdl", L"web-rip", L"webrip", L"bdrip",
    L"brrip", L"bluray", L"blu-ray", L"dvdrip", L"dvd-r", L"dvdscr", L"remux",
    L"hybrid-remux", L"hdtv", L"screener", L"telesync", L"cam-rip", L"ac3",
    L"eac3", L"dts", L"dts-hd", L"truehd", L"atmos", L"flac", L"opus", L"lpcm",
    L"mp3", L"aac", L"dd5", L"dd2", L"ddp5", L"dd+", L"hdr", L"hdr10", L"uhd",
    L"4k", L"10bit", L"10-bit", L"8bit", L"8-bit", L"hi10p", L"hi10",
    L"dual-audio", L"dual audio", L"multi-subs", L"multisubs", L"subs",
    L"sub-english", L"proper", L"repack", L"colorized", L"colourized",
    L"remastered", L"remaster", L"uncensored", L"ma",
};

static bool isEncodeMarker(const std::wstring& token) {
    if (token.empty()) return false;
    // Any remaining bracket group after the leading-group strip is encode data
    // ("[Bluray-1080p]", "[Opus 2.0]", "[Dual Audio]", "[AV1]").
    if (token.front() == L'[' || token.front() == L'(') return true;
    const std::wstring t = toLowerAscii(token);
    if (isResolutionToken(t) || kEncodeMarkers.count(t)) return true;
    // Hyphen-joined compounds: "x264-EVO", "WEB-DL", "BLURAY-1080p".
    for (const auto& part : splitOn(t, L'-'))
        if (isResolutionToken(part) || kEncodeMarkers.count(part)) return true;
    return false;
}

ParsedName ruleParse(const std::wstring& filename) {
    ParsedName p;
    p.source = L"RULE";

    // Strip the extension and normalize separators to spaces.
    std::wstring ext = extLowerOf(filename);
    std::wstring stem = filename.substr(0, filename.size() - ext.size());
    std::wstring work;
    work.reserve(stem.size());
    for (wchar_t ch : stem) {
        if (ch == L'.' || ch == L'_') work += L' ';
        else work += ch;
    }

    // --- Season/episode ------------------------------------------------------
    std::optional<int> season, episode;
    const std::wstring lower = toLowerAscii(work);

    // `v2` / `v3` version suffixes are common in scene/anime encodes
    // ("S01E21v2"), so they must not break the SxxExx match.
    static const std::wregex seRe(LR"(\bs(\d{1,2})[\s._\-]*e(\d{1,3})(?:v\d{1,2})?\b)",
                                  std::regex::icase);
    static const std::wregex xyRe(LR"(\b(\d{1,2})x(\d{2,3})\b)", std::regex::icase);
    static const std::wregex seasonWordRe(LR"(\bseason[\s.\-]*(\d{1,2})\b)", std::regex::icase);
    static const std::wregex episodeWordRe(LR"(\b(?:episode|ep)[\s.\-]*(\d{1,3})\b)", std::regex::icase);

    std::wsmatch m;
    if (std::regex_search(work, m, seRe)) {
        season = std::stoi(m[1].str());
        episode = std::stoi(m[2].str());
        work.replace(m.position(0), m.length(0), L" ");
    } else if (std::regex_search(work, m, xyRe)) {
        season = std::stoi(m[1].str());
        episode = std::stoi(m[2].str());
        work.replace(m.position(0), m.length(0), L" ");
    } else {
        std::wsmatch ms, me;
        if (std::regex_search(work, ms, seasonWordRe) &&
            std::regex_search(work, me, episodeWordRe)) {
            season = std::stoi(ms[1].str());
            episode = std::stoi(me[1].str());
            work = std::regex_replace(work, seasonWordRe, L" ");
            work = std::regex_replace(work, episodeWordRe, L" ");
        }
    }
    static_cast<void>(lower);

    // --- Year ------------------------------------------------------------------
    static const std::wregex yearParensRe(LR"([(\[]((?:19|20)\d{2})[)\]])");
    static const std::wregex yearPlainRe(LR"(((?:19|20)\d{2}))");
    std::optional<int> year;
    if (std::regex_search(work, m, yearParensRe)) {
        year = std::stoi(m[1].str());
        work.replace(m.position(0), m.length(0), L" ");
    } else {
        // A plausible year token that is NOT the first token (so titles like
        // "2001 A Space Odyssey" keep their leading number) - last one wins.
        auto toks = splitOn(trimWs(work), L' ');
        int candidateIdx = -1;
        int candidateYear = 0;
        for (size_t t = 1; t < toks.size(); ++t) {
            std::wsmatch ym;
            if (std::regex_match(toks[t], ym, yearPlainRe)) {
                const int y = std::stoi(ym[1].str());
                if (y >= 1900 && y <= 2100) { candidateIdx = static_cast<int>(t); candidateYear = y; }
            }
        }
        if (candidateIdx >= 0) {
            year = candidateYear;
            toks.erase(toks.begin() + candidateIdx);
            std::wstring rebuilt;
            for (const auto& tok : toks)
                if (!tok.empty()) { if (!rebuilt.empty()) rebuilt += L' '; rebuilt += tok; }
            work = rebuilt;
        }
    }

    if (!season && !episode && !year) {
        // Anime-style trailing episode: "<title> - NN" (2-3 digits, not a year).
        static const std::wregex animeRe(
            LR"([-–]\s*(\d{2,3})(?:v\d+)?\s*(?:\[[^\]]*\]|\([^)]*\))*\s*$)");
        if (std::regex_search(work, m, animeRe)) {
            episode = std::stoi(m[1].str());
            work.replace(m.position(0), m.length(0), L" ");
        }
    }

    // --- Title cleanup ------------------------------------------------------------
    // Drop leading bracketed groups: "[SubGroup] Show ..." or "(Group) ...".
    static const std::wregex leadBracketRe(LR"(^[\[\(][^\]\)]*[\]\)]\s*)");
    for (int guard = 0; guard < 3; ++guard) {
        if (!std::regex_search(work, m, leadBracketRe)) break;
        const std::wstring rest = std::regex_replace(work, leadBracketRe, L"");
        if (trimWs(rest).empty()) break; // keep the bracket if it is the title
        work = rest;
    }

    // Cut everything from the first encode marker onwards: from that point the
    // name is release naming, not title. The first token is never cut, so a
    // name that *is* a bracket group survives.
    {
        auto pre = splitOn(trimWs(work), L' ');
        for (size_t i = 1; i < pre.size(); ++i) {
            if (isEncodeMarker(pre[i])) {
                pre.resize(i);
                break;
            }
        }
        std::wstring rebuilt;
        for (const auto& tok : pre)
            if (!tok.empty()) { if (!rebuilt.empty()) rebuilt += L' '; rebuilt += tok; }
        work = rebuilt;
    }

    // Drop trailing release-tag tokens.
    auto tokens = splitOn(trimWs(work), L' ');
    auto isTag = [](const std::wstring& tok) {
        const std::wstring t = toLowerAscii(tok);
        return kReleaseTags.count(t) > 0 || isResolutionToken(t);
    };
    while (tokens.size() > 1 && isTag(tokens.back()))
        tokens.pop_back();

    std::wstring title;
    auto isSeparator = [](const std::wstring& tok) {
        return tok == L"-" || tok == L"&" || tok == L"," || tok == L"~" || tok == L"|";
    };
    for (const auto& tok : tokens) {
        if (tok.empty()) continue;
        // Removing year / SxxExx tokens can leave doubled separators
        // ("Show - - Episode Title"); keep only the first.
        if (isSeparator(tok) && (title.empty() || isSeparator(title.substr(title.size() - 1))))
            continue;
        if (!title.empty()) title += L' ';
        title += tok;
    }
    while (!title.empty() && (title.back() == L'-' || title.back() == L'&' ||
                              title.back() == L',' || title.back() == L'~'))
        title.pop_back();
    title = trimWs(title);

    // --- Classification (mirrors the Python contract) ------------------------------
    const bool haveTv = season.has_value() && episode.has_value();
    const bool haveMovie = year.has_value() && !haveTv;
    p.season = season;
    p.episode = episode;
    p.year = year;
    p.title = title;
    if (!title.empty() && (haveTv || haveMovie)) {
        p.mediaType = haveTv ? L"TV" : L"MOVIE";
        p.confidence = 1.0;
        p.needsReview = false;
    } else {
        p.mediaType = L"UNKNOWN";
        p.confidence = 0.0;
        p.needsReview = true;
    }
    return p;
}

// ---------------------------------------------------------------------------
// Cache JSON
// ---------------------------------------------------------------------------
std::wstring parsedNameToJson(const ParsedName& p) {
    json j;
    if (p.title.empty() && p.mediaType == L"UNKNOWN" && p.confidence == 0.0 &&
        !p.season && !p.episode && !p.year) {
        // Failed parse -> cached as {} like the Python version.
        return L"{}";
    }
    j["media_type"] = utf8FromWide(p.mediaType);
    j["title"] = utf8FromWide(p.title);
    j["season"] = p.season ? json(*p.season) : json(nullptr);
    j["episode"] = p.episode ? json(*p.episode) : json(nullptr);
    j["year"] = p.year ? json(*p.year) : json(nullptr);
    j["confidence"] = p.confidence;
    return wideFromUtf8(j.dump());
}

bool parsedNameFromJson(const std::wstring& jsonText, ParsedName& out) {
    try {
        const json j = json::parse(utf8FromWide(jsonText));
        if (!j.is_object()) return false;
        auto getStr = [&](const char* k) -> std::wstring {
            return j.contains(k) && j[k].is_string() ? wideFromUtf8(j[k].get<std::string>()) : L"";
        };
        auto getInt = [&](const char* k) -> std::optional<int> {
            if (j.contains(k) && j[k].is_number_integer()) return j[k].get<int>();
            return std::nullopt;
        };
        out.mediaType = getStr("media_type");
        if (out.mediaType.empty()) out.mediaType = L"UNKNOWN";
        out.title = getStr("title");
        out.season = getInt("season");
        out.episode = getInt("episode");
        out.year = getInt("year");
        out.confidence = j.contains("confidence") && j["confidence"].is_number()
                             ? j["confidence"].get<double>() : 0.5;
        return true;
    } catch (const json::exception&) {
        return false;
    }
}

// ---------------------------------------------------------------------------
// Full pipeline
// ---------------------------------------------------------------------------
static void applyLlmReviewFlags(ParsedName& p) {
    p.needsReview =
        p.mediaType == L"UNKNOWN" ||
        p.confidence < 0.5 ||
        (p.mediaType == L"TV" && (!p.season || !p.episode)) ||
        (p.mediaType == L"MOVIE" && !p.year);
}

ParsedName parseFilename(Database& db, LlmClient* llm,
                         const std::wstring& fullPath, const Config& /*cfg*/) {
    const std::wstring filename = baseNameOf(fullPath);
    ParsedName p = ruleParse(filename);

    if (!p.needsReview) {
        // TV: keep a year for metadata disambiguation - prefer the filename,
        // fall back to a "(YYYY)" directory component.
        if (p.mediaType == L"TV" && !p.year)
            p.year = yearFromDirs(fullPath);
        return p;
    }

    if (llm && llm->available()) {
        std::wstring cachedJson;
        ParsedName res;
        std::wstring source;
        if (db.llmCacheGet(filename, cachedJson)) {
            if (parsedNameFromJson(cachedJson, res)) source = L"LLM-CACHE";
        } else {
            res = llm->parseFilename(filename);
            db.llmCachePut(filename, parsedNameToJson(res));
            source = L"LLM";
        }
        if (!res.title.empty() && !source.empty()) {
            res.source = source;
            applyLlmReviewFlags(res);
            return res;
        }
    }

    // Nothing worked: keep whatever partial fields the rules found.
    ParsedName out = p;
    out.mediaType = L"UNKNOWN";
    out.source = L"NONE";
    out.confidence = 0.0;
    out.needsReview = true;
    return out;
}

} // namespace mo
