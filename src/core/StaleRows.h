// src/core/StaleRows.h - inventory rows for a root the source list no longer names
//
// An inventory row records the root it was crawled from. When a share is renamed,
// retired or simply dropped from Settings, its rows stay behind: they are still
// counted as the library, still offered to Quarantine (measured on the real
// library: one share taken out of the source list left 5,678 rows behind, 342 of
// them offered for quarantine on the next run), and no job will ever revisit them,
// because every crawl starts from the roots the config names.
//
// This module finds those rows and, when told to, drops them. Dropping a row is
// not touching a file: the files stay exactly where they are, and a re-add of the
// source with "Scan Inventory" rebuilds the rows from scratch. What goes away is
// the app's memory of them - the parse, the hash and the review state.
#pragma once

#include "core/Database.h"

#include <string>
#include <vector>

namespace mo {

struct Config;
struct JobContext;
struct JobOutcome;

// One root the inventory holds rows for, and how many.
struct StaleRoot {
    std::wstring root;
    long long rows = 0;
    long long bytes = 0;
};

// Every root whose rows are still the app's business: the sources, the Plex
// library, and the places the organizing jobs write to. A row crawled from a
// source and later moved into a destination is stored under that destination, so
// leaving the destinations out would report every organized file as stale.
std::vector<std::wstring> libraryRoots(const Config& cfg);

// The rows that belong to none of `roots`. A stored root counts as live when it
// is inside a known root or contains one - "H:\Media" is not stale because the
// config moved to the narrower "H:\Media\TV". Roots are compared the way
// Quarantine compares paths: case-insensitive, '/' and '\' the same, a "\\?\"
// prefix and a trailing separator ignored.
// An empty `roots` yields no stale rows at all: a config that names nothing must
// never empty the library.
std::vector<Database::PathRow> stalePathRows(const std::vector<Database::PathRow>& rows,
                                             const std::vector<std::wstring>& roots);

// The same rows grouped by the root they were crawled from, most rows first.
std::vector<StaleRoot> staleRootCounts(const std::vector<Database::PathRow>& stale);

// The job. Reports in both modes; only an apply run deletes, and only when
// advanced.prune_missing_source_rows is on.
JobOutcome jobPruneStaleRows(JobContext& ctx);

} // namespace mo
