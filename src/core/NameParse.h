// src/core/NameParse.h - filename parsing pipeline (RULE -> LLM -> review)
//
// The Python version used the third-party `guessit` library for stage 1.
// This port implements a deliberately conservative rule parser covering the
// common release-naming patterns; anything it cannot resolve with certainty
// falls through to the LLM fallback and the review queue, exactly like the
// Python pipeline. The full rule set is specified in specs/.
#pragma once

#include "core/common.h"

#include <optional>
#include <string>

namespace mo {

class Database;
class LlmClient;
struct Config;

struct ParsedName {
    std::wstring mediaType = L"UNKNOWN";   // TV | MOVIE | UNKNOWN
    std::wstring title;
    std::optional<int> season;
    std::optional<int> episode;
    std::optional<int> year;
    std::wstring source = L"NONE";         // RULE | LLM | LLM-CACHE | NONE
    double confidence = 0.0;
    bool needsReview = true;
};

// Stage 1: deterministic rule parsing of one file name (no extension).
ParsedName ruleParse(const std::wstring& filename);

// Full pipeline: rules, then cached LLM result, then live LLM call, then
// "needs review". `fullPath` supplies the directory-year fallback.
ParsedName parseFilename(Database& db, LlmClient* llm,
                         const std::wstring& fullPath, const Config& cfg);

// Cache (de)serialization for the llm_cache table.
std::wstring parsedNameToJson(const ParsedName& p);
bool parsedNameFromJson(const std::wstring& jsonText, ParsedName& out);

} // namespace mo
