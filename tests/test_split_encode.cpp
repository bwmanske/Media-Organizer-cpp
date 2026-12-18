// tests/test_split_encode.cpp - turning a planned part of a split file into a
// file: the encoder's command line, the check that it did what it was told, the
// long-path routing, and a whole batch run against a stand-in encoder.
//
// The command shape and the tolerance come from the audited Python pipeline
// (Split-File Encodes/docs/PROCESS.md): 1,669 outputs, and the two bugs that
// shaped it - a range argument HandBrakeCLI accepts but silently ignores, and a
// tool that cannot open a path 260 characters long.
#include "harness.h"
#include "core/PathSafety.h"
#include "core/SplitEncode.h"

#include <cmath>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <vector>
#include <windows.h>

namespace fs = std::filesystem;
using namespace mo;

namespace {

bool closeTo(double a, double b, double tol = 0.01) {
    return std::fabs(a - b) <= tol;
}

bool noteHas(const std::wstring& note, const std::wstring& phrase) {
    return note.find(phrase) != std::wstring::npos;
}

// The -o argument of an encode command: the file the encoder was told to write.
std::wstring outArg(const std::vector<std::wstring>& args) {
    for (size_t i = 0; i + 1 < args.size(); ++i)
        if (args[i] == L"-o") return args[i + 1];
    return std::wstring();
}

// A path past the encoder's own limit, spelled the way a library path really is.
std::wstring longUncPath(size_t target) {
    std::wstring path = L"\\\\bmanske-plex-pc\\Plex-K\\Overflow\\Split File Encodes"
                        L"\\The New Woody Woodpecker Show (1999) S03 1080p PCOCK"
                        L".WEB-DL.AAC2.0.H.264-iVy";
    while (path.size() < target) path += L"\\deeper folder level";
    return path;
}

// A folder for one test's outputs, created fresh.
fs::path scratch(const wchar_t* tag) {
    const fs::path dir = scratchDir(tag);
    std::error_code ec;
    fs::create_directories(dir, ec);
    return dir;
}

void writeFile(const fs::path& p, size_t bytes) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    static const std::string chunk(64 * 1024, 'x');
    for (size_t i = 0; i < bytes; i += chunk.size())
        out.write(chunk.data(), static_cast<std::streamsize>(
            std::min(chunk.size(), bytes - i)));
}

bool fileExists(const fs::path& p) {
    std::error_code ec;
    return fs::exists(p, ec);
}

// ---------------------------------------------------------------------------
// 1. The command line: the one form that is known to work
// ---------------------------------------------------------------------------
void testCommand() {
    BEGIN_TEST("the encode command, in the form HandBrakeCLI honours");
    EncodeOptions opt;
    opt.preset = L"BHP-720p";
    // A real Billy & Mandy cut: the first part of a 2-in-1 file runs from the
    // 32 s intro bumper to the seam at 654.58 s.
    const std::vector<std::wstring> args = handBrakeArgs(
        L"\\\\host\\share\\show\\S05E14E15.mkv",
        L"\\\\host\\share\\show - Output\\Billy & Mandy.S05E14a - Sleepover.part.mp4",
        32.0, 654.583, opt);

    CHECK(args.size() == 11u);
    CHECK_W(args[0], L"-i");
    CHECK_W(args[1], L"\\\\host\\share\\show\\S05E14E15.mkv");
    CHECK_W(args[2], L"-o");
    CHECK_W(args[3], L"\\\\host\\share\\show - Output\\"
                     L"Billy & Mandy.S05E14a - Sleepover.part.mp4");
    CHECK_W(args[4], L"--start-at");
    CHECK_W(args[5], L"seconds:32.000");
    CHECK_W(args[6], L"--stop-at");
    // --stop-at is a DURATION counted from --start-at. Passing the end position
    // instead would cut the part short by the length of the intro.
    CHECK_W(args[7], L"seconds:622.583");
    CHECK_W(args[8], L"--preset-import-gui");
    CHECK_W(args[9], L"--preset");
    CHECK_W(args[10], L"BHP-720p");

    // Both range arguments always carry their unit: a bare number is accepted by
    // the parser, silently ignored, and the whole file is encoded. That is the
    // most expensive bug this pipeline ever had.
    for (size_t i = 0; i + 1 < args.size(); ++i) {
        if (args[i] != L"--start-at" && args[i] != L"--stop-at") continue;
        CHECK(startsWith(args[i + 1], L"seconds:"));
    }

    // A chunk that starts at the first frame still spells the unit, and a chunk
    // with no length does not produce a negative duration.
    const std::vector<std::wstring> head = handBrakeArgs(L"s.mkv", L"o.part.mp4",
                                                         0.0, 100.0, opt);
    CHECK_W(head[5], L"seconds:0.000");
    CHECK_W(head[7], L"seconds:100.000");
    const std::vector<std::wstring> none = handBrakeArgs(L"s.mkv", L"o.part.mp4",
                                                         50.0, 20.0, opt);
    CHECK_W(none[7], L"seconds:0.000");

    // The preset is the user's, whatever it is called.
    EncodeOptions mine;
    mine.preset = L"My 480p";
    CHECK_W(handBrakeArgs(L"s.mkv", L"o.mp4", 0.0, 10.0, mine).back(), L"My 480p");
}

