#include "core/NameParse.h"
#include "core/Config.h"
#include "core/Database.h"
#include "core/LlmClient.h"
#include "core/PathSafety.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <regex>
#include <set>
#include <utility>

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

// Cuts a name down to a lookup-able string: separator characters at either
// edge, plus a trailing scene version suffix (" - v3", "v2" - 25 titles in
// this library still ended in one and were looked up verbatim).
static bool isEdgeJunk(wchar_t ch) {
    return ch == L' ' || ch == L'-' || ch == L'\u2013' || ch == L'\u2014' ||
           ch == L'&' || ch == L',' || ch == L'~' || ch == L'|';
}

static std::wstring trimTitleEdges(std::wstring s) {
    static const std::wregex versionRe(LR"([\s\-]*v\d{1,2}$)", std::regex::icase);
    s = std::regex_replace(s, versionRe, L"");
    while (!s.empty() && isEdgeJunk(s.front())) s.erase(s.begin());
    while (!s.empty() && isEdgeJunk(s.back())) s.pop_back();
    return trimWs(s);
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
    // ("S01E21v2"), so they must not break the SxxExx match. Two more shapes
    // the library needs, both read as season + episode:
    //   - the episode marker spelled out: "S01EP11", "S01 EP 11";
    //   - a season that is really the year the season first aired, so 4 digits
    //     instead of a small number: "S1950E01" (cartoon shorts are catalogued
    //     this way). Only a plausible year is accepted, so "S1234E01" stays
    //     unparseable rather than inventing season 1234.
    static const std::wregex seRe(
        LR"(\bs(\d{1,2}|(?:19|20)\d{2})[\s._\-]*e(?:p[\s._\-]*)?(\d{1,3})(?:v\d{1,2})?\b)",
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
        } else if (std::regex_search(work, me, episodeWordRe)) {
            // The episode spelled out with no season word anywhere - "Slow Start
            // Episode 01", "The Apothecary Diaries - Episode 25 - Maomao". 117 of
            // the names this library cannot read say the episode that way, and the
            // season usually lives in the folder ("Slow Start (2018) S01 E12"),
            // which is the step that finishes the row. Reading it here is what
            // makes that possible: on its own it is still an episode with no
            // season, so it stays unresolved.
            episode = std::stoi(me[1].str());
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
        // The trailing bracket groups are the release's own annotations, and this
        // library writes them space-separated - "CASTLE TOWN DANDELION - 09
        // (BD 1080P HI10 FLAC) [B6B9A1EF]" - so spaces between them are allowed
        // (0.19.1); the download manager's " [8F3C21D0]" tail is on thousands of
        // names here, and a rule that only accepted them glued together never saw
        // one of those.
        static const std::wregex animeRe(
            LR"([-–]\s*(\d{2,3})(?:v\d+)?(?:\s*(?:\[[^\]]*\]|\([^)]*\)))*\s*$)");
        // ... and the same number in the middle of the name, which is how the
        // "Show - 07 - Episode Title" convention writes it ("Fairy Tail 100 Years
        // Quest - 017 - Strength To Live", "Lucky Star - 07 - Image"). A number
        // with a dash on both sides is the release's episode number: nothing else
        // in release naming puts a bare number between two dashes. A four-digit
        // one is a year, and the year step has already taken those, so this only
        // looks at 1-3 digits.
        static const std::wregex midNumRe(LR"([-–]\s*(\d{1,3})\s*[-–])");
        std::wsmatch am;
        if (std::regex_search(work, m, animeRe)) {
            episode = std::stoi(m[1].str());
            work.replace(m.position(0), m.length(0), L" ");
        } else if (std::regex_search(work, am, midNumRe)) {
            episode = std::stoi(am[1].str());
            work.replace(am.position(0), am.length(0), L" - ");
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

    // Drop trailing release-tag tokens, and the half of a bracket group the cut
    // above left behind: "[BDRip 1080p HEVC FLAC]" loses everything from "1080p"
    // onwards, and the "[BDRip" that opens it is not a title's last word (0.19.1).
    auto tokens = splitOn(trimWs(work), L' ');
    auto isTag = [](const std::wstring& tok) {
        const std::wstring t = toLowerAscii(tok);
        return kReleaseTags.count(t) > 0 || isResolutionToken(t);
    };
    auto isDanglingBracket = [](const std::wstring& tok) {
        if (tok.empty()) return false;
        const wchar_t open = tok.front();
        if (open != L'[' && open != L'(') return false;
        return tok.find(L']') == std::wstring::npos && tok.find(L')') == std::wstring::npos;
    };
    while (tokens.size() > 1 && (isTag(tokens.back()) || isDanglingBracket(tokens.back())))
        tokens.pop_back();

    std::wstring title;
    auto isSeparator = [](const std::wstring& tok) {
        return tok == L"-" || tok == L"&" || tok == L"," || tok == L"~" || tok == L"|";
    };
    for (const auto& tok : tokens) {
        if (tok.empty()) continue;
        std::wstring t = tok;
        // Removing the SxxExx token can leave its separator glued to the next
        // word ("S01e01-And You Thought..." -> "-And"): 134 titles in this
        // library started that way and were looked up verbatim.
        if (title.empty())
            while (!t.empty() && (t.front() == L'-' || t.front() == L'&' ||
                                  t.front() == L',' || t.front() == L'~' ||
                                  t.front() == L'|' || t.front() == L'\u2013' ||
                                  t.front() == L'\u2014'))
                t.erase(t.begin());
        if (t.empty()) continue;
        // Removing year / SxxExx tokens can leave doubled separators
        // ("Show - - Episode Title"); keep only the first.
        if (isSeparator(t) && (title.empty() || isSeparator(title.substr(title.size() - 1))))
            continue;
        if (!title.empty()) title += L' ';
        title += t;
    }
    title = trimTitleEdges(title);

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
// Series-name derivation
// ---------------------------------------------------------------------------

// Folders that say what kind of library they hold rather than naming a title:
// "Movies", "Film", "Encode HD", "Encode HD 3", "Encode HD Queue", "Legacy Video"
// (0.19.1). The trailing digits and size markers are one library splitting its
// encode queue across folders, not a second name, so they are dropped before the
// comparison. The list is deliberately only the words that mean *movies*: "Video"
// on its own is the root of both halves of this library, so it decides nothing, and
// a first version that counted it typed 134 anime episodes as movies.
static bool isMovieLayoutFolder(const std::wstring& name) {
    static const std::set<std::wstring> kMovieDirs = {
        L"movie", L"movies", L"film", L"films", L"home video", L"legacy video",
        L"encode", L"encode hd", L"encode queue", L"encode hd queue",
    };
    std::wstring work;
    work.reserve(name.size());
    for (wchar_t ch : name)
        work += (ch == L'.' || ch == L'_') ? L' ' : ch;
    std::wstring key;
    for (const auto& tok : splitOn(trimWs(work), L' ')) {
        if (tok.empty()) continue;
        if (isResolutionToken(toLowerAscii(tok))) continue;
        bool digits = !tok.empty();
        for (wchar_t ch : tok)
            if (ch < L'0' || ch > L'9') { digits = false; break; }
        if (digits) continue;
        if (!key.empty()) key += L' ';
        key += toLowerAscii(tok);
    }
    return kMovieDirs.count(key) > 0;
}

// The same idea for the other half of the library: "TV", "Series", "Anime"...
static bool isTvLayoutFolder(const std::wstring& name) {
    static const std::set<std::wstring> kTvDirs = {
        L"tv", L"tvs", L"tv shows", L"tv-shows", L"tv series", L"tv-series",
        L"series", L"show", L"shows", L"anime", L"hdtv",
    };
    std::wstring work;
    work.reserve(name.size());
    for (wchar_t ch : name)
        work += (ch == L'.' || ch == L'_') ? L' ' : ch;
    return kTvDirs.count(toLowerAscii(trimWs(work))) > 0;
}

// Folder names that never carry a series name (library layout, not titles).
static bool isGenericFolder(const std::wstring& name) {
    if (isMovieLayoutFolder(name) || isTvLayoutFolder(name)) return true;
    static const std::set<std::wstring> kGeneric = {
        L"tv", L"tvs", L"tv shows", L"tv-shows", L"tv series", L"tv-series",
        L"series", L"show", L"shows", L"video", L"videos", L"movie", L"movies",
        L"film", L"films", L"anime", L"hdtv", L"complete", L"collection",
        L"season", L"seasons", L"unsorted", L"unsorted videos", L"misc",
        L"other", L"temp", L"tmp", L"archive", L"media", L"current", L"new",
        L"to sort", L"to-sort", L"downloads", L"incoming",
    };
    return kGeneric.count(toLowerAscii(trimWs(name))) > 0;
}

static bool hasLetter(const std::wstring& s) {
    for (wchar_t ch : s) {
        if ((ch >= L'A' && ch <= L'Z') || (ch >= L'a' && ch <= L'z')) return true;
        if (ch > 0x7F) return true; // any non-ASCII script counts as a name
    }
    return false;
}

// Strips everything a folder name says *about the season* and returns what is
// left: the series name. "(2016)" becomes the year, "S01 E12" the season and
// the expected episode count, "[grp]"/"1080p"/"HDTV" are release noise.
static std::wstring cleanFolderSeries(const std::wstring& folder,
                                      std::optional<int>* season,
                                      std::optional<int>* episodeCount,
                                      std::optional<int>* year) {
    std::wstring work;
    work.reserve(folder.size());
    for (wchar_t ch : folder)
        work += (ch == L'.' || ch == L'_') ? L' ' : ch;

    std::wsmatch m;
    static const std::wregex yearRe(LR"([(\[]((?:19|20)\d{2})[)\]])");
    static const std::wregex bracketRe(LR"([\[\(][^\]\)]*[\]\)])");
    // The season spelled the way the file-name rule spells it (0.19.1): a small
    // number, or the four digits of the year that season first aired - the folder
    // "Tom And Jerry (1940) S1940 1080p BluRay" says season 1940, and reading only
    // \d{1,2} here found no season at all. The spelled-out form keeps its small
    // numbers only: "Season 1999" is a year note, not a season label.
    static const std::wregex seRe(
        LR"(\bS(\d{1,2}|(?:19|20)\d{2})[\s.\-_]*E(?:p[\s.\-_]*)?(\d{1,3})\b)", std::regex::icase);
    static const std::wregex sRe(
        LR"(\bS(\d{1,2}|(?:19|20)\d{2})\b)", std::regex::icase);
    static const std::wregex seasonWordRe(LR"(\bseason[\s.\-_]*(\d{1,2})\b)", std::regex::icase);

    if (std::regex_search(work, m, yearRe)) {
        if (year) *year = std::stoi(m[1].str());
        work.replace(m.position(0), m.length(0), L" ");
    }
    work = std::regex_replace(work, bracketRe, L" ");
    if (std::regex_search(work, m, seRe)) {
        if (season) *season = std::stoi(m[1].str());
        if (episodeCount) *episodeCount = std::stoi(m[2].str());
        work.replace(m.position(0), m.length(0), L" ");
    } else if (std::regex_search(work, m, sRe)) {
        if (season) *season = std::stoi(m[1].str());
        work.replace(m.position(0), m.length(0), L" ");
    } else if (std::regex_search(work, m, seasonWordRe)) {
        if (season) *season = std::stoi(m[1].str());
        work = std::regex_replace(work, seasonWordRe, L" ");
    }
    // Trailing release noise ("... 1080p HDTV") and a bare episode count.
    auto toks = splitOn(trimWs(work), L' ');
    while (toks.size() > 1 && (isEncodeMarker(toks.back()) || isResolutionToken(toks.back())))
        toks.pop_back();
    if (toks.size() > 1) {
        std::wsmatch nm;
        static const std::wregex countRe(LR"((\d{1,3}))");
        if (std::regex_match(toks.back(), nm, countRe)) {
            if (episodeCount && !episodeCount->has_value())
                *episodeCount = std::stoi(toks.back());
            toks.pop_back();
        }
    }
    std::wstring rebuilt;
    for (const auto& tok : toks)
        if (!tok.empty()) { if (!rebuilt.empty()) rebuilt += L' '; rebuilt += tok; }
    return trimTitleEdges(rebuilt);
}

FolderHints folderHints(const std::wstring& filePath, int levels) {
    FolderHints h;
    std::filesystem::path p(filePath);
    p = p.parent_path();
    for (int i = 0; i < levels && !p.empty(); ++i) {
        const std::wstring folder = p.filename().wstring();
        if (folder.empty()) break; // reached a drive root
        std::optional<int> season, episodeCount, year;
        const std::wstring name = cleanFolderSeries(folder, &season, &episodeCount, &year);
        if (!name.empty() && hasLetter(name) && !isGenericFolder(name)) {
            bool dup = false;
            for (const auto& s : h.series)
                if (iequals(s, name)) { dup = true; break; }
            if (!dup) h.series.push_back(name);
        }
        if (season && !h.season) h.season = season;
        if (episodeCount && !h.episodeCount) h.episodeCount = episodeCount;
        if (year && !h.year) h.year = year;
        p = p.parent_path();
    }
    return h;
}

// What the nearest layout folder says the file is: "MOVIE", "TV" or empty for
// nothing said. The closest folder wins, because "Video\Movies\John Wick (2014)"
// says more about the file than the "Video" above it.
static std::wstring folderLayoutKind(const std::wstring& filePath, int levels) {
    std::filesystem::path p(filePath);
    p = p.parent_path();
    for (int i = 0; i < levels && !p.empty(); ++i) {
        const std::wstring folder = p.filename().wstring();
        if (folder.empty()) break; // reached a drive root
        if (isMovieLayoutFolder(folder)) return L"MOVIE";
        if (isTvLayoutFolder(folder)) return L"TV";
        p = p.parent_path();
    }
    return std::wstring();
}

// A movie library folder decides the type when the name says nothing (0.19.1).
// The library's "Encode HD" folders hold movies whose names carry no year - "The
// Lost Boys.mkv", "Whisky Galore.mkv" - and the rules need a year to call anything
// a movie, so all 35 of them came out UNKNOWN. Typing them MOVIE is not a guess at
// a year: it sends the row to the movies job, which asks TMDB for the title and
// takes the year from the answer. A TMDB miss then queues the row as "No metadata
// match", which is the real reason, instead of "Unparseable filename".
static void applyMovieFolder(ParsedName& p, const std::wstring& fullPath) {
    if (p.mediaType != L"UNKNOWN" || p.season || p.episode || p.year || p.title.empty())
        return;
    if (folderLayoutKind(fullPath, 2) != L"MOVIE") return;
    p.mediaType = L"MOVIE";
    p.confidence = 0.7;
    p.needsReview = false;
}

std::optional<SeasonDirName> parseSeasonDirNameLoose(const std::wstring& dirname) {
    if (dirname.empty()) return std::nullopt;

    // 1. The season marker, in either spelling, wherever it sits. "S01" needs a
    //    word boundary on both sides, so "S01E12" is not read as "S01". Four digits
    //    only count as the year that season first aired - the spelling the file-name
    //    rule has read since 0.15 and the folders now have to match (0.19.1), or a
    //    library that already holds "Tom And Jerry (1940) S1940" is not recognized
    //    as that season and a second folder gets made beside it.
    static const std::wregex sRe(LR"(\bS(\d{1,2}|(?:19|20)\d{2})\b)", std::regex::icase);
    static const std::wregex wordRe(LR"(\bseason[\s._\-]+(\d{1,2})\b)", std::regex::icase);
    struct Hit { size_t pos = 0, len = 0; int season = 0; bool found = false; };
    auto first = [&](const std::wregex& re) {
        Hit h;
        std::wsmatch m;
        if (!std::regex_search(dirname, m, re)) return h;
        h.found = true;
        h.pos = static_cast<size_t>(m.position(0));
        h.len = static_cast<size_t>(m.length(0));
        h.season = std::stoi(m[1].str());
        return h;
    };
    const Hit a = first(sRe), b = first(wordRe);
    Hit hit;
    if (a.found && b.found) hit = (b.pos < a.pos) ? b : a;
    else if (a.found) hit = a;
    else if (b.found) hit = b;
    else return std::nullopt;

    SeasonDirName out;
    out.season = hit.season;

    // 2. Before the marker: the show name. A trailing "(YYYY)" or a bare year
    //    token is the release year; empty brackets are noise. Brackets *inside*
    //    the name stay, because "The Office (US)" is the name.
    std::wstring show = trimTitleEdges(dirname.substr(0, hit.pos));
    static const std::wregex parenYear(LR"(\(\s*(19\d{2}|20\d{2})\s*\)\s*$)");
    static const std::wregex bareYear(LR"(\b(19\d{2}|20\d{2})\s*$)");
    std::wsmatch ym;
    if (std::regex_search(show, ym, parenYear)) {
        out.year = std::stoi(ym[1].str());
        show = show.substr(0, ym.position(0));
    }
    show = std::regex_replace(show, std::wregex(LR"(\s*\(\s*\)\s*)"), L" ");
    if (out.year == 0 && std::regex_search(show, ym, bareYear)) {
        out.year = std::stoi(ym[1].str());
        show = show.substr(0, ym.position(0));
    }
    out.show = trimTitleEdges(show);

    // 3. After the marker: the expected episode count ("E12"), or a bare number
    //    once encode noise is dropped; then a year that trailed the season.
    const std::wstring rest = dirname.substr(hit.pos + hit.len);
    static const std::wregex eRe(LR"(\bE(\d{1,4})\b)", std::regex::icase);
    std::wsmatch em;
    if (std::regex_search(rest, em, eRe)) {
        out.eps = std::stoi(em[1].str());
    } else {
        auto toks = splitOn(trimTitleEdges(rest), L' ');
        while (!toks.empty() && (isEncodeMarker(toks.back()) || isResolutionToken(toks.back())))
            toks.pop_back();
        static const std::wregex numRe(LR"(\d{1,4})");
        if (!toks.empty() && std::regex_match(toks.back(), em, numRe))
            out.eps = std::stoi(toks.back());
    }
    static const std::wregex anyYear(LR"(\b(19\d{2}|20\d{2})\b)");
    if (out.year == 0 && std::regex_search(rest, ym, anyYear)) out.year = std::stoi(ym[1].str());

    return out;
}

std::pair<std::wstring, std::wstring> splitShowAndEpisode(const std::wstring& title) {
    const std::wstring clean = trimTitleEdges(title);
    // The convention is "<Show> - <Episode Title>", so the *first* separated
    // dash ends the series name. En dashes (retail rips) count too.
    static const std::wregex sepRe(LR"(\s[-\u2013\u2014]\s)");
    std::wsmatch m;
    if (!std::regex_search(clean, m, sepRe)) return {clean, L""};
    const std::wstring left = trimTitleEdges(clean.substr(0, m.position(0)));
    const std::wstring right = trimTitleEdges(clean.substr(m.position(0) + m.length(0)));
    if (left.empty() || right.empty() || !hasLetter(left)) return {clean, L""};
    return {left, right};
}

std::vector<std::wstring> seriesNameCandidates(const std::wstring& filePath,
                                               const std::wstring& title,
                                               const SeriesNameOptions& opt) {
    std::vector<std::wstring> out;
    auto add = [&out](const std::wstring& v) {
        if (v.empty()) return;
        for (const auto& s : out)
            if (iequals(s, v)) return;
        out.push_back(v);
    };

    const std::wstring raw = trimTitleEdges(title);
    if (opt.rawTitleFirst) add(raw);
    if (opt.splitTitles) {
        const auto split = splitShowAndEpisode(title);
        add(split.first);
    }
    if (opt.folderLookup)
        for (const auto& s : folderHints(filePath, opt.folderLevels).series) add(s);
    if (!opt.rawTitleFirst) add(raw);
    return out;
}

// Fills what the file name could not say but the folder can: a season
// directory ("And You Thought There Is Never a Girl Online! (2016) S01 E12")
// states the season, and a bare number inside one is the episode. 667 of the
// 684 files the rules cannot parse sit in a folder that names the series.
static void applyFolderSeasons(ParsedName& p, const std::wstring& fullPath) {
    const FolderHints h = folderHints(fullPath, 2);
    if (!h.season) return;

    if ((p.mediaType == L"TV" || p.mediaType == L"UNKNOWN") && !p.season && p.episode) {
        p.season = h.season;
        p.mediaType = L"TV";
        if (p.confidence < 0.9) p.confidence = 0.9;
        if (p.title.empty() && !h.series.empty()) p.title = h.series.front();
        p.needsReview = p.title.empty();
        return;
    }
    if (p.mediaType == L"UNKNOWN" && !p.season && !p.episode && !p.title.empty()) {
        // Inside a season directory a leading number is the episode, with or
        // without an "Episode"/"Ep"/"E" prefix ("Episode 11 - My Net Game Wife
        // Is a Girl Online!", "07 - A Cat and a Girl").
        static const std::wregex leadNumRe(
            LR"(^(?:(?:episode|ep|e)[\s._\-]*)?(\d{1,3})\b[\s._\-]*(.*)$)",
            std::regex::icase);
        std::wsmatch m;
        if (std::regex_match(p.title, m, leadNumRe)) {
            p.episode = std::stoi(m[1].str());
            const std::wstring rest = trimTitleEdges(m[2].str());
            p.title = rest.empty() && !h.series.empty() ? h.series.front() : rest;
        } else {
            // ... and so is a trailing one (0.19.1): "Assault Lily Bouquet 01" in
            // the folder "Assault Lily Bouquet (2020) S01 E12", "Lv2 kara Cheat 03"
            // in a folder that names the season. 85 of the unreadable names end
            // that way. The number must be the last word and something with a
            // letter has to come before it, which is what keeps a bare "Apollo 13"
            // from becoming episode 13 of a series called Apollo.
            static const std::wregex tailNumRe(LR"(^(.+?)[\s._\-]+(\d{2,3})$)");
            if (!std::regex_match(p.title, m, tailNumRe)) return;
            const std::wstring head = trimTitleEdges(m[1].str());
            if (!hasLetter(head)) return;
            p.episode = std::stoi(m[2].str());
            p.title = head.empty() && !h.series.empty() ? h.series.front() : head;
        }
        p.season = h.season;
        p.mediaType = L"TV";
        p.confidence = 0.85;
        p.needsReview = p.title.empty();
    }
}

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
                         const std::wstring& fullPath, const Config& cfg) {
    const std::wstring filename = baseNameOf(fullPath);
    ParsedName p = ruleParse(filename);
    if (cfg.parseFolderSeasons) applyFolderSeasons(p, fullPath);
    if (cfg.parseMovieFolders) applyMovieFolder(p, fullPath);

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
