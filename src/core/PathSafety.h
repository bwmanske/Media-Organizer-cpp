// src/core/PathSafety.h - NTFS/Win32 path-length safety + file system helpers
#pragma once

#include "core/common.h"

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace mo {

// File system helpers (all UTF-16 paths).
// The \\?\ prefix the Win32 API needs from 260 characters up (MAX_PATH counts
// the terminating NUL, so 259 is the longest path it accepts unprefixed). Read
// this instead of toLongPath() when the path comes from the library rather than
// from a plan: the configured max_path_length governs what the organizer may
// create, while reading an existing file has to work at whatever depth it was
// found.
std::wstring apiPath(const std::wstring& path);

bool pathExists(const std::wstring& path);
bool isDirectory(const std::wstring& path);
bool createDirectories(const std::wstring& path);
bool deleteFile(const std::wstring& path);
std::optional<long long> fileSizeOf(const std::wstring& path);
std::optional<double> fileMtimeOf(const std::wstring& path);

std::wstring dirNameOf(const std::wstring& path);
std::wstring baseNameOf(const std::wstring& path);
std::wstring extLowerOf(const std::wstring& path); // ".mkv" (lowercase, incl. dot)
std::wstring joinPath(const std::wstring& a, const std::wstring& b);

// Adds the "\\?\" extended-length prefix when a path exceeds the Win32
// MAX_PATH limit, mirroring common._long_path() in the Python version.
std::wstring toLongPath(const std::wstring& path, int maxPathLength);

// Returns human-readable violations (empty = safe): full path over
// MAX_PATH, or any component over MAX_NAME_LENGTH.
std::vector<std::wstring> checkPathLengths(const std::wstring& path,
                                           int maxPathLength, int maxNameLength);

// Truncates a filename (keeping its extension when keepExtension) so the
// result is at most maxLen characters.
std::wstring shortenName(const std::wstring& name, int maxLen, bool keepExtension);

// Removes characters illegal in Windows file/folder names and trailing
// dots/spaces.
std::wstring sanitizeWindowsName(const std::wstring& name);

// Extracts a (YYYY) year from directory components of a path, scanning
// outermost -> innermost. Returns nullopt when none is plausible (1900-2100).
std::optional<int> yearFromDirs(const std::wstring& path);

// Parses a "<Show> (<year>) S<NN> E<NN>" season directory name.
struct SeasonDirName {
    std::wstring show;
    int year = 0;
    int season = 0;
    int eps = 0;
};
std::optional<SeasonDirName> parseSeasonDirName(const std::wstring& dirname);

// Expands a naming template. Placeholders: {key} or {key:02d} (zero-padded
// integer). Unknown placeholders are left as-is.
std::wstring formatTemplate(const std::wstring& tmpl,
                            const std::vector<std::pair<std::wstring, std::wstring>>& vars);

} // namespace mo