// ---------------------------------------------------------------------------
// 2. Where the output goes, and how close is close enough
// ---------------------------------------------------------------------------
void testNamesAndTolerances() {
    BEGIN_TEST("the part file's name, and the length checks");
    CHECK_W(partPathFor(L"C:\\o\\Billy & Mandy.S05E14a - Sleepover.mp4"),
            L"C:\\o\\Billy & Mandy.S05E14a - Sleepover.part.mp4");
    // A dot in the middle of a name is not mistaken for the extension, and no
    // extension at all is not a crash.
    CHECK_W(partPathFor(L"C:\\o\\show.s01e02"), L"C:\\o\\show.s01e02.part.mp4");
    CHECK_W(partPathFor(L"C:\\o\\a.b.c.mkv"), L"C:\\o\\a.b.c.part.mp4");

    // 3% of the chunk, but never less than 6 s: keyframe spacing and a container's
    // rounding are worth more than that on a short part.
    CHECK(closeTo(encodeToleranceSeconds(1200.0), 36.0));
    CHECK(closeTo(encodeToleranceSeconds(600.0), 18.0));
    CHECK(closeTo(encodeToleranceSeconds(60.0), 6.0));
    CHECK(closeTo(encodeToleranceSeconds(0.0), 6.0));

    // An output we did not write has had no second chance, so only a near-exact
    // match is trusted - tighter than the encode tolerance by design.
    CHECK(existingOutputToleranceSeconds() < encodeToleranceSeconds(600.0));
    CHECK(closeTo(existingOutputToleranceSeconds(), 3.0));
}

// ---------------------------------------------------------------------------
// 3. The verdict on one finished encode
// ---------------------------------------------------------------------------
void testVerdict() {
    BEGIN_TEST("what an encode's outcome means, row and file alike");
    ToolRun good;
    good.started = true;
    good.exitCode = 0;

    // Asked for 622.58 s, got 622.4 s: within 3%, published.
    EncodeVerdict v = classifyEncode(good, true, true, 622.4, 622.583);
    CHECK_W(v.status, L"done");
    CHECK(v.publish);
    CHECK(!v.keepPart);
    CHECK(v.note.empty());

    // The bare-number bug: the whole 1,336 s file encoded instead of the 622 s
    // part. rc=0, a real file on disk, and the only thing that catches it is the
    // length check - so it must not be published.
    v = classifyEncode(good, true, true, 1336.67, 622.583);
    CHECK_W(v.status, L"failed");
    CHECK(!v.publish);
    CHECK(!v.keepPart);          // a wrong encode is garbage, not a partial output
    CHECK(noteHas(v.note, L"not published"));

    // The encoder ran, said nothing was wrong, and wrote no file.
    v = classifyEncode(good, false, false, 0.0, 600.0);
    CHECK_W(v.status, L"failed");
    CHECK(noteHas(v.note, L"wrote nothing"));

    // A file that cannot be read back is not evidence of anything.
    v = classifyEncode(good, true, false, 0.0, 600.0);
    CHECK_W(v.status, L"failed");
    CHECK(noteHas(v.note, L"measured"));

    // The tool itself could not be started - usually HandBrakeCLI missing, which
    // the job says once rather than once per chunk.
    ToolRun absent;
    absent.error = L"HandBrakeCLI.exe was not found";
    v = classifyEncode(absent, false, false, 0.0, 600.0);
    CHECK_W(v.status, L"failed");
    CHECK(noteHas(v.note, L"HandBrakeCLI.exe"));

    // A non-zero exit is the encoder's own explanation.
    ToolRun crashed;
    crashed.started = true;
    crashed.exitCode = 3;
    v = classifyEncode(crashed, true, true, 622.0, 622.5);
    CHECK_W(v.status, L"failed");
    CHECK(noteHas(v.note, L"code 3"));

    // Out of its allowance: not published.
    ToolRun late;
    late.started = true;
    late.timedOut = true;
    v = classifyEncode(late, true, true, 300.0, 622.5);
    CHECK_W(v.status, L"failed");
    CHECK(!v.publish);
    CHECK(noteHas(v.note, L"time allowance"));

    // Cancelled is not failed: the chunk was started, not rejected, and the next
    // run should attempt it again - so the tmp file stays for the salvage check.
    ToolRun stop;
    stop.started = true;
    stop.cancelled = true;
    v = classifyEncode(stop, true, true, 300.0, 622.5);
    CHECK_W(v.status, L"cancelled");
    CHECK(!v.publish);
    CHECK(v.keepPart);
    CHECK(noteHas(v.note, L"stopped"));
}

