// src/core/LlmClient.h - OpenAI-compatible chat endpoint (OpenRouter default)
// used for filenames the rule parser cannot resolve.
#pragma once

#include "core/Config.h"
#include "core/Http.h"
#include "core/NameParse.h"

#include <string>

namespace mo {

class LlmClient {
public:
    explicit LlmClient(const Config& cfg);

    // True when enabled, keyed, and the server answered once. Caches the
    // reachability probe like the Python version.
    bool available();
    std::wstring lastError() const { return lastError_; }

    // Returns an empty ParsedName when the model could not produce a usable
    // answer.
    ParsedName parseFilename(const std::wstring& filename);

private:
    std::wstring chatJson(const std::wstring& prompt); // "" on failure

    const Config& cfg_;
    HttpClient http_;
    bool checked_ = false;
    bool reachable_ = false;
    std::wstring lastError_;
};

} // namespace mo
