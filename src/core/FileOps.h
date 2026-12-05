// src/core/FileOps.h - NTFS-safe moves, quarantine handling, empty-dir tidy
#pragma once

#include "core/Config.h"
#include "core/Database.h"
#include "core/Logger.h"

#include <optional>
#include <string>
#include <vector>

namespace mo {

struct MoveResult {
    bool ok = false;
    std::wstring finalPath;
    std::vector<std::wstring> notes;
};

// Moves src into dstDir under newName, enforcing NTFS/Win32 path limits.
// Strategy (identical to the Python safe_move):
//   1. validate/shorten the target name,
//   2. stage through TMP_WORK_DIR when the SOURCE path is too long,
//   3. final move with collision-safe renaming.
MoveResult safeMove(Database& db, Logger& log, const std::wstring& script,
                    const std::wstring& mode, const std::wstring& src,
                    const std::wstring& dstDir, const std::wstring& newName,
                    const Config& cfg, std::optional<long long> fileId);

// <QUARANTINE_DIR>\<Movies|TV|UNKNOWN>\<Reason>
std::wstring quarantineDirFor(const std::wstring& mediaType,
                              const std::wstring& reason);

// Moves a file into the quarantine tree and updates its inventory row.
MoveResult moveToQuarantine(Database& db, Logger& log, const std::wstring& script,
                            const std::wstring& mode, const std::wstring& src,
                            const std::wstring& mediaType, const std::wstring& reason,
                            const Config& cfg, std::optional<long long> fileId);

// Renames a directory (used for in-place season directory corrections).
bool renameDirectory(const std::wstring& srcDir, const std::wstring& dstDir,
                     const Config& cfg);

// Deletes empty subdirectories under the source drives. Never touches the
// source roots, destination roots, the quarantine root or the temp root.
void removeEmptyDirs(const Config& cfg, Logger& log);

} // namespace mo