// ---------------------------------------------------------------------------
// 4. "Already done", so a re-run costs nothing
// ---------------------------------------------------------------------------
void testAlreadyDone() {
    BEGIN_TEST("recognising an output that is already on disk");
    // Too small to be an encode of a TV part: a header and a give-up.
    CHECK(!outputLooksDone(true, 4 * 1024 * 1024, true, 600.0, 600.0));
    // Big enough, but not readable: cannot be trusted.
    CHECK(!outputLooksDone(true, 100ll * 1024 * 1024, false, 0.0, 600.0));
    // 20 s off the plan on a file this program did not write: not close enough.
    CHECK(!outputLooksDone(true, 100ll * 1024 * 1024, true, 620.0, 600.0));
    // Within 3 s: this is the chunk.
    CHECK(outputLooksDone(true, 100ll * 1024 * 1024, true, 598.5, 600.0));
    CHECK(outputLooksDone(true, 100ll * 1024 * 1024, true, 602.5, 600.0));
    // Missing: nothing to decide about.
    CHECK(!outputLooksDone(false, 0, true, 600.0, 600.0));
}

// ---------------------------------------------------------------------------
// 5. Long paths: the tool's 260-character limit
// ---------------------------------------------------------------------------
void testLongPaths() {
    BEGIN_TEST("getting a long share path under the encoder's limit");
    const std::wstring unc = longUncPath(280);
    const std::wstring share = L"\\\\bmanske-plex-pc\\Plex-K";
    const std::wstring folder = dirNameOf(unc);
    CHECK(unc.size() >= 260);
    CHECK(tooLongForEncoder(unc));
    CHECK(!tooLongForEncoder(L"C:\\Video\\TV\\show.mkv"));
    // MAX_PATH counts the terminating NUL, so 259 characters is the longest path
    // the ordinary file calls take - and the longest one HandBrakeCLI can open.
    CHECK(!tooLongForEncoder(std::wstring(259, L'a')));
    CHECK(tooLongForEncoder(std::wstring(260, L'a')));

    // A map to the folder that holds the file is what gets a deep path under the
    // limit: rewriting only the share's host and share name saves 19 characters,
    // which a library folder name spends twice over.
    const std::vector<DriveMap> maps{ { L"X:", folder } };
    const std::wstring mapped = shortSourceFor(unc, maps);
    CHECK_W(mapped, L"X:\\" + baseNameOf(unc));
    CHECK(!tooLongForEncoder(mapped));
    // The case of the root does not matter: one inventory spells the same share
    // three ways, and the map that exists is the one that should be used.
    std::wstring upperRoot = folder;
    for (size_t i = 2; i < share.size(); ++i)
        upperRoot[i] = static_cast<wchar_t>(towupper(upperRoot[i]));
    const std::vector<DriveMap> oddCase{ { L"X:", upperRoot } };
    CHECK_W(shortSourceFor(unc, oddCase), mapped);

    // A map that does not cover the path is not used at all.
    const std::vector<DriveMap> other{ { L"Y:", L"\\\\goofy\\games" } };
    CHECK_W(shortSourceFor(unc, other), unc);

    // A short path is left exactly as it is, even when a map would apply: the
    // tool can read it, and a spelling the user does not recognise is a cost.
    const std::wstring shortPath = share + L"\\Overflow\\short.mkv";
    const std::vector<DriveMap> shareMap{ { L"X:", share } };
    CHECK_W(shortSourceFor(shortPath, shareMap), shortPath);

    // A map that helps but does not get under the limit still returns the shorter
    // spelling rather than the original - the caller then reports how long it is.
    const std::wstring huge = longUncPath(900);
    const std::wstring still = shortSourceFor(huge, shareMap);
    CHECK(still.size() < huge.size());
    CHECK(startsWith(still, L"X:\\"));
    CHECK(tooLongForEncoder(still));

    // What is worth mapping, best first: the folder holding the file, then the
    // share root - whichever leaves the shorter path.
    const std::vector<std::wstring> roots = rootsToMap(unc);
    CHECK(roots.size() == 2u);
    CHECK_W(roots[0], folder);
    CHECK_W(roots[1], share);
    // A local path has a volume, not a share.
    const std::vector<std::wstring> localRoots = rootsToMap(L"C:\\Video\\TV\\a.mkv");
    CHECK(!localRoots.empty());
    CHECK_W(localRoots.back(), L"C:");

    // Making a map: the deepest root first, a letter whose mapping is refused
    // moves on to the next letter, and the map that worked comes back.
    std::vector<std::wstring> tried;
    DriveMap made;
    const std::wstring result = mapForPath(
        unc, {}, { L"P:", L"Q:" },
        [&](const std::wstring& letter, const std::wstring& root) {
            tried.push_back(letter + L"=" + root);
            return letter != L"P:";                 // the first letter is taken
        }, &made);
    CHECK(!result.empty());
    CHECK(!tooLongForEncoder(result));
    CHECK_W(made.letter, L"Q:");
    CHECK_W(made.uncRoot, folder);
    CHECK(tried.size() == 2u);
    CHECK_W(tried[0], L"P:=" + folder);
    CHECK_W(tried[1], L"Q:=" + folder);

    // A known map that already gets the path under the limit means no new mapping.
    int asked = 0;
    const std::wstring reuse = mapForPath(unc, maps, { L"R:" },
                                          [&](const std::wstring&, const std::wstring&) {
                                              ++asked; return true;
                                          });
    CHECK_W(reuse, mapped);
    CHECK(asked == 0);

    // Nothing available: empty, so the caller says why rather than encoding
    // something it cannot read.
    const std::wstring none = mapForPath(unc, {}, {},
                                         [](const std::wstring&, const std::wstring&) {
                                             return false;
                                         });
    CHECK(none.empty());
}

