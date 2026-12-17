// src/core/Quarantine.h - the quarantine job: get unusable and ambiguous
// files out of the way of the organized library.
//
// Three independent rules, each with its own switch under
// File > Settings > Quarantine rules:
//   unusable   - rows ffprobe could not read (broken headers, no video
//                stream, unreadable "exotic" containers). The file is the
//                problem, so it goes to quarantine/<type>/File Corrupt.
//   ambiguous  - rows whose filename never produced a usable title
//                ("Unparseable filename" / "Low-confidence parse"). The
//                file may play fine; it just cannot be filed automatically,
//                so it goes to quarantine/<type>/Unresolved.
//   language   - rows whose audio tracks carry none of config
//                preferredLanguages and whose subtitles offer no way to
//                follow them. The file plays and parses fine; the content is
//                simply not watchable for this library, so it goes to
//                quarantine/<type>/Wrong language. Off by default: unlike the
//                other two, this is a taste judgement, not a fact about the
//                file. Files with nothing to say - silent-era releases, audio
//                tagged zxx, titles on the language_no_dialogue_titles list -
//                are exempt: no spoken language, no wrong language.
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
    // What the rule actually saw, in words: "the scan recorded no picture, sound
    // or length", "audio is spa and no preferred language appears in the file".
    // Filled in by selectQuarantineCandidates and carried into the plan, so the
    // grid and the CSV can explain the file without a second column beside it.
    std::wstring finding;
    bool verify = false;           // re-probe before moving
};

// The sentence the `quarantine_reason` column shows: the rule that fired and what
// it saw. The folder label is not in it, because the `to` column already spells
// out the folder - and one cell that explains the file is worth two that label it.
std::wstring quarantineFinding(const QuarantineCandidate& c);

// Categories (plan/CSV column values).
extern const wchar_t* const kQuarantineCatProbeFailed;
extern const wchar_t* const kQuarantineCatUnrecognized;
extern const wchar_t* const kQuarantineCatUnparseable;
extern const wchar_t* const kQuarantineCatLowConfidence;
extern const wchar_t* const kQuarantineCatLanguage;

// The quarantine sub-folder the language rule uses; also a member of
// config.quarantineReasons (moveToQuarantine refuses anything else).
extern const wchar_t* const kQuarantineReasonLanguage;

// The selection rules. Pure: it reads nothing but the rows and the config, so
// every switch is unit-testable without a file system. Rows are returned in a
// stable order (path ascending) and each row matches at most one category.
std::vector<QuarantineCandidate> selectQuarantineCandidates(
    const std::vector<MediaFile>& rows, const Config& cfg);

// Is a failed probe a property of the file, or of the tool that should have read
// it? Only a file problem may justify a quarantine move.
//
// `Unverified` is the third case and the one that used to be fatal: the probe ran
// and never came back. A file that cannot be read inside the timeout - a read that
// stalls on a damaged file or a stuck share - says nothing about ffprobe, and it
// says nothing about the file either, so the file is left exactly where it is
// rather than being moved on the strength of a scan-time reason that could not be
// confirmed, or taking the whole run down with it.
enum class ProbeVerdict { Usable, Unusable, Unverified, ToolUnavailable };
ProbeVerdict classifyProbeFailure(const ProbeResult& probe);

// --- the language rule ----------------------------------------------------
// Pure too: it only reads the language columns the scan already stored.
enum class LanguageVerdict { Usable, Unusable, Unknown };

// One language tag as the rule compares it: lower case, first sub-tag of a
// "en-US" style value, ISO 639-1 expanded ("en" -> "eng") and the ISO 639-2/B
// spellings Matroska files carry folded into the 639-2/T codes ffprobe emits
// ("fre" -> "fra", "ger" -> "deu", "chi" -> "zho"). Both sides of every
// comparison go through this, so config and file agree.
std::wstring normalizeLanguage(const std::wstring& tag);

// A stored "eng,jpn" column as normalized tags. Blank entries are dropped;
// the "no language" markers (und/mis/zxx/xxx) are kept so the caller can see
// that a stream exists but says nothing.
std::vector<std::wstring> parseLanguageList(const std::wstring& column);

// und / mis / zxx / xxx (undetermined, machine-translated, no linguistic
// content) - a stream that exists but carries no language information.
bool isUnknownLanguage(const std::wstring& normalizedTag);

// Does this row look like a file with nothing to say - a silent-era release,
// or a title the user listed as having no dialogue (Config
// languageExemptNoDialogue / languageSilentYearBefore /
// languageNoDialogueTitles)? A file with no spoken language is never in the
// wrong one, so the language rule leaves such rows alone. `audioTags` are the
// row's already-normalized audio tags, so the zxx ("no linguistic content")
// test needs no re-parsing.
bool noDialogueException(const MediaFile& row,
                         const std::vector<std::wstring>& audioTags,
                         const Config& cfg);

// A title matches a pattern list: case-insensitive substring, or a '*' glob
// when the pattern contains one. Used by the no-dialogue exception.
bool titleMatchesAny(const std::wstring& title,
                     const std::vector<std::wstring>& patterns);

// The decision for one row. Unknown means the row says nothing usable (no
// probe data, no language tags and the unknown switch off, or an empty
// preferred_languages list), and Unknown rows are never moved.
LanguageVerdict classifyLanguages(const MediaFile& row, const Config& cfg);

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
