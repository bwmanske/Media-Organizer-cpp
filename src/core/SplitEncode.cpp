// src/core/SplitEncode.cpp - see SplitEncode.h for the contract and why each
// detail of it exists.
#include "core/SplitEncode.h"

#include "core/Config.h"
#include "core/Ffprobe.h"
#include "core/PathIdentity.h"
#include "core/PathSafety.h"
#include "core/Reports.h"
#include "core/SplitFiles.h"   // episodeToken, for the log and the report
#include "core/common.h"

#include <windows.h>
#include <shlobj.h>   // SHGetFolderPathW, for the folders an installer offers
#include <mprapi.h>   // WNetAddConnection2W, for the drive letter a long path needs

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cwctype>
#include <filesystem>
#include <map>
#include <thread>

namespace fs = std::filesystem;

namespace mo {

const wchar_t* const kSplitEncodeScript = L"split_encode";

namespace {

// The floor of an output we did not write ourselves: a real encode of a TV part
// is tens of megabytes, so a few kilobytes is an encoder that wrote a header and
// gave up. Same number the plan's "already on disk" test uses.
constexpr long long kMinOutputBytes = 20ll * 1024 * 1024;

// HandBrakeCLI's own path limit. It is MAX_PATH, not the API's limit: the tool
// opens its input through the ordinary Win32 file calls, so a 260-character path
// is "unrecognized file type" to it and a perfectly readable file to ffprobe.
constexpr size_t kToolPathLimit = 260;

// A rename onto a share can fail for a second because the file is still open by
// the encoder's own process, by antivirus, or by the media server watching that
// folder. Trying again is what the reference pipeline did; giving up is what
// loses a finished encode.
constexpr int kReplaceTries = 8;

std::wstring fmtSeconds(double s)
{
    wchar_t buf[32];
    std::swprintf(buf, sizeof(buf), L"%.3f", s);
    return buf;
}

bool pathIEquals(const std::wstring& a, const std::wstring& b)
{
    return iequals(a, b);
}

// A path's root for mapping purposes: a UNC path's share, otherwise its volume.
std::wstring shareRootOf(const std::wstring& path)
{
    if (!startsWith(path, L"\\\\")) {
        if (path.size() >= 2 && path[1] == L':') return path.substr(0, 2);
        return std::wstring();
    }
    size_t seen = 0;
    for (size_t i = 2; i < path.size(); ++i) {
        if (path[i] == L'\\') {
            ++seen;
            if (seen == 2) return path.substr(0, i);
        }
    }
    return path;
}

// A shorter spelling of `path` through one map: the map's root replaced by its
// letter. Empty when the map does not cover the path or does not help.
std::wstring throughMap(const std::wstring& path, const DriveMap& map)
{
    if (map.letter.size() != 2 || map.uncRoot.empty()) return std::wstring();
    if (path.size() <= map.uncRoot.size()) return std::wstring();
    if (!pathIEquals(path.substr(0, map.uncRoot.size()), map.uncRoot)) return std::wstring();
    const wchar_t next = path[map.uncRoot.size()];
    if (next != L'\\' && next != L'/') return std::wstring();
    std::wstring cand = map.letter + path.substr(map.uncRoot.size());
    return cand;
}

void sleepMs(int ms)
{
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

// Seconds since a batch or a chunk started, for the row's "encode" column. An
// hour-long encode is a plain number of seconds, not an int64 of ticks.
double elapsedSeconds(const std::chrono::steady_clock::time_point& started)
{
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
}

// A shell folder (Program Files, and its 32-bit twin), or empty. Used only to
// look for an encoder the user did not point at: those are the two folders its
// installer offers, on whatever drive that machine keeps them.
std::wstring knownFolder(int folderId)
{
    wchar_t path[MAX_PATH] = L"";
    if (FAILED(SHGetFolderPathW(nullptr, folderId, nullptr, 0, path)))
        return std::wstring();
    return path;
}

// The machine's own mapped drives, as maps. X: -> \\host\share is the case that
// matters: a persistent mapping already exists for the library's server, and
// reusing it is cheaper and less surprising than inventing a new letter.
std::vector<DriveMap> machineMaps()
{
    std::vector<DriveMap> out;
    for (wchar_t ch = L'A'; ch <= L'Z'; ++ch) {
        const std::wstring drive = std::wstring(1, ch) + L":\\";
        if (GetDriveTypeW(drive.c_str()) != DRIVE_REMOTE) continue;
        const std::wstring unc = remoteRootAsUnc(drive);
        if (unc.empty()) continue;
        out.push_back(DriveMap{ std::wstring(1, ch) + L":", unc });
    }
    return out;
}

// Letters no drive is using. Q-T are left out: reserved by the shell for the
// "extra drives" it hands out invisibly, which is where a mapping made there
// goes missing between two runs.
std::vector<std::wstring> freeLetters()
{
    const DWORD bits = GetLogicalDrives();
    std::vector<std::wstring> out;
    for (wchar_t ch = L'A'; ch <= L'Z'; ++ch) {
        if (ch >= L'Q' && ch <= L'T') continue;
        if (bits & (1u << (ch - L'A'))) continue;
        out.push_back(std::wstring(1, ch) + L":");
    }
    return out;
}

// (mapDrive and unmapDrive are declared in the header and defined below: the job
// and the tests both need them, so they are not file-local.)

} // namespace

// ---------------------------------------------------------------------------
// pure pieces
// ---------------------------------------------------------------------------

std::wstring partPathFor(const std::wstring& outPath)
{
    // <name>.mp4 -> <name>.part.mp4. The extension is only dropped when what
    // follows the last dot looks like one: an episode name full of dots
    // ("Billy & Mandy.S05E14a - Sleepover") has no extension to drop, and treating
    // "Sleepover" as one would name the tmp file after the wrong part of the name.
    const std::wstring name = baseNameOf(outPath);
    const size_t dot = name.find_last_of(L'.');
    std::wstring stem = name;
    if (dot != std::wstring::npos && dot > 0 && name.size() - dot - 1 <= 4) {
        bool looksLikeAnExtension = true;
        for (size_t i = dot + 1; i < name.size(); ++i)
            if (!std::iswalnum(static_cast<wint_t>(name[i]))) { looksLikeAnExtension = false; break; }
        if (looksLikeAnExtension) stem = name.substr(0, dot);
    }
    return joinPath(dirNameOf(outPath), stem + L".part.mp4");
}

double encodeToleranceSeconds(double wantedSeconds)
{
    return std::max(6.0, wantedSeconds * 0.03);
}

double existingOutputToleranceSeconds()
{
    return 3.0;
}

bool outputLooksDone(bool exists, long long sizeBytes, bool haveMeasured,
                     double measured, double wantedSeconds)
{
    if (!exists || sizeBytes < kMinOutputBytes) return false;
    if (!haveMeasured) return false;
    return std::fabs(measured - wantedSeconds) <= existingOutputToleranceSeconds();
}

std::vector<std::wstring> handBrakeArgs(const std::wstring& source,
                                        const std::wstring& part,
                                        double start, double stop,
                                        const EncodeOptions& opt)
{
    // The two range arguments are the whole reason this job needs a contract:
    // a bare number is accepted by the parser, silently ignored, and the tool
    // encodes the entire file. Hence "seconds:" on both. And --stop-at is counted
    // from --start-at, so it is a duration - passing the end position here cuts
    // the part short by however long the intro is.
    return {
        L"-i", source,
        L"-o", part,
        L"--start-at", L"seconds:" + fmtSeconds(start),
        L"--stop-at", L"seconds:" + fmtSeconds(std::max(0.0, stop - start)),
        L"--preset-import-gui",
        L"--preset", opt.preset,
    };
}

EncodeVerdict classifyEncode(const ToolRun& run, bool partExists, bool haveMeasured,
                             double measured, double wantedSeconds)
{
    EncodeVerdict v;
    v.status = L"failed";
    if (!run.started) {
        v.note = run.error.empty() ? L"the encoder could not be started" : run.error;
        return v;
    }
    if (run.cancelled) {
        // Not a fault: the chunk is still waiting, and saying "failed" would make
        // the row look like it needs attention when it only needs the job run again.
        v.status = L"cancelled";
        v.note = L"stopped while encoding";
        v.keepPart = true;   // the next pass checks it, and re-encodes if it is no good
        return v;
    }
    if (run.timedOut) {
        v.note = L"the encode ran out of its time allowance";
        return v;
    }
    if (run.exitCode != 0) {
        v.note = L"the encoder stopped with code " + std::to_wstring(run.exitCode);
        return v;
    }
    if (!partExists) {
        v.note = L"the encoder finished but wrote nothing";
        return v;
    }
    if (!haveMeasured) {
        v.note = L"the encode could not be measured, so it cannot be trusted";
        return v;
    }
    const double want = std::max(0.0, wantedSeconds);
    if (std::fabs(measured - want) > encodeToleranceSeconds(want)) {
        v.note = L"the encode is " + std::to_wstring(static_cast<long long>(std::llround(measured))) +
                 L" s, the plan asked for " +
                 std::to_wstring(static_cast<long long>(std::llround(want))) +
                 L" s - not published";
        return v;
    }
    v.status = L"done";
    v.note.clear();
    v.publish = true;
    return v;
}

bool tooLongForEncoder(const std::wstring& path)
{
    return path.size() >= kToolPathLimit;
}

std::wstring shortSourceFor(const std::wstring& path, const std::vector<DriveMap>& maps)
{
    if (!tooLongForEncoder(path)) return path;
    std::wstring best = path;
    // Deepest root first: a map to the folder that holds the file shortens the
    // path far more than one to the share, and any map that gets under the limit
    // will do - the shortest candidate is the one that leaves the most room.
    std::vector<const DriveMap*> usable;
    for (const auto& m : maps)
        if (!throughMap(path, m).empty()) usable.push_back(&m);
    std::sort(usable.begin(), usable.end(),
              [](const DriveMap* a, const DriveMap* b) {
                  return a->uncRoot.size() > b->uncRoot.size();
              });
    for (const auto* m : usable) {
        const std::wstring cand = throughMap(path, *m);
        if (!tooLongForEncoder(cand)) return cand;
        if (cand.size() < best.size()) best = cand;
    }
    return best;
}

std::vector<std::wstring> rootsToMap(const std::wstring& path)
{
    // Deepest first, for the same reason as the map choice: mapping the file's own
    // folder is the last resort that still works when the share root is not enough.
    std::vector<std::wstring> out;
    const std::wstring parent = dirNameOf(path);
    if (!parent.empty() && parent != path) out.push_back(parent);
    const std::wstring share = shareRootOf(path);
    if (!share.empty() && std::find(out.begin(), out.end(), share) == out.end())
        out.push_back(share);
    return out;
}

std::wstring mapForPath(const std::wstring& path, const std::vector<DriveMap>& knownMaps,
                        const std::vector<std::wstring>& freeLetters,
                        const MakeMapFn& makeMap, DriveMap* createdOut)
{
    const std::wstring known = shortSourceFor(path, knownMaps);
    if (!tooLongForEncoder(known)) return known;
    for (const std::wstring& root : rootsToMap(path)) {
        for (const std::wstring& letter : freeLetters) {
            if (!makeMap) return std::wstring();
            if (!makeMap(letter, root)) continue;
            DriveMap made{ letter, root };
            const std::wstring cand = throughMap(path, made);
            if (cand.empty()) continue;
            if (createdOut) *createdOut = made;
            if (!tooLongForEncoder(cand)) return cand;
        }
    }
    return std::wstring();
}

bool mapDrive(const std::wstring& letter, const std::wstring& uncRoot)
{
    if (letter.empty() || uncRoot.empty()) return false;
    NETRESOURCEW conn{};
    conn.dwType = RESOURCETYPE_DISK;
    std::wstring local = letter;      // "X:" - the bare device name, which WNet wants
    conn.lpLocalName = local.data();
    conn.lpRemoteName = const_cast<LPWSTR>(uncRoot.c_str());
    conn.dwUsage = 0;                 // not persistent: unmapDrive undoes it
    const DWORD err = WNetAddConnection2W(&conn, nullptr, nullptr, 0);
    // Already assigned is a success for our purposes: the letter points where the
    // job needs it to point, and the job only unmaps the letters it recorded.
    return err == NO_ERROR || err == ERROR_ALREADY_ASSIGNED;
}

void unmapDrive(const std::wstring& letter)
{
    if (letter.empty()) return;
    std::wstring local = letter;
    WNetCancelConnection2W(local.data(), 0, TRUE);
}

bool skipFlaggedChunk(const EncodeJob& job, const EncodeOptions& opt)
{
    return job.flagged && !opt.encodeFlagged;
}

// ---------------------------------------------------------------------------
// the report's shape
// ---------------------------------------------------------------------------

const std::vector<std::wstring>& splitEncodeColumns()
{
    static const std::vector<std::wstring> cols{
        L"episode", L"part", L"source file", L"start", L"stop", L"length",
        L"output file", L"status", L"encode", L"notes",
    };
    return cols;
}

std::vector<std::wstring> splitEncodeCells(const EncodeJob& job, const ChunkResult& r)
{
    std::vector<std::wstring> cells{
        job.episode,
        std::to_wstring(job.which),
        job.sourcePath,
        fmtSeconds(job.start),
        fmtSeconds(job.stop),
        fmtSeconds(std::max(0.0, job.stop - job.start)),
        job.outPath,
        r.status,
        r.seconds > 0.0 ? std::to_wstring(static_cast<long long>(std::llround(r.seconds))) + L"s"
                        : std::wstring(),
        r.note,
    };
    return cells;
}

// ---------------------------------------------------------------------------
// running one chunk
// ---------------------------------------------------------------------------

ChunkResult encodeChunk(const EncodeJob& job, const EncodeOptions& opt,
                        const std::vector<DriveMap>& maps, const EncodeDeps& deps,
                        const std::wstring& logDir)
{
    ChunkResult r;
    r.chunkId = job.chunkId;
    r.status = L"failed";

    const double wanted = std::max(0.0, job.stop - job.start);
    auto existsAndSize = [&](const std::wstring& p, long long* sizeOut) {
        if (!deps.exists) return false;
        return deps.exists(p, sizeOut);
    };
    auto measure = [&](const std::wstring& p, double* out) {
        if (!deps.measure) return false;
        return deps.measure(p, out);
    };
    // The only step that makes the planned name real. Renaming a measured part
    // beats writing straight to the final name: a batch that was interrupted
    // leaves a half-file under the tmp name, never a truncated episode under the
    // real one. It retries because on a share the file is often still open by the
    // encoder's own process, by antivirus, or by the media server watching the
    // folder, and waiting a second is usually enough.
    auto publish = [&](const std::wstring& from) {
        for (int i = 0; i < kReplaceTries; ++i) {
            std::error_code ec;
            fs::rename(apiPath(from), apiPath(job.outPath), ec);
            if (!ec) return true;
            if (deps.cancelled && deps.cancelled()) return false;
            sleepMs(500 + 700 * i);
        }
        return false;
    };

    const std::wstring part = partPathFor(job.outPath);

    // Already encoded? This is what makes a re-run cheap, and what stops a second
    // pass from encoding over an output that is already sitting on the share.
    long long outBytes = 0;
    if (existsAndSize(job.outPath, &outBytes)) {
        double got = 0.0;
        const bool have = measure(job.outPath, &got);
        if (outputLooksDone(true, outBytes, have, got, wanted)) {
            r.status = L"done";
            r.how = L"existing";
            r.note = L"already on disk";
            r.measured = got;
            r.hasMeasured = have;
            // A part file left beside a finished output is not evidence of
            // anything any more, and it is 200 MB of evidence: clear it.
            long long staleBytes = 0;
            if (existsAndSize(part, &staleBytes)) deleteFile(part);
            return r;
        }
        if (have) {
            // It exists but is not this chunk: say what it measured, rather than
            // encoding over it and losing the only clue that something is odd.
            r.note = L"an output of " + std::to_wstring(static_cast<long long>(std::llround(got))) +
                     L" s is already there, not " +
                     std::to_wstring(static_cast<long long>(std::llround(wanted))) + L" s";
            return r;
        }
    }

    // A part file left by a run that was killed or crashed: if it measures right,
    // finish it rather than encoding the same ten minutes again.
    long long partBytes = 0;
    if (existsAndSize(part, &partBytes)) {
        double got = 0.0;
        const bool have = measure(part, &got);
        if (outputLooksDone(true, partBytes, have, got, wanted)) {
            r.measured = got;
            r.hasMeasured = have;
            if (publish(part)) {
                r.status = L"done";
                r.how = L"part";
                r.note = L"part file from an earlier run, verified and published";
            } else {
                r.status = L"failed";
                r.note = L"the part file an earlier run left is the right length, but"
                         L" would not move into place";
                r.keepPart = true;
            }
            return r;
        }
        deleteFile(part);
    }

    // The folder, with a wait if the share is down: NAS reboots happen in the
    // middle of a batch that runs for hours.
    const std::wstring outDir = dirNameOf(job.outPath);
    if (!outDir.empty() && !isDirectory(outDir)) {
        if (!createDirectories(outDir)) {
            const bool back = deps.shareUp && deps.shareUp(outDir);
            if (!back || !createDirectories(outDir)) {
                r.note = L"could not create the output folder" +
                         (back ? std::wstring() : L" - the share did not come back");
                return r;
            }
        }
    }

    // The source, shortened if it has to be: the tool cannot read a long path,
    // and the plan cannot do anything about where the user's folder names sit.
    std::vector<DriveMap> usable = maps;
    std::wstring source = shortSourceFor(job.sourcePath, usable);
    if (tooLongForEncoder(source)) {
        DriveMap made;
        const MakeMapFn maker = deps.makeMap ? deps.makeMap : MakeMapFn(mapDrive);
        const std::wstring mapped =
            mapForPath(job.sourcePath, usable, freeLetters(), maker, &made);
        if (!mapped.empty()) {
            usable.push_back(made);
            source = mapped;
            // The job unmaps what a run created: a letter borrowed for one long
            // file must not be left on the machine afterwards.
            if (deps.mapMade && !made.letter.empty()) deps.mapMade(made);
        }
    }
    if (tooLongForEncoder(source)) {
        r.note = L"the source path is " + std::to_wstring(source.size()) +
                 L" characters - too long for the encoder to open";
        return r;
    }

    std::wstring logPath;
    if (!logDir.empty()) {
        std::wstring tag = job.episode.empty() ? L"chunk" : job.episode;
        tag += L"-part" + std::to_wstring(job.which);
        for (auto& ch : tag)
            if (std::wstring(L"\\/:*?\"<>|").find(ch) != std::wstring::npos) ch = L'-';
        logPath = joinPath(logDir, tag + L".log");
    }

    const std::vector<std::wstring> args = handBrakeArgs(source, part, job.start, job.stop, opt);
    const auto started = std::chrono::steady_clock::now();
    ToolRun run;
    if (deps.tool) run = deps.tool(opt.handBrakePath, args, opt.timeoutSeconds, logPath);
    r.seconds = elapsedSeconds(started);
    r.logPath = logPath;

    double got = 0.0;
    bool have = false;
    long long partSize = 0;
    const bool partThere = existsAndSize(part, &partSize);
    if (partThere) {
        have = measure(part, &got);
        r.measured = got;
        r.hasMeasured = have;
    }

    const EncodeVerdict v = classifyEncode(run, partThere, have, got, wanted);
    r.status = v.status;
    r.note = v.note;
    // Two explanations are better than one, as long as they are not the same one
    // twice: what the tool said, and what the check found.
    if (!run.error.empty() && !r.note.empty() && r.note.find(run.error) == std::wstring::npos)
        r.note += L"; " + run.error;

    if (v.publish) {
        // Measured and approved: only now does the chunk get its planned name.
        if (publish(part)) {
            r.status = L"done";
            r.how = L"encoded";
            r.note.clear();
        } else {
            r.status = L"failed";
            r.note = L"encoded, but the output file would not move into place - left as " +
                     baseNameOf(part);
            r.keepPart = true;
        }
    } else if (r.status == L"failed" && partThere && !v.keepPart) {
        // A part that failed the check is not a partial output, it is garbage:
        // leaving it would only make the next pass guess.
        deleteFile(part);
    }

    return r;
}

// ---------------------------------------------------------------------------
// the batch
// ---------------------------------------------------------------------------

std::vector<ChunkResult> encodeBatch(const std::vector<EncodeJob>& jobs,
                                     const EncodeOptions& opt,
                                     const std::vector<DriveMap>& maps,
                                     const EncodeDeps& deps,
                                     const std::wstring& logDir)
{
    std::map<long long, ChunkResult> byId;
    for (const auto& j : jobs) {
        if (skipFlaggedChunk(j, opt)) {
            ChunkResult r;
            r.chunkId = j.chunkId;
            r.status = L"skipped";
            r.note = L"its cut points are estimated - switch on "
                     L"\"Encode estimated cuts\" to encode it";
            byId[j.chunkId] = r;
        }
    }

    std::vector<EncodeJob> pending;
    for (const auto& j : jobs)
        if (!byId.count(j.chunkId)) pending.push_back(j);

    const size_t total = jobs.size();
    size_t doneCount = byId.size();
    for (int pass = 1; pass <= std::max(1, opt.passes) && !pending.empty(); ++pass) {
        std::vector<EncodeJob> failed;
        for (const auto& job : pending) {
            if (deps.cancelled && deps.cancelled()) {
                // Everything still queued keeps its place; the row is not touched,
                // so the next run starts here. This is not a failure - the chunk
                // was never attempted - and saying so keeps a cancelled batch from
                // looking like a broken one.
                ChunkResult r;
                r.chunkId = job.chunkId;
                r.status = L"cancelled";
                r.note = L"not reached: the run was stopped";
                byId[job.chunkId] = r;
                continue;
            }
            if (deps.progress) deps.progress(++doneCount, total, L"Encoding episode files");
            const ChunkResult r = encodeChunk(job, opt, maps, deps, logDir);
            byId[job.chunkId] = r;
            if (r.status != L"done") failed.push_back(job);
        }
        pending = failed;
        if (pending.empty() || pass >= opt.passes) break;
        // A pause between passes, and a check that the share is answering: the
        // failures that cost a retry are almost always one of those two.
        for (int waited = 0; waited < deps.retryPauseMs; waited += 250) {
            if (deps.cancelled && deps.cancelled()) break;
            sleepMs(250);
        }
        if (!pending.empty() && deps.shareUp && !deps.shareUp(pending.front().outPath)) break;
    }

    std::vector<ChunkResult> out;
    out.reserve(jobs.size());
    for (const auto& j : jobs) {
        const auto it = byId.find(j.chunkId);
        if (it != byId.end()) out.push_back(it->second);
    }
    return out;
}

// ---------------------------------------------------------------------------
// the job
// ---------------------------------------------------------------------------

namespace {

// HandBrakeCLI.exe with nothing configured. HandBrake's installer does not add
// itself to PATH, so a normal install is found by looking where the installer
// offers to put it. Anything else - a portable build in a tools folder - is what
// the Encoding dialog's folder row is for.
std::wstring searchEncoder()
{
    if (const std::wstring found = findTool(L"HandBrakeCLI"); !found.empty())
        return found;
    std::vector<std::wstring> dirs;
    if (const std::wstring pf = knownFolder(CSIDL_PROGRAM_FILES); !pf.empty())
        dirs.push_back(joinPath(pf, L"HandBrake"));
    if (const std::wstring pf86 = knownFolder(CSIDL_PROGRAM_FILESX86); !pf86.empty())
        dirs.push_back(joinPath(pf86, L"HandBrake"));
    for (const std::wstring& dir : dirs) {
        const std::wstring cand = joinPath(dir, L"HandBrakeCLI.exe");
        if (pathExists(cand)) return cand;
    }
    return std::wstring();
}

} // namespace

EncoderCheck checkEncoderFolder(const std::wstring& folder)
{
    EncoderCheck c;
    if (folder.empty()) return c;   // "search" - a legal entry, nothing to badge

    // A file in a folder row is the old spelling of this setting, or a picker that
    // was pointed at the tool itself: worth naming separately, because the fix is
    // one keystroke and not a search for the folder.
    if (pathExists(folder) && !isDirectory(folder)) {
        c.badge = L"Not a folder";
        c.detail = L"\"" + folder + L"\" is a file, not a folder. This row wants the "
                   L"folder that holds HandBrakeCLI.exe.";
        return c;
    }
    if (!isDirectory(folder)) {
        c.badge = L"Missing";
        c.detail = L"The folder \"" + folder + L"\" cannot be opened, so there is no "
                   L"HandBrakeCLI.exe here to encode with. Fix the folder, or clear "
                   L"the row to let the program search PATH and Program Files.";
        return c;
    }
    const std::wstring exe = joinPath(folder, L"HandBrakeCLI.exe");
    if (!pathExists(exe)) {
        c.badge = L"No HandBrakeCLI";
        c.detail = L"\"" + folder + L"\" holds no HandBrakeCLI.exe. Point the row at "
                   L"the folder that does, or clear it to search PATH and Program Files.";
        return c;
    }
    c.exe = exe;
    return c;
}

std::wstring encoderPath(const Config& cfg)
{
    // A configured folder is an answer, not a hint. If the user named a folder and
    // that folder has no encoder in it, the job has to say so: falling back to
    // whichever HandBrake happens to be installed encodes the whole batch with
    // something other than what the settings screen shows, and the only clue that
    // it happened is a different encoder in the per-chunk logs.
    if (!cfg.splitHandBrakeDir.empty())
        return checkEncoderFolder(cfg.splitHandBrakeDir).exe;
    return searchEncoder();
}

JobOutcome jobSplitEncode(JobContext& ctx)
{
    JobOutcome out;
    Database& db = *ctx.db;
    Logger& log = *ctx.log;
    const Config& cfg = ctx.cfg;
    const bool apply = ctx.mode == runmode::APPLY;

    const std::vector<SplitChunkRow> rows = db.splitChunks();
    std::map<std::wstring, SplitSourceRow> sources;
    for (const auto& s : db.splitSources()) sources[s.sourcePath] = s;

    std::vector<EncodeJob> jobs;
    long long alreadyDone = 0;
    for (const auto& c : rows) {
        if (c.status == L"done") { ++alreadyDone; continue; }
        EncodeJob j;
        j.chunkId = c.id;
        j.sourcePath = c.sourcePath;
        j.outPath = c.outPath;
        j.which = c.which;
        j.episode = episodeToken(c.season, c.episode);
        j.start = c.start;
        j.stop = c.stop;
        const auto it = sources.find(c.sourcePath);
        j.flagged = it != sources.end() && it->second.detectStatus == L"flag";
        jobs.push_back(j);
    }

    PlanTable table;
    table.columns = splitEncodeColumns();

    if (jobs.empty()) {
        ctx.plan = table;
        out.ok = true;
        out.message = rows.empty()
            ? L"Nothing to encode: no split-file plan is staged. Run \"Detect Split Files\" first."
            : L"Nothing to encode: all " + std::to_wstring(alreadyDone) +
              L" planned episode file(s) are already done.";
        return out;
    }

    // Checked once, through the same function the Encoding dialog badges with, so
    // the sentence in the log is the sentence the row showed when the folder was
    // typed in.
    const EncoderCheck enc = checkEncoderFolder(cfg.splitHandBrakeDir);
    const std::wstring exe = enc.exe;
    if (exe.empty()) {
        ctx.plan = table;
        out.ok = false;
        out.message = cfg.splitHandBrakeDir.empty()
            ? std::wstring(L"HandBrakeCLI.exe was not found. Install the CLI build of "
                           L"HandBrake in Program Files\\HandBrake, put it on PATH, or "
                           L"name its folder under File > Settings > Encoding.")
            : enc.detail + L" The job will not encode with a different build than the "
              L"one that was asked for.";
        return out;
    }

    EncodeOptions opt;
    opt.handBrakePath = exe;
    opt.preset = cfg.splitPreset.empty() ? L"BHP-720p" : cfg.splitPreset;
    opt.timeoutSeconds = cfg.splitEncodeTimeoutSeconds;
    opt.passes = cfg.splitEncodePasses;
    opt.encodeFlagged = cfg.splitEncodeFlagged;

    // The dry run answers the two questions a user actually has before committing
    // an afternoon of encoding: what would be encoded, and what it would cost.
    if (!apply) {
        double secondsPlanned = 0.0;
        long long skippedFlagged = 0;
        for (const auto& j : jobs) {
            ChunkResult r;
            if (skipFlaggedChunk(j, opt)) {
                r.status = L"skipped";
                r.note = L"estimated cut - not encoded unless \"Encode estimated cuts\" is on";
                ++skippedFlagged;
            } else {
                r.status = L"planned";
                r.note = L"not encoded: dry run";
            }
            secondsPlanned += std::max(0.0, j.stop - j.start);
            table.rows.push_back(splitEncodeCells(j, r));
        }
        ctx.plan = table;
        ctx.stats = {
            { L"episode files to encode", static_cast<long long>(jobs.size() - skippedFlagged) },
            { L"flagged, waiting for a look", skippedFlagged },
            { L"already encoded", alreadyDone },
            { L"media to encode", static_cast<long long>(secondsPlanned / 60.0) },
        };
        // The same report the encode pass writes, so the dry run can be read (or
        // printed) before the afternoon of encoding is committed to.
        std::wstring stamp = L"none";
        try {
            const auto paths = writePlan(cfg, kSplitEncodeScript, L"encode_plan", table);
            stamp = baseNameOf(paths.first);
        } catch (...) {
            log.warning(L"[ENCODE] Could not write the encode report.");
        }
        std::wstring msg = std::to_wstring(jobs.size()) + L" episode file(s) staged, " +
                           std::to_wstring(jobs.size() - skippedFlagged) +
                           L" would be encoded (" +
                           std::to_wstring(static_cast<long long>(secondsPlanned / 60.0)) +
                           L" minutes of media)";
        if (skippedFlagged)
            msg += L", " + std::to_wstring(skippedFlagged) +
                   L" flagged for a look first";
        if (alreadyDone) msg += L", " + std::to_wstring(alreadyDone) + L" already done";
        msg += L". Dry run: nothing encoded. Report: " + stamp;
        ctx.summary = msg;
        out.ok = true;
        out.message = msg;
        return out;
    }

    log.info(L"[ENCODE] " + baseNameOf(exe) + L" preset \"" + opt.preset + L"\", " +
             std::to_wstring(jobs.size()) + L" staged episode file(s), " +
             std::to_wstring(opt.passes) + L" pass(es), " +
             std::to_wstring(opt.timeoutSeconds) + L"s allowance each");

    const std::wstring logDir = joinPath(cfg.logDirectory, L"split_encode");
    createDirectories(logDir);

    EncodeDeps deps;
    deps.tool = [](const std::wstring& toolExe, const std::vector<std::wstring>& args,
                   int timeoutSeconds, const std::wstring& lpath) {
        return runTool(toolExe, args, timeoutSeconds, lpath, [] { return false; });
    };
    deps.measure = [](const std::wstring& path, double* secondsOut) {
        const ProbeResult p = ffprobeInspectSeconds(path, 180);
        if (!p.ok || p.duration <= 0.0) return false;
        *secondsOut = p.duration;
        return true;
    };
    deps.exists = [](const std::wstring& path, long long* sizeOut) {
        const auto bytes = fileSizeOf(path);
        if (!bytes) return false;
        if (sizeOut) *sizeOut = *bytes;
        return true;
    };
    deps.shareUp = [&log](const std::wstring& path) {
        const std::wstring root = shareRootOf(path);
        if (root.empty()) return true;
        for (int waited = 0; waited < 900; waited += 15) {
            if (isDirectory(root)) return true;
            log.warning(L"[ENCODE] " + root + L" is not answering - waiting " +
                        std::to_wstring(waited) + L"s of 900");
            sleepMs(15000);
        }
        return isDirectory(root);
    };
    deps.cancelled = [&ctx] { return ctx.cancelRequested(); };
    deps.progress = [&ctx](size_t done, size_t total, const std::wstring& label) {
        ctx.report(static_cast<long long>(done), static_cast<long long>(total), label);
    };

    const auto started = std::chrono::steady_clock::now();
    std::vector<DriveMap> madeMaps;
    deps.mapMade = [&madeMaps](const DriveMap& m) {
        for (const auto& e : madeMaps)
            if (iequals(e.letter, m.letter)) return;
        madeMaps.push_back(m);
    };
    const std::vector<ChunkResult> results =
        encodeBatch(jobs, opt, machineMaps(), deps, logDir);
    const double wall = elapsedSeconds(started);
    // Borrowed letters go back: a mapping made to get one long path under the
    // encoder's limit is this run's business, not the machine's.
    for (const auto& m : madeMaps) unmapDrive(m.letter);

    long long encoded = 0, doneOnDisk = 0, failed = 0, skipped = 0, cancelled = 0;
    double mediaSeconds = 0.0, encodeSeconds = 0.0;
    for (size_t i = 0; i < jobs.size(); ++i) {
        const EncodeJob& j = jobs[i];
        const ChunkResult& r = results[i];
        mediaSeconds += std::max(0.0, j.stop - j.start);
        encodeSeconds += r.seconds;
        table.rows.push_back(splitEncodeCells(j, r));

        if (r.status == L"done") {
            if (r.how == L"existing") ++doneOnDisk; else ++encoded;
            db.setSplitChunkOutcome(j.chunkId, L"done", r.measured, r.hasMeasured,
                                    r.note, r.logPath, r.seconds);
            db.logAction(kSplitEncodeScript, ctx.mode, L"ENCODE", j.outPath,
                         j.episode + L" from " + baseNameOf(j.sourcePath), true);
        } else if (r.status == L"skipped") {
            ++skipped;
            // The row stays where it was: the chunk is waiting for a decision,
            // not reporting a failure.
            db.setSplitChunkOutcome(j.chunkId, L"planned", 0.0, false, r.note,
                                    r.logPath, 0.0);
        } else if (r.status == L"cancelled") {
            ++cancelled;
        } else {
            ++failed;
            log.error(L"[ENCODE] " + j.episode + L" " + baseNameOf(j.outPath) + L": " + r.note);
            db.setSplitChunkOutcome(j.chunkId, L"failed", r.measured, r.hasMeasured,
                                    r.note, r.logPath, r.seconds);
            db.logAction(kSplitEncodeScript, ctx.mode, L"ENCODE", j.outPath, r.note, false);
        }
    }

    std::wstring stamp = L"none";
    try {
        const auto paths = writePlan(cfg, kSplitEncodeScript, L"encode_plan", table);
        stamp = baseNameOf(paths.first);
    } catch (...) {
        log.warning(L"[ENCODE] Could not write the encode report.");
    }

    ctx.plan = table;
    ctx.stats = {
        { L"encoded", encoded },
        { L"already on disk", doneOnDisk },
        { L"failed", failed },
        { L"skipped (estimated cut)", skipped },
        { L"not reached (stopped)", cancelled },
        { L"minutes of media", static_cast<long long>(mediaSeconds / 60.0) },
        { L"minutes of encoding", static_cast<long long>(encodeSeconds / 60.0) },
    };
    std::wstring msg = std::to_wstring(encoded) + L" episode file(s) encoded, " +
                       std::to_wstring(doneOnDisk) + L" already on disk, " +
                       std::to_wstring(failed) + L" failed";
    if (skipped) msg += L", " + std::to_wstring(skipped) + L" skipped (estimated cut)";
    if (cancelled) msg += L", " + std::to_wstring(cancelled) + L" not reached";
    // A batch of one flagged-out clip takes seconds and a batch of a whole show
    // takes an afternoon: the line should read as the time it actually took.
    msg += wall >= 60.0
        ? L" in " + std::to_wstring(static_cast<long long>(wall / 60.0)) + L" min"
        : L" in " + std::to_wstring(static_cast<long long>(wall + 0.5)) + L" s";
    msg += L". Report: " + stamp;
    ctx.summary = msg;
    out.ok = failed == 0 && cancelled == 0;
    out.message = msg;
    return out;
}

} // namespace mo