// ---------------------------------------------------------------------------
// 6. Flagged cuts are a decision, not an encode
// ---------------------------------------------------------------------------
void testFlaggedChunks() {
    BEGIN_TEST("an estimated cut waits for a look unless it is asked for");
    EncodeJob job;
    job.flagged = true;
    EncodeOptions opt;
    opt.encodeFlagged = false;
    CHECK(skipFlaggedChunk(job, opt));
    opt.encodeFlagged = true;
    CHECK(!skipFlaggedChunk(job, opt));
    // A measured cut is never skipped for this reason.
    job.flagged = false;
    opt.encodeFlagged = false;
    CHECK(!skipFlaggedChunk(job, opt));
}

// ---------------------------------------------------------------------------
// 7. The report's shape
// ---------------------------------------------------------------------------
void testReportShape() {
    BEGIN_TEST("the encode report's columns and one row of them");
    const std::vector<std::wstring>& cols = splitEncodeColumns();
    EncodeJob job;
    job.episode = L"S01E29";
    job.which = 1;
    job.sourcePath = L"\\\\h\\s\\a.mkv";
    job.outPath = L"\\\\h\\s - Output\\a.S01E29.mp4";
    job.start = 32.0;
    job.stop = 654.583;
    ChunkResult r;
    r.status = L"done";
    r.how = L"encoded";
    r.seconds = 421.5;
    const std::vector<std::wstring> cells = splitEncodeCells(job, r);
    CHECK(cells.size() == cols.size());

    // The columns a person reads after a long run: which episode, whether it
    // worked, and what it cost.
    bool hasStatus = false, hasEncode = false, hasNotes = false, hasEpisode = false;
    int statusCol = -1, encodeCol = -1;
    for (size_t i = 0; i < cols.size(); ++i) {
        if (cols[i] == L"status") { hasStatus = true; statusCol = static_cast<int>(i); }
        if (cols[i] == L"encode") { hasEncode = true; encodeCol = static_cast<int>(i); }
        if (cols[i] == L"notes") hasNotes = true;
        if (cols[i] == L"episode") hasEpisode = true;
    }
    CHECK(hasStatus && hasEncode && hasNotes && hasEpisode);
    CHECK_W(cells[0], L"S01E29");
    CHECK_W(cells[statusCol], L"done");
    CHECK(cells[encodeCol].find(L"422") != std::wstring::npos);
    // A chunk that has not been encoded has no time to show.
    ChunkResult fresh;
    fresh.status = L"planned";
    CHECK(splitEncodeCells(job, fresh)[encodeCol].empty());
}

