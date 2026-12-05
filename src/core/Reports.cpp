#include "core/Reports.h"
#include "core/PathSafety.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>

namespace mo {

using nlohmann::json;

static std::string csvEscape(const std::string& value) {
    bool needsQuotes = false;
    for (char ch : value)
        if (ch == ',' || ch == '"' || ch == '\n' || ch == '\r') { needsQuotes = true; break; }
    if (!needsQuotes) return value;
    std::string out = "\"";
    for (char ch : value) {
        if (ch == '"') out += "\"\"";
        else out += ch;
    }
    out += "\"";
    return out;
}

std::pair<std::wstring, std::wstring> writePlan(const Config& cfg,
                                                const std::wstring& script,
                                                const std::wstring& name,
                                                const PlanTable& table) {
    createDirectories(cfg.reportsDir);
    const std::wstring stamp = nowReportStamp();
    const std::wstring base = joinPath(cfg.reportsDir, script + L"_" + name + L"_" + stamp);
    const std::wstring csvPath = base + L".csv";
    const std::wstring jsonPath = base + L".json";

    {
        std::ofstream out(std::filesystem::path(csvPath), std::ios::binary | std::ios::trunc);
        std::vector<std::string> columns;
        for (const auto& c : table.columns) columns.push_back(utf8FromWide(c));
        std::string header;
        for (size_t i = 0; i < columns.size(); ++i) {
            if (i) header += ",";
            header += csvEscape(columns[i]);
        }
        out << header << "\r\n";
        for (const auto& row : table.rows) {
            std::string line;
            for (size_t i = 0; i < columns.size(); ++i) {
                if (i) line += ",";
                line += csvEscape(i < row.size() ? utf8FromWide(row[i]) : "");
            }
            out << line << "\r\n";
        }
    }

    {
        std::ofstream out(std::filesystem::path(jsonPath), std::ios::binary | std::ios::trunc);
        json j;
        j["script"] = utf8FromWide(script);
        j["name"] = utf8FromWide(name);
        j["generated_at"] = utf8FromWide(stamp);
        j["count"] = table.rows.size();
        j["rows"] = json::array();
        for (const auto& row : table.rows) {
            json obj = json::object();
            for (size_t i = 0; i < table.columns.size(); ++i)
                obj[utf8FromWide(table.columns[i])] =
                    utf8FromWide(i < row.size() ? row[i] : L"");
            j["rows"].push_back(std::move(obj));
        }
        out << j.dump(2);
    }
    return { csvPath, jsonPath };
}

std::tuple<std::wstring, std::wstring, int> generateReviewQueue(Database& db,
                                                                const Config& cfg) {
    const auto rows = db.getFiles("status = ?", { SqlValue::of(std::wstring(status::NEEDS_REVIEW)) });

    json entries = json::array();
    for (const auto& r : rows) {
        json context = json::object();
        if (!r.targetPath.empty()) {
            try {
                const json parsed = json::parse(utf8FromWide(r.targetPath));
                if (parsed.is_object()) context = parsed;
            } catch (const json::exception&) { /* keep empty */ }
        }
        json parsed = {
            { "title", r.parsedTitle.empty() ? json(nullptr) : json(utf8FromWide(r.parsedTitle)) },
            { "season", r.season ? json(*r.season) : json(nullptr) },
            { "episode", r.episode ? json(*r.episode) : json(nullptr) },
            { "year", r.year ? json(*r.year) : json(nullptr) },
            { "source", utf8FromWide(r.parseSource) },
            { "confidence", r.parseConfidence },
        };
        json entry = {
            { "id", r.id },
            { "file_path", utf8FromWide(r.filePath) },
            { "file_size", r.fileSize },
            { "media_type", utf8FromWide(r.mediaType) },
            { "parsed", std::move(parsed) },
            { "reason", utf8FromWide(r.reviewReason) },
            { "context", std::move(context) },
            { "suggested_action", { "rename", "move", "quarantine", "delete", "keep" } },
            { "added_at", utf8FromWide(r.updatedAt) },
        };
        entries.push_back(std::move(entry));
    }

    createDirectories(cfg.dataDir);
    {
        std::ofstream out(std::filesystem::path(cfg.reviewQueueJson), std::ios::binary | std::ios::trunc);
        json doc = {
            { "generated_at", nowIso() },
            { "count", entries.size() },
            { "entries", entries },
        };
        out << doc.dump(2);
    }

    {
        std::ofstream out(std::filesystem::path(cfg.reviewQueueMd), std::ios::binary | std::ios::trunc);
        auto put = [&](const std::wstring& s) { out << utf8FromWide(s) << "\n"; };
        put(L"# Review Queue");
        put(L"");
        put(L"Generated: " + wideFromUtf8(nowIso()) + L"  ");
        put(L"Files needing resolution: **" + std::to_wstring(rows.size()) + L"**");
        put(L"");
        put(L"Resolve each file from the GUI's Review Queue tab, or write a");
        put(L"`decisions.json` (see docs/userGuide.md) and run Apply Decisions.");
        put(L"");
        for (const auto& r : rows) {
            put(L"## #" + std::to_wstring(r.id) + L" - " + baseNameOf(r.filePath));
            put(L"");
            put(L"- **Path:** `" + r.filePath + L"`");
            std::wstring sizeStr = std::to_wstring(r.fileSize);
            put(L"- **Size:** " + sizeStr + L" bytes");
            put(L"- **Type:** " + r.mediaType);
            std::wstring parsedLine = L"- **Parsed:** title='" + r.parsedTitle +
                L"' season=" + (r.season ? std::to_wstring(*r.season) : L"None") +
                L" episode=" + (r.episode ? std::to_wstring(*r.episode) : L"None") +
                L" year=" + (r.year ? std::to_wstring(*r.year) : L"None") +
                L" (source: " + r.parseSource + L", confidence: " +
                std::to_wstring(r.parseConfidence) + L")";
            put(parsedLine);
            put(L"- **Reason:** " + r.reviewReason);
            if (!r.targetPath.empty())
                put(L"- **Context:** " + r.targetPath);
            put(L"");
        }
    }
    return { cfg.reviewQueueJson, cfg.reviewQueueMd, static_cast<int>(rows.size()) };
}

} // namespace mo
