// src/core/SplitEncode.h - turning one planned part of a split file into one file
//
// The plan (core/SplitFiles.h) says: this source file, these seconds, that output
// name. This module runs the encoder over each of those parts and publishes the
// result only when the encoder's own work has been checked.
//
// Everything here comes from the contract the audited Python pipeline settled on
// over 1,669 outputs, and the details are not stylistic - each one is the answer
// to something that went wrong once:
//
//   HandBrakeCLI SILENTLY IGNORES a bare number in --start-at / --stop-at and
//   encodes the whole file. The unit prefix ("seconds:") is mandatory, and
//   --stop-at is a DURATION counted from --start-at, not an end position. Verified
//   on 1.9.2 and 1.11.2.
//
//   So every output is measured before it is trusted: the encoder writes
//   <name>.part.mp4, ffprobe reads its duration, and the final name is reached
//   only by renaming a tmp whose length matches what was asked for. That is what
//   catches the range-arg bug, and anything else an encoder gets up to.
//
//   HandBrakeCLI cannot open a path of 260 characters or more - it reports
//   "unrecognized file type / 0 valid titles" for a file that is perfectly fine
//   and that ffprobe reads without complaint. Long sources are therefore routed
//   through a mapped drive letter, which shortens the path the tool is given.
//
//   A batch runs for hours on network shares, so it must survive the share
//   blinking, an antivirus holding a just-written file, and Cancel. Hence the
//   retry passes, the rename that tries again while a lock clears, the wait for
//   the share to come back, the per-chunk log, and the resumable state: a chunk
//   already recorded `done` is never encoded again, and a `.part.mp4` left by a
//   killed run is verified and finished rather than re-encoded.
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "core/Database.h"
#include "core/Jobs.h"
#include "core/RunTool.h"