// ---------------------------------------------------------------------------
// 8. A whole batch against a stand-in encoder
// ---------------------------------------------------------------------------
class FakeEncoder {
public:
    int calls = 0;
    std::vector<std::wstring> ranges;   // every --start-at/--stop-at argument seen
    double reportsSeconds = 0.0;        // what the measure step answers
    int failFirst = 0;                  // the first N calls end badly
    long long bytes = 60ll * 1024 * 1024;
    bool writePart = true;

    ToolRun run(const std::wstring& exe, const std::vector<std::wstring>& args,
                int, const std::wstring& logPath) {
        ToolRun t;
        ++calls;
        CHECK(!exe.empty());
        CHECK(!logPath.empty());
        for (size_t i = 0; i + 1 < args.size(); ++i)
            if (args[i] == L"--start-at" || args[i] == L"--stop-at")
                ranges.push_back(args[i + 1]);
        if (calls <= failFirst) {
            t.started = true;
            t.exitCode = 1;
            return t;
        }
        if (writePart) writeFile(outArg(args), static_cast<size_t>(bytes));
        t.started = true;
        t.exitCode = 0;
        return t;
    }

    bool measure(const std::wstring& path, double* out) {
        if (!fileExists(path)) return false;
        *out = reportsSeconds;
        return true;
    }

    bool exists(const std::wstring& path, long long* sizeOut) {
        std::error_code ec;
        const auto n = fs::file_size(path, ec);
        if (ec) return false;
        if (sizeOut) *sizeOut = static_cast<long long>(n);
        return true;
    }
};

// A fake job runner: the same tool call, with the log path recorded for later.
EncodeDeps fakeDeps(FakeEncoder& fake, const std::function<bool()>& cancelled) {
    EncodeDeps deps;
    deps.tool = [&](const std::wstring& exe, const std::vector<std::wstring>& args,
                    int timeoutSeconds, const std::wstring& logPath) {
        return fake.run(exe, args, timeoutSeconds, logPath);
    };
    deps.measure = [&](const std::wstring& p, double* out) { return fake.measure(p, out); };
    deps.exists = [&](const std::wstring& p, long long* s) { return fake.exists(p, s); };
    deps.shareUp = [](const std::wstring&) { return true; };
    deps.cancelled = cancelled;
    deps.retryPauseMs = 0;   // no waiting between passes in a test
    return deps;
}

EncodeJob makeJob(long long id, const fs::path& dir, double start, double stop,
                  const std::wstring& episode) {
    EncodeJob j;
    j.chunkId = id;
    j.sourcePath = dir / L"source" / L"S01E29E30.mkv";
    j.outPath = dir / L"out" / (episode + L".mp4");
    j.episode = episode;
    j.which = 1;
    j.start = start;
    j.stop = stop;
    return j;
}

