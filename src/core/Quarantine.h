// src/core/Quarantine.h - the quarantine job: get unusable and ambiguous
// files out of the way of the organized library.
//
// Two independent rules, each with its own switch under Settings > Advanced:
//   unusable   - rows ffprobe could not read (broken headers, no video
//                stream, unreadable "exotic" containers). The file is the
//                problem, so it goes to quarantine/<type>/File Corrupt.
//   ambiguous  - rows whose filename never produced a usable title
//                ("Unparseable filename" / "Low-confidence parse"). The
//                file may play fine; it just cannot be filed automatically,
//                so it goes to quarantine/<type>/Unresolved.
//
// Unusable candidates are re-probed before anything moves: a file is only
// quarantined when ffprobe fails a second time, which keeps files that were
// mislabelled by a scan with a missing ffprobe (or a dead share) in place.
#pragma once

#include "core/Config.h"
#include "core/Database.h"
#include "core/Ffprobe.h"
#include "core/Jobs.h"

#include <string>
#include <vector>

namespace mo {

// One inventory row the job wants to move.
struct QuarantineCandidate {
    long long id = 0;
    std::wstring filePath;
    std::wstring mediaType;
    long long fileSize = 0;
    std::wstring category;         // why it was selected ("Probe failed", ...)
    std::wstring quarantineReason; // must be one of config.quarantineReasons
    bool verify = false;           // re-probe before moving
};

// Categories (plan/CSV column values).
extern const wchar_t* const kQuarantineCatProbeFailed;
extern const wchar_t* const kQuarantineCatUnrecognized;
extern const wchar_t* const kQuarantineCatUnparseable;
extern const wchar_t* const kQuarantineCatLowConfidence;

// The selection rules. Pure: it reads nothing but the rows and the config, so
// every switch is unit-testable without a file system. Rows are returned in a
// stable order (path ascending) and each row matches at most one category.
std::vector<QuarantineCandidate> selectQuarantineCandidates(
    const std::vector<MediaFile>& rows, const Config& cfg);

// Is a failed probe a property of the file, or of the tool / the share it
// sits on? Only a file problem may justify a quarantine move.
enum class ProbeVerdict { Usable, Unusable, ToolUnavailable };
ProbeVerdict classifyProbeFailure(const ProbeResult& probe);

// Case-insensitive "path sits under one of these roots", ignoring the
// "\\?\" extended-length prefix and a missing trailing separator. Used to keep
// the job from re-quarantining what it already moved, or from touching the
// destination trees.
bool pathUnderAny(const std::wstring& path, const std::vector<std::wstring>& roots);

// The guard rail: true when a run would move more than maxSharePercent of the
// inventory. maxSharePercent <= 0 disables the cap.
bool shareCapExceeded(long long moving, long long totalRows, int maxSharePercent);

// The job itself (script name "quarantine"). Dry run writes the plan and
// moves nothing; APPLY moves via moveToQuarantine.
JobOutcome jobQuarantine(JobContext& ctx);

} // namespace mo
