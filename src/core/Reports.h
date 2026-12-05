// src/core/Reports.h - plan report writers (CSV + JSON) and the review queue
#pragma once

#include "core/Config.h"
#include "core/Database.h"
#include "core/Logger.h"

#include <string>
#include <utility>
#include <vector>

namespace mo {

// A plan report: named columns + rows of string values.
struct PlanTable {
    std::vector<std::wstring> columns;
    std::vector<std::vector<std::wstring>> rows;
};

// Writes <reports>/<script>_<name>_<stamp>.csv and .json. UTF-8 encoded.
// Returns the pair of paths written.
std::pair<std::wstring, std::wstring> writePlan(const Config& cfg,
                                                const std::wstring& script,
                                                const std::wstring& name,
                                                const PlanTable& table);

// Rebuilds review_queue.json + review_queue.md from all NEEDS_REVIEW rows.
// Returns (jsonPath, mdPath, count).
std::tuple<std::wstring, std::wstring, int> generateReviewQueue(Database& db,
                                                                const Config& cfg);

} // namespace mo