void testEncodeBatch() {
    BEGIN_TEST("the batch, end to end, against a stand-in encoder");
    const fs::path dir = scratch(L"mo_split_encode");
    // The fake encoder answers every measurement with this, so it is also the
    // length of every chunk the batch is asked to make.
    const double span = 622.583;

    FakeEncoder fake;
    fake.reportsSeconds = span;
    const EncodeDeps deps = fakeDeps(fake, [] { return false; });

    EncodeOptions opt;
    opt.handBrakePath = L"HandBrakeCLI.exe";
    opt.preset = L"BHP-720p";
    opt.passes = 3;

    // Two parts of one file: the encoder writes each one's tmp name, and the
    // batch publishes them under the planned names.
    const EncodeJob a = makeJob(1, dir, 32.0, 32.0 + span, L"Billy & Mandy.S01E29");
    const EncodeJob b = makeJob(2, dir, 654.583, 654.583 + span, L"Billy & Mandy.S01E30");
    const std::vector<EncodeJob> jobs{ a, b };
    const std::vector<ChunkResult> results = encodeBatch(jobs, opt, {}, deps,
                                                         dir / L"logs");
    CHECK(results.size() == 2u);
    CHECK(fake.calls >= 2);
    for (const auto& r : results) CHECK_W(r.status, L"done");
    CHECK_W(results[0].how, L"encoded");
    // The planned names exist and the tmp names do not: a planned name is only
    // ever reached by renaming a part that measured right.
    CHECK(fileExists(dir / L"out" / L"Billy & Mandy.S01E29.mp4"));
    CHECK(fileExists(dir / L"out" / L"Billy & Mandy.S01E30.mp4"));
    for (const auto& j : jobs) CHECK(!fileExists(partPathFor(j.outPath)));
    // Every range argument spelled its unit, and each chunk has a log of its own
    // named after the episode it came from.
    for (const auto& r : fake.ranges) CHECK(startsWith(r, L"seconds:"));
    CHECK(!results[0].logPath.empty());
    CHECK(iequals(dirNameOf(results[0].logPath), dir / L"logs"));
    CHECK(containsCi(baseNameOf(results[0].logPath), L"S01E29"));
    // The results come back in the order they were given, whatever the batch did
    // in between: the caller writes them back onto the chunk rows by id.
    CHECK(results[0].chunkId == 1);
    CHECK(results[1].chunkId == 2);

    // Running the same plan again costs nothing: the outputs are on disk, and the
    // encoder is not asked twice.
    const int callsBefore = fake.calls;
    const std::vector<ChunkResult> again = encodeBatch(jobs, opt, {}, deps,
                                                       dir / L"logs");
    CHECK(fake.calls == callsBefore);
    for (const auto& r : again) {
        CHECK_W(r.status, L"done");
        CHECK_W(r.how, L"existing");
        CHECK(noteHas(r.note, L"already on disk"));
    }

    // A flagged chunk is reported, not encoded, unless it is asked for.
    EncodeJob flagged = makeJob(3, dir, 0.0, span, L"Flagged.S01E01");
    flagged.flagged = true;
    const std::vector<ChunkResult> skipped = encodeBatch({ flagged }, opt, {}, deps,
                                                          dir / L"logs");
    CHECK(skipped.size() == 1u);
    CHECK_W(skipped[0].status, L"skipped");
    CHECK(noteHas(skipped[0].note, L"estimated"));
    CHECK(!fileExists(dir / L"out" / L"Flagged.S01E01.mp4"));
    EncodeOptions allow = opt;
    allow.encodeFlagged = true;
    const std::vector<ChunkResult> runIt = encodeBatch({ flagged }, allow, {}, deps,
                                                        dir / L"logs");
    CHECK_W(runIt[0].status, L"done");

    // A share that blinked costs one chunk on the first pass and nothing on the
    // second: the batch goes back over its failures.
    FakeEncoder flaky;
    flaky.reportsSeconds = span;
    flaky.failFirst = 1;
    const EncodeDeps flakyDeps = fakeDeps(flaky, [] { return false; });
    const EncodeJob retry = makeJob(4, dir, 0.0, span, L"Flaky.S01E02");
    const std::vector<ChunkResult> rescued = encodeBatch({ retry }, opt, {}, flakyDeps,
                                                          dir / L"logs");
    CHECK(rescued.size() == 1u);
    CHECK_W(rescued[0].status, L"done");
    CHECK(flaky.calls == 2);

    // Out of passes: the chunk is left failed, its row says why, and no output
    // appears that the encoder did not make.
    FakeEncoder out3;
    out3.reportsSeconds = span;
    out3.failFirst = 99;
    const EncodeDeps failDeps = fakeDeps(out3, [] { return false; });
    const EncodeJob doomed = makeJob(5, dir, 0.0, span, L"Doomed.S01E03");
    EncodeOptions onePass = opt;
    onePass.passes = 1;
    const std::vector<ChunkResult> stuck = encodeBatch({ doomed }, onePass, {}, failDeps,
                                                        dir / L"logs");
    CHECK_W(stuck[0].status, L"failed");
    CHECK(noteHas(stuck[0].note, L"code 1"));
    CHECK(!fileExists(dir / L"out" / L"Doomed.S01E03.mp4"));
    CHECK(out3.calls == 1);

    // Cancelled mid-batch: the chunks after the stop are not attempted at all,
    // and are reported as not reached rather than failed.
    FakeEncoder stopped;
    stopped.reportsSeconds = span;
    const EncodeDeps stopDeps = fakeDeps(stopped, [] { return true; });
    const std::vector<EncodeJob> two{
        makeJob(6, dir, 0.0, span, L"A.S01E04"),
        makeJob(7, dir, 0.0, span, L"B.S01E05"),
    };
    const std::vector<ChunkResult> halted = encodeBatch(two, opt, {}, stopDeps,
                                                         dir / L"logs");
    CHECK(halted.size() == 2u);
    CHECK(stopped.calls == 0);
    for (const auto& r : halted) {
        CHECK_W(r.status, L"cancelled");
        CHECK(noteHas(r.note, L"not reached"));
    }
}

