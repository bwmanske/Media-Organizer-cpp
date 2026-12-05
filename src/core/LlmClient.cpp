#include "core/LlmClient.h"

#include <nlohmann/json.hpp>

#include <regex>

namespace mo {

using nlohmann::json;

LlmClient::LlmClient(const Config& cfg)
    : cfg_(cfg), http_(cfg.llmTimeoutSeconds > 0 ? cfg.llmTimeoutSeconds : 300) {}

bool LlmClient::available() {
    if (!cfg_.useLlmFallback) return false;
    if (cfg_.llmApiKey.empty()) {
        if (lastError_.empty())
            lastError_ = L"LLM API key is not set (OPENROUTER_API_KEY environment "
                         L"variable or config_local.json). LLM fallback disabled; "
                         L"ambiguous filenames go straight to the review queue.";
        return false;
    }
    if (!checked_) {
        // Probe: GET <base>/models must answer.
        const auto resp = http_.get(cfg_.llmBaseUrl + L"/models",
                                    { { L"Authorization",
                                        L"Bearer " + cfg_.llmApiKey } });
        reachable_ = resp.status != 0 && resp.status < 500;
        if (!reachable_)
            lastError_ = L"LLM not reachable at " + cfg_.llmBaseUrl +
                         (resp.error.empty()
                              ? (L" (HTTP " + std::to_wstring(resp.status) + L")")
                              : (L": " + resp.error));
        checked_ = true;
    }
    return reachable_;
}

std::wstring LlmClient::chatJson(const std::wstring& prompt) {
    json body;
    body["model"] = utf8FromWide(cfg_.llmModel);
    body["messages"] = json::array();
    body["messages"].push_back({ { "role", "user" },
                                 { "content", utf8FromWide(prompt) } });
    body["temperature"] = 0.1;

    const auto resp = http_.postJson(
        cfg_.llmBaseUrl + L"/chat/completions", body.dump(),
        { { L"Authorization", L"Bearer " + cfg_.llmApiKey },
          { L"HTTP-Referer", L"https://github.com/bwmanske/Media-Organizer" },
          { L"X-Title", L"Media-Organizer" } });
    if (resp.status == 0) {
        lastError_ = resp.error;
        return {};
    }
    if (!resp.ok()) {
        lastError_ = L"LLM HTTP " + std::to_wstring(resp.status);
        return {};
    }
    try {
        const json j = json::parse(resp.body);
        if (!j.contains("choices") || !j["choices"].is_array() ||
            j["choices"].empty())
            return {};
        const auto& msg = j["choices"][0]["message"];
        if (!msg.contains("content") || !msg["content"].is_string())
            return {};
        std::wstring raw = wideFromUtf8(msg["content"].get<std::string>());
        raw = trimWs(raw);
        // Strip markdown fences (```json ... ```).
        static const std::wregex fenceOpen(LR"(^```(?:json)?\s*)");
        static const std::wregex fenceClose(LR"(\s*```\s*$)");
        raw = std::regex_replace(raw, fenceOpen, L"");
        raw = std::regex_replace(raw, fenceClose, L"");
        return trimWs(raw);
    } catch (const json::exception&) {
        return {};
    }
}

ParsedName LlmClient::parseFilename(const std::wstring& filename) {
    ParsedName empty;
    const std::wstring prompt =
        L"Analyze this media filename: '" + filename + L"'\n"
        L"Decide whether it is a TV episode, a movie, or unknown, and "
        L"extract the details.\n"
        L"Respond ONLY with valid JSON using exactly these keys:\n"
        L"  \"media_type\": \"TV\" | \"MOVIE\" | \"UNKNOWN\",\n"
        L"  \"title\": string (best-guess show or movie title),\n"
        L"  \"season\": integer or null,\n"
        L"  \"episode\": integer or null,\n"
        L"  \"year\": integer or null (release year, movies preferred),\n"
        L"  \"confidence\": number 0.0-1.0 (confidence in the title).";

    const std::wstring raw = chatJson(prompt);
    if (raw.empty()) return empty;
    try {
        const json j = json::parse(utf8FromWide(raw));
        if (!j.is_object()) return empty;
        ParsedName p;
        p.confidence = 0.5;
        if (j.contains("media_type") && j["media_type"].is_string()) {
            std::wstring mt = toLowerAscii(wideFromUtf8(j["media_type"].get<std::string>()));
            if (mt == L"tv") p.mediaType = L"TV";
            else if (mt == L"movie") p.mediaType = L"MOVIE";
            else p.mediaType = L"UNKNOWN";
        }
        if (j.contains("title") && j["title"].is_string())
            p.title = wideFromUtf8(j["title"].get<std::string>());
        auto readInt = [&](const char* key) -> std::optional<int> {
            if (!j.contains(key)) return std::nullopt;
            const auto& v = j[key];
            if (v.is_number_integer()) return v.get<int>();
            if (v.is_string()) {
                try { return std::stoi(wideFromUtf8(v.get<std::string>())); }
                catch (...) { return std::nullopt; }
            }
            return std::nullopt;
        };
        p.season = readInt("season");
        p.episode = readInt("episode");
        p.year = readInt("year");
        if (j.contains("confidence") && j["confidence"].is_number())
            p.confidence = j["confidence"].get<double>();
        if (p.title.empty()) return empty;
        p.source = L"LLM";
        return p;
    } catch (const json::exception&) {
        return empty;
    }
}

} // namespace mo
