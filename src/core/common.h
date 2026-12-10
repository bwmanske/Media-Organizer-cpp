// src/core/common.h - shared types, string and time helpers
#pragma once

#include <windows.h>
#include <string>
#include <vector>
#include <cstdint>
#include <ctime>

namespace mo {

// ---------------------------------------------------------------------------
// String helpers. Paths inside this program are UTF-16 (std::wstring); the
// database and all file/HTTP payloads are UTF-8 (std::string).
// ---------------------------------------------------------------------------
std::wstring wideFromUtf8(const std::string& s);
std::string  utf8FromWide(const std::wstring& s);

std::wstring toLowerAscii(const std::wstring& s);
std::wstring trimWs(const std::wstring& s);
std::vector<std::wstring> splitOn(const std::wstring& s, wchar_t delim);
std::wstring joinWith(const std::vector<std::wstring>& parts, const std::wstring& sep);
bool iequals(const std::wstring& a, const std::wstring& b);
bool startsWith(const std::wstring& s, const std::wstring& prefix);
bool containsCi(const std::wstring& hay, const std::wstring& needle);

// Whole-word containment: true when `word` occurs in `text` (both lowercase)
// with a non-alphanumeric (or boundary) character on each side. Used by the
// junk-name rules so "promo" does not fire on "The Promotion".
bool wordContains(const std::wstring& textLower, const std::wstring& wordLower);

// Case-insensitive compare that reads a run of digits as the number it spells,
// so "Season 2" sorts before "Season 10" and "S02E03" before "S02E09" - the
// order a library has in your head, which an ordinal compare never gives.
// '\' and '/' fold together, because most of what this compares are paths.
// <0 / 0 / >0, like strcmp.
int naturalCompare(const std::wstring& a, const std::wstring& b);

// The line a progress bar prints in its centre: "12.50%  -  1 of 8 complete".
// The counts win when the job knows them; a fraction with no counts prints on its
// own; a job that knows neither - a crawl that has not counted its tree yet -
// leaves the bar its label. In core rather than in the widget because the wording
// is worth testing without a window.
std::wstring formatProgressText(double frac, long long done, long long total,
                                const std::wstring& label);

// The same line with the job's phase in front of it, for a bar wide enough to show
// both: a multi-phase job otherwise looks like it finished and restarted when one
// phase's "N of N complete" falls back to the next phase's "0 of M complete".
std::wstring formatProgressTextWithLabel(double frac, long long done, long long total,
                                         const std::wstring& label);

// ---------------------------------------------------------------------------
// Process helpers
// ---------------------------------------------------------------------------
// The folder the running exe lives in. Not where the program keeps its files
// (see ConfigManager::defaultHomeDir); it is only used to find a layout left
// behind by an older release, and as a last-resort home.
std::wstring exeDir();

// ---------------------------------------------------------------------------
// Time helpers
// ---------------------------------------------------------------------------
// "2026-12-05T12:33:01" - ISO timestamps stored in the database.
std::string nowIso();
// "2026-12-05 12:33:01" - log line prefix.
std::string nowLogStamp();
// "2026-12-05_12-33-01-123456" - unique file-name stamp (microseconds).
std::wstring nowFileStamp();
// "2026-12-05_12-33-01" - report stamp.
std::wstring nowReportStamp();

// ---------------------------------------------------------------------------
// Small structs shared across modules
// ---------------------------------------------------------------------------
enum MediaType { TV = 0, MOVIE = 1, UNKNOWN = 2 };

const wchar_t* mediaTypeName(MediaType t);
MediaType mediaTypeFromName(const std::wstring& name);

// Status lifecycle strings (identical to the Python implementation).
namespace status {
constexpr const wchar_t* SCANNED      = L"SCANNED";
constexpr const wchar_t* PARSED       = L"PARSED";
constexpr const wchar_t* NEEDS_REVIEW = L"NEEDS_REVIEW";
constexpr const wchar_t* PLANNED      = L"PLANNED";
constexpr const wchar_t* MOVED        = L"MOVED";
constexpr const wchar_t* QUARANTINED  = L"QUARANTINED";
constexpr const wchar_t* RESOLVED     = L"RESOLVED";
constexpr const wchar_t* FAILED       = L"FAILED";
}

namespace runmode {
constexpr const wchar_t* DRY_RUN = L"DRY_RUN";
constexpr const wchar_t* APPLY   = L"APPLY";
}

} // namespace mo