// ---------------------------------------------------------------------------
// 9. One chunk: the tmp file, the measure, the rename
// ---------------------------------------------------------------------------
void testChunkParts() {
    BEGIN_TEST("the part file is measured, then published - or deleted");
    const fs::path dir = scratch(L"mo_split_chunk");
    const EncodeJob job = makeJob(1, dir, 32.0, 654.583, L"Billy & Mandy.S01E29");
    const double wanted = job.stop - job.start;
    const fs::path part = partPathFor(job.outPath);

    FakeEncoder fake;
    fake.reportsSeconds = wanted;
    const EncodeDeps deps = fakeDeps(fake, [] { return false; });
    EncodeOptions opt;
    opt.handBrakePath = L"HandBrakeCLI.exe";

    // Wrong length: nothing is published, and the bad tmp file is not left where
    // the next pass would mistake it for a partial output.
    fake.reportsSeconds = 1336.67;
    ChunkResult r = encodeChunk(job, opt, {}, deps, dir / L"logs");
    CHECK_W(r.status, L"failed");
    CHECK(!fileExists(job.outPath));
    CHECK(!fileExists(part));

    // Right length: published under the planned name, and the tmp name is gone.
    fake.reportsSeconds = wanted;
    r = encodeChunk(job, opt, {}, deps, dir / L"logs");
    CHECK_W(r.status, L"done");
    CHECK_W(r.how, L"encoded");
    CHECK(fileExists(job.outPath));
    CHECK(!fileExists(part));
    CHECK(r.measured > 0.0);

    // A part file a killed run left behind is finished rather than re-encoded, as
    // long as it really is that chunk - which for a file this program did not
    // write means big enough AND the right length.
    std::error_code ec;
    fs::remove(fs::path(job.outPath), ec);
    writeFile(part, 21ll * 1024 * 1024);
    const int callsBefore = fake.calls;
    r = encodeChunk(job, opt, {}, deps, dir / L"logs");
    CHECK_W(r.status, L"done");
    CHECK(fake.calls == callsBefore);           // the encoder was not run again
    CHECK(fileExists(job.outPath));
    CHECK(!fileExists(part));
    CHECK(noteHas(r.note, L"earlier run"));

    // A truncated part - the encoder killed halfway - is not that chunk. It is
    // deleted, and the chunk is encoded from scratch.
    fs::remove(fs::path(job.outPath), ec);
    writeFile(part, 21ll * 1024 * 1024);
    const int salvageCalls = fake.calls;
    FakeEncoder honest;
    honest.reportsSeconds = wanted;
    EncodeDeps two = fakeDeps(honest, [] { return false; });
    int measured = 0;
    two.measure = [&](const std::wstring& p, double* out) {
        if (!fileExists(p)) return false;
        // The part the dead run left measures short; what the encoder now writes
        // measures right.
        *out = measured++ == 0 ? 120.0 : wanted;
        return true;
    };
    const ChunkResult retryRun = encodeChunk(job, opt, {}, two, dir / L"logs");
    CHECK_W(retryRun.status, L"done");
    CHECK(fake.calls == salvageCalls);          // the other fake did this work
    CHECK(fileExists(job.outPath));

    // The output folder is made when it is missing.
    EncodeJob farJob = makeJob(2, dir, 0.0, wanted, L"Far.S01E06");
    farJob.outPath = dir / L"deep" / L"deeper" / L"out" / L"Far.S01E06.mp4";
    r = encodeChunk(farJob, opt, {}, deps, dir / L"logs");
    CHECK_W(r.status, L"done");
    CHECK(fileExists(farJob.outPath));

    // A share that will not answer is a row that says so, not a crash.
    FakeEncoder down;
    down.reportsSeconds = wanted;
    EncodeDeps deadShare = fakeDeps(down, [] { return false; });
    deadShare.shareUp = [](const std::wstring&) { return false; };
    EncodeJob gone = makeJob(3, dir, 0.0, wanted, L"Gone.S01E07");
    gone.outPath = L"\\\\not-there-for-sure\\share\\out\\Gone.S01E07.mp4";
    const ChunkResult unreachable = encodeChunk(gone, opt, {}, deadShare, dir / L"logs");
    CHECK_W(unreachable.status, L"failed");
    CHECK(noteHas(unreachable.note, L"output folder"));

    // A source the encoder cannot open because of its length is reported with the
    // length in the note - the one thing the user can do about it.
    EncodeJob deep = makeJob(4, dir, 0.0, wanted, L"Deep.S01E08");
    deep.sourcePath = longUncPath(400);
    EncodeDeps noMapping = fakeDeps(down, [] { return false; });
    noMapping.makeMap = [](const std::wstring&, const std::wstring&) { return false; };
    const ChunkResult toolLimit = encodeChunk(deep, opt, {}, noMapping, dir / L"logs");
    CHECK_W(toolLimit.status, L"failed");
    CHECK(noteHas(toolLimit.note, L"too long for the encoder"));
}