namespace mo {

// One chunk of the plan, as the encode pass needs it: the staged chunk row plus
// the one thing the row does not carry - whether the cut points it was planned
// with were measured from the file or estimated (the source row's status).
struct EncodeJob {
    long long chunkId = 0;      // split_chunks.id
    std::wstring sourcePath;
    std::wstring outPath;
    std::wstring episode;       // "S01E29", for the log
    int which = 1;
    bool flagged = false;       // the cut was estimated: only encoded on request
    double start = 0.0;
    double stop = 0.0;
};

struct EncodeOptions {
    std::wstring handBrakePath;              // "" = find HandBrakeCLI.exe
    std::wstring preset = L"BHP-720p";       // a name in the user's GUI preset list
    int timeoutSeconds = 7200;               // one chunk's allowance
    int passes = 3;                          // whole-batch passes over the failures
    bool encodeFlagged = false;              // chunk whose cut was estimated
    int shareWaitSeconds = 900;              // how long a dead share is waited for
};

// --- the command and the arithmetic, pure and testable ----------------------

// <out>\name.mp4 -> <out>\name.part.mp4
std::wstring partPathFor(const std::wstring& outPath);

// How far the measured output may be from what was asked for: 3% of the chunk,
// but never less than 6 s - a keyframe interval and a container's rounding are
// worth more than that on a short part, and anything larger than this means the
// encoder did not do the range it was told to.
double encodeToleranceSeconds(double wantedSeconds);

// An output already on disk counts as finished if it is big enough to be an
// encode and its duration is within this of the plan. Tighter than the encode
// tolerance on purpose: a file we did not just write has had no second chance,
// so only an exact match is trusted.
double existingOutputToleranceSeconds();

bool outputLooksDone(bool exists, long long sizeBytes, bool haveMeasured,
                     double measured, double wantedSeconds);

// The encoder's arguments, in the one form that is known to work. `source` is the
// (possibly drive-mapped) path the tool is given, `part` the tmp output.
std::vector<std::wstring> handBrakeArgs(const std::wstring& source,
                                        const std::wstring& part,
                                        double start, double stop,
                                        const EncodeOptions& opt);

// The verdict for one finished encode: "done", or "fail(...)" with the reason the
// row will show. A tmp that fails the check is deleted by the caller; the final
// name is only ever reached through a rename that this approved.
struct EncodeVerdict {
    std::wstring status;    // done | failed
    std::wstring note;      // what the row records; "" when it went well
    bool publish = false;   // rename the tmp to the final name
    bool keepPart = false;  // leave the tmp for the next pass
};
EncodeVerdict classifyEncode(const ToolRun& run, bool partExists, bool haveMeasured,
                             double measured, double wantedSeconds);

// --- long paths --------------------------------------------------------------

// HandBrakeCLI's own limit: a path this long is not opened by it at all.
bool tooLongForEncoder(const std::wstring& path);

// A drive letter mapped to a share root, so a long UNC path can be rewritten
// through the letter. `maps` are the ones already known or made; the rewrite is
// pure so it can be tested without touching the machine's drive table.
struct DriveMap {
    std::wstring letter;    // "X:"
    std::wstring uncRoot;   // "\\\\server\\share"
};

// The path to hand the tool: unchanged when it is short enough or no map applies,
// the mapped spelling when that gets under the limit. Never longer than the input.
std::wstring shortSourceFor(const std::wstring& path, const std::vector<DriveMap>& maps);

// Maps `uncRoot` to a letter and returns the rewritten path; empty when nothing
// could be mapped. `freeLetters` is the letters still available (the machine's
// own drives are skipped by the caller); `makeMap` does the real mapping and is
// injected so the choice of letter can be tested too.
using MakeMapFn = std::function<bool(const std::wstring& letter, const std::wstring& uncRoot)>;
std::wstring mapForPath(const std::wstring& path, const std::vector<DriveMap>& knownMaps,
                        const std::vector<std::wstring>& freeLetters,
                        const MakeMapFn& makeMap, DriveMap* createdOut = nullptr);

// The real mapping: WNetAddConnection2W, the same call "net use" makes (`subst`
// will not do it, because it refuses a UNC target). Not persistent: the job
// unmaps what it made when it finishes, so a batch that needed a letter for one
// long file does not leave the machine with a new drive.
bool mapDrive(const std::wstring& letter, const std::wstring& uncRoot);
void unmapDrive(const std::wstring& letter);

// The share roots worth mapping, longest first: a map to the root of the share
// that holds `path` is what shortens it, and a deeper root is a better fit.
std::vector<std::wstring> rootsToMap(const std::wstring& path);

// --- running it --------------------------------------------------------------

// The two tools this job uses, injectable so the whole flow - tmp, measure,
// rename, retry - can be tested without an encoder or a real encode.
using EncodeToolFn = std::function<ToolRun(const std::wstring& exe,
                                           const std::vector<std::wstring>& args,
                                           int timeoutSeconds,
                                           const std::wstring& logPath)>;
using MeasureFn = std::function<bool(const std::wstring& path, double* secondsOut)>;
using PathInfoFn = std::function<bool(const std::wstring& path, long long* sizeOut)>;
using ShareUpFn = std::function<bool(const std::wstring& path)>;

struct EncodeDeps {
    EncodeToolFn tool;        // default: runTool
    MeasureFn measure;        // default: ffprobe the file's duration
    PathInfoFn exists;        // default: does the path exist, and how big is it
    ShareUpFn shareUp;        // default: wait for the folder's share to answer
    MakeMapFn makeMap;        // default: mapDrive (a real WNet mapping)
    std::function<void(const DriveMap&)> mapMade;  // a map this run created
    std::function<bool()> cancelled;
    std::function<void(size_t done, size_t total, const std::wstring& label)> progress;
    // Pause before a retry pass, long enough for a lock or a share to clear. It
    // is a dependency and not a constant so a test can ask for no pause at all.
    int retryPauseMs = 15000;
};

struct ChunkResult {
    long long chunkId = 0;
    std::wstring status;      // done | failed | skipped | cancelled
    std::wstring how;         // how a done row was reached: encoded | existing | part
    std::wstring note;
    std::wstring logPath;
    double measured = 0.0;
    bool hasMeasured = false;
    double seconds = 0.0;
    bool keepPart = false;    // the part file is worth keeping for the next pass
};

// Encodes one chunk: makes the folder, looks for a finished output or a salvageable
// part, runs the encoder, measures what came back and renames it into place.
// Never throws; anything that went wrong is in `note`.
ChunkResult encodeChunk(const EncodeJob& job, const EncodeOptions& opt,
                        const std::vector<DriveMap>& maps, const EncodeDeps& deps,
                        const std::wstring& logDir);

// The whole batch: jobs that are not already done, `passes` times over the ones
// that failed, 15 s and a share check between passes. Results are per chunk and
// in input order; the caller decides what to write where.
std::vector<ChunkResult> encodeBatch(const std::vector<EncodeJob>& jobs,
                                     const EncodeOptions& opt,
                                     const std::vector<DriveMap>& maps,
                                     const EncodeDeps& deps,
                                     const std::wstring& logDir);

// A chunk that should not be encoded at all with the current settings: a flagged
// one while split_encode_flagged is off. Reported, never encoded, and the row says
// why.
bool skipFlaggedChunk(const EncodeJob& job, const EncodeOptions& opt);

// The report's shape: one row per chunk the pass considered.
const std::vector<std::wstring>& splitEncodeColumns();
std::vector<std::wstring> splitEncodeCells(const EncodeJob& job, const ChunkResult& r);

// --- the job (script name "split_encode") ------------------------------------

// Reads the staged plan (split_chunks + split_sources), and encodes what is
// waiting. Dry run reports what would be encoded and touches nothing - not the
// media, not the chunk rows. Apply mode encodes to the part file, verifies the
// output's duration against the plan, renames it into place and records the
// result on the chunk row, so an interrupted batch resumes where it stopped.
JobOutcome jobSplitEncode(JobContext& ctx);

// The script name this job records in reports, logs and actions.
extern const wchar_t* const kSplitEncodeScript;

// The encoder the job will use: the configured path if there is one, otherwise
// HandBrakeCLI.exe on PATH or in a usual install folder. Empty = not installed,
// which the job reports instead of failing every chunk separately.
std::wstring encoderPath(const Config& cfg);

// What one folder is worth as the encoder's home, said in the words the Encoding
// dialog's red badge uses so the dialog and the job cannot disagree about whether a
// batch would find its encoder: `exe` is the build a batch would run (empty when
// there is none), `badge` the short word for a folder that cannot give one, and
// `detail` the whole sentence beside it. An empty `folder` means "search PATH and
// the usual install folders", which is a legal entry and never badged - `exe` then
// simply reports what that search found.
struct EncoderCheck {
    std::wstring exe;
    std::wstring badge;
    std::wstring detail;

    bool usable() const { return badge.empty(); }
};
EncoderCheck checkEncoderFolder(const std::wstring& folder);

} // namespace mo