// ---------------------------------------------------------------------------
// 10. An encoder that is not there is one message, not one per chunk
// ---------------------------------------------------------------------------
void testMissingEncoder() {
    BEGIN_TEST("finding HandBrakeCLI in the folder that was named, or saying it is not there");
    const fs::path dir = scratch(L"mo_split_encoder_lookup");

    // The row asks for a folder, so a folder holding the tool is the whole answer:
    // that exact build is the encoder, even on a machine that also has a HandBrake
    // under Program Files - which is the case that used to go wrong.
    const fs::path exe = dir / L"HandBrakeCLI.exe";
    writeFile(exe, 1024);
    Config cfg;
    cfg.splitHandBrakeDir = dir.wstring();
    CHECK_W(encoderPath(cfg), exe.wstring());
    CHECK(checkEncoderFolder(dir.wstring()).usable());

    // A folder that exists and holds no tool: no encoder, and the short word that
    // says so, which is the word the Encoding dialog's badge shows.
    const fs::path bare = dir / L"somewhere else";
    writeFile(bare / L"readme.txt", 8);
    cfg.splitHandBrakeDir = bare.wstring();
    CHECK(encoderPath(cfg).empty());
    CHECK_W(checkEncoderFolder(bare.wstring()).badge, L"No HandBrakeCLI");

    // A folder that is not there, and a file where a folder was asked for: both
    // badged, and neither sends the job off to look for the next HandBrake it can
    // find - a batch encoded with a build nobody named is the failure this rule
    // exists to prevent.
    const std::wstring gone = (dir / L"HandBrake portable").wstring();
    CHECK_W(checkEncoderFolder(gone).badge, L"Missing");
    cfg.splitHandBrakeDir = gone;
    CHECK(encoderPath(cfg).empty());

    const fs::path file = dir / L"HandBrakeCLI-note.txt";
    writeFile(file, 8);
    CHECK_W(checkEncoderFolder(file.wstring()).badge, L"Not a folder");
    cfg.splitHandBrakeDir = file.wstring();
    CHECK(encoderPath(cfg).empty());

    // A trailing separator is the same folder, and so is a folder whose name has a
    // space in it.
    CHECK_W(checkEncoderFolder(dir.wstring() + L"\\").exe, exe.wstring());

    // Nothing named means search: PATH, then Program Files. Whatever this machine
    // has, it must be HandBrakeCLI or nothing - and an empty row is never badged,
    // because "search" is a legal thing to leave it as.
    const EncoderCheck search = checkEncoderFolder(L"");
    CHECK(search.usable());
    CHECK(search.badge.empty());
    const std::wstring found = encoderPath(Config{});
    if (!found.empty()) CHECK(iequals(baseNameOf(found), L"HandBrakeCLI.exe"));
}

} // namespace

void tests_split_encode() {
    testCommand();
    testNamesAndTolerances();
    testVerdict();
    testAlreadyDone();
    testLongPaths();
    testFlaggedChunks();
    testReportShape();
    testEncodeBatch();
    testChunkParts();
    testMissingEncoder();
}
