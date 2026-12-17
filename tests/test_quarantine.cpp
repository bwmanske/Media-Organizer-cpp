// tests/test_quarantine.cpp - the quarantine job's selection rules, probe
// classification, path exclusions and the share guard rail.
#include "harness.h"
#include "core/Logger.h"
#include "core/PlanActions.h"
#include "core/Quarantine.h"
#include "core/ReportColumns.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <vector>

using namespace mo;
namespace fs = std::filesystem;

namespace {

Config testConfig() {
    Config cfg;
    cfg.quarantineDir = L"H:\\Quarantine";
    cfg.tvDestinationRoot = L"H:\\TV";
    cfg.movieDestinationRoot = L"H:\\Movies";
    cfg.tmpWorkDir = L"H:\\Temp";
    return cfg;
}

// Only the language rule active: the other rules would pick up rows such as the
// no-probe one (correctly) and hide what this rule decided.
Config langOnlyCfg() {
    Config c = testConfig();
    c.quarantineUnusable = false;
    c.quarantineUnrecognized = false;
    c.quarantineUnparseable = false;
    c.quarantineLowConfidence = false;
    return c;
}

MediaFile row(long long id, const std::wstring& path, const std::wstring& st,
              const std::wstring& qreason = L"", const std::wstring& rreason = L"",
              long long height = 1080, long long bitrate = 5000000,
              double duration = 1200.0, const std::wstring& audio = L"",
              const std::wstring& subs = L"") {
    MediaFile m;
    m.id = id;
    m.filePath = path;
    m.fileSize = 1000000;
    m.mediaType = L"TV";
    m.parsedTitle = L"Show";
    m.parseSource = L"RULE";
    m.videoHeight = height;
    m.bitrate = bitrate;
    m.duration = duration;
    m.status = st;
    m.quarantineReason = qreason;
    m.reviewReason = rreason;
    m.audioLangs = audio;
    m.subLangs = subs;
    return m;
}

ProbeResult probeFail(const std::wstring& error) {
    ProbeResult p;
    p.ok = false;
    p.error = error;
    return p;
}

std::wstring categoryOf(const std::vector<QuarantineCandidate>& v, const std::wstring& path) {
    for (const auto& c : v)
        if (c.filePath == path) return c.category;
    return L"<not selected>";
}

std::wstring reasonOf(const std::vector<QuarantineCandidate>& v, const std::wstring& path) {
    for (const auto& c : v)
        if (c.filePath == path) return c.quarantineReason;
    return L"<not selected>";
}

// --- unusable: probe failures ------------------------------------------------

static void t_unusable() {
    BEGIN_TEST("quarantine: unusable rows");
    const Config cfg = testConfig();

    std::vector<MediaFile> rows = {
        row(1, L"H:\\Video\\corrupt.mkv", status::SCANNED, L"File Corrupt"),
        row(2, L"H:\\Video\\probe-error.mkv", status::SCANNED, L"ffprobe error"),
        row(3, L"H:\\Video\\no-data.mkv", status::SCANNED, L"", L"", 0, 0, 0.0),
        row(4, L"H:\\Video\\fine.mkv", status::PARSED),
    };
    const auto sel = selectQuarantineCandidates(rows, cfg);
    CHECK(sel.size() == 3);
    CHECK_W(categoryOf(sel, L"H:\\Video\\corrupt.mkv"), kQuarantineCatProbeFailed);
    CHECK_W(reasonOf(sel, L"H:\\Video\\corrupt.mkv"), L"File Corrupt");
    CHECK_W(reasonOf(sel, L"H:\\Video\\probe-error.mkv"), L"ffprobe error");
    // A row with no probe data at all falls back to the generic reason.
    CHECK_W(categoryOf(sel, L"H:\\Video\\no-data.mkv"), kQuarantineCatProbeFailed);
    CHECK_W(reasonOf(sel, L"H:\\Video\\no-data.mkv"), L"File Corrupt");
    CHECK_W(categoryOf(sel, L"H:\\Video\\fine.mkv"), L"<not selected>");
    // Verification is on by default.
    for (const auto& c : sel) CHECK(c.verify);

    Config off = testConfig();
    off.quarantineUnusable = false;
    CHECK(selectQuarantineCandidates(rows, off).empty());

    Config noVerify = testConfig();
    noVerify.verifyProbeBeforeQuarantine = false;
    for (const auto& c : selectQuarantineCandidates(rows, noVerify))
        CHECK(!c.verify);
}

// --- unusable: unrecognized containers --------------------------------------

static void t_unrecognized() {
    BEGIN_TEST("quarantine: unrecognized containers");
    std::vector<MediaFile> rows = {
        row(1, L"H:\\Video\\movie.vob", status::SCANNED, L"Not a recognized file format"),
    };
    // Off by default: ffprobe often reads these, and the library may hold
    // thousands of them.
    CHECK(selectQuarantineCandidates(rows, testConfig()).empty());

    Config cfg = testConfig();
    cfg.quarantineUnrecognized = true;
    const auto sel = selectQuarantineCandidates(rows, cfg);
    CHECK(sel.size() == 1);
    CHECK_W(categoryOf(sel, L"H:\\Video\\movie.vob"), kQuarantineCatUnrecognized);
    CHECK_W(reasonOf(sel, L"H:\\Video\\movie.vob"), L"Not a recognized file format");
    CHECK(sel[0].verify);

    Config trust = testConfig();
    trust.quarantineUnrecognized = true;
    trust.verifyProbeBeforeQuarantine = false;
    const auto t = selectQuarantineCandidates(rows, trust);
    CHECK(t.size() == 1 && !t[0].verify);
}

// --- ambiguous: review reasons ----------------------------------------------

static void t_ambiguous() {
    BEGIN_TEST("quarantine: ambiguous names");
    std::vector<MediaFile> rows = {
        row(1, L"H:\\Video\\a.mkv", status::NEEDS_REVIEW, L"", L"Unparseable filename"),
        row(2, L"H:\\Video\\b.mkv", status::NEEDS_REVIEW, L"", L"Low-confidence parse"),
        row(3, L"H:\\Video\\c.mkv", status::NEEDS_REVIEW, L"", L"No metadata match"),
        row(4, L"H:\\Video\\d.mkv", status::NEEDS_REVIEW, L"", L"Ambiguous metadata match"),
    };
    const auto sel = selectQuarantineCandidates(rows, testConfig());
    CHECK(sel.size() == 2);                    // only the two name problems
    CHECK_W(categoryOf(sel, L"H:\\Video\\a.mkv"), kQuarantineCatUnparseable);
    CHECK_W(categoryOf(sel, L"H:\\Video\\b.mkv"), kQuarantineCatLowConfidence);
    CHECK_W(reasonOf(sel, L"H:\\Video\\a.mkv"), L"Unresolved");
    CHECK_W(categoryOf(sel, L"H:\\Video\\c.mkv"), L"<not selected>");
    CHECK_W(categoryOf(sel, L"H:\\Video\\d.mkv"), L"<not selected>");
    for (const auto& c : sel) CHECK(!c.verify);   // never a probe question

    Config noNames = testConfig();
    noNames.quarantineUnparseable = false;
    CHECK(selectQuarantineCandidates(rows, noNames).size() == 1);

    Config noLow = testConfig();
    noLow.quarantineLowConfidence = false;
    CHECK(selectQuarantineCandidates(rows, noLow).size() == 1);

    Config all = testConfig();
    all.quarantineUnparseable = false;
    all.quarantineLowConfidence = false;
    CHECK(selectQuarantineCandidates(rows, all).empty());
}

// --- exclusions --------------------------------------------------------------

static void t_exclusions() {
    BEGIN_TEST("quarantine: finished rows and managed trees");
    Config cfg = testConfig();
    std::vector<MediaFile> rows = {
        row(1, L"H:\\Quarantine\\TV\\File Corrupt\\x.mkv", status::SCANNED, L"File Corrupt"),
        row(2, L"H:\\TV\\Show (2001) S01 E04\\y.mkv", status::SCANNED, L"File Corrupt"),
        row(3, L"H:\\Movies\\Movie (1999)\\z.mkv", status::SCANNED, L"File Corrupt"),
        row(4, L"H:\\Temp\\staged.mkv", status::SCANNED, L"File Corrupt"),
        row(5, L"H:\\Video\\moved.mkv", status::MOVED, L"File Corrupt"),
        row(6, L"H:\\Video\\quarantined.mkv", status::QUARANTINED, L"File Corrupt"),
        row(7, L"H:\\Video\\resolved.mkv", status::RESOLVED, L"", L"Unparseable filename"),
        row(8, L"H:\\Video\\plain.mkv", status::SCANNED, L"File Corrupt"),
    };
    const auto sel = selectQuarantineCandidates(rows, cfg);
    CHECK(sel.size() == 1);
    CHECK_W(sel[0].filePath, L"H:\\Video\\plain.mkv");

    // Case and separator insensitive, and an extended-length path still matches.
    CHECK(pathUnderAny(L"h:\\quarantine\\TV\\a.mkv", { cfg.quarantineDir }));
    CHECK(pathUnderAny(L"H:/Quarantine/TV/a.mkv", { cfg.quarantineDir }));
    CHECK(pathUnderAny(L"\\\\?\\H:\\Quarantine\\a.mkv", { cfg.quarantineDir }));
    CHECK(pathUnderAny(L"H:\\Quarantine", { cfg.quarantineDir }));
    CHECK(!pathUnderAny(L"H:\\QuarantineX\\a.mkv", { cfg.quarantineDir }));
    CHECK(!pathUnderAny(L"H:\\Video\\a.mkv", { cfg.quarantineDir, cfg.tvDestinationRoot }));
    CHECK(!pathUnderAny(L"H:\\Video\\a.mkv", { L"" }));
}

// --- one row, one category ---------------------------------------------------

static void t_precedence_and_order() {
    BEGIN_TEST("quarantine: precedence and stable order");
    const Config cfg = testConfig();
    // Corrupt *and* unparseable: the unusable rule wins (the file itself is the
    // problem, so the review reason is irrelevant).
    std::vector<MediaFile> rows = {
        row(1, L"H:\\Video\\z.mkv", status::NEEDS_REVIEW, L"File Corrupt", L"Unparseable filename"),
        row(2, L"H:\\Video\\m.mkv", status::NEEDS_REVIEW, L"", L"Low-confidence parse"),
        row(3, L"H:\\Video\\a.mkv", status::NEEDS_REVIEW, L"", L"Unparseable filename"),
    };
    const auto sel = selectQuarantineCandidates(rows, cfg);
    CHECK(sel.size() == 3);
    CHECK_W(categoryOf(sel, L"H:\\Video\\z.mkv"), kQuarantineCatProbeFailed);
    CHECK_W(sel[0].filePath, L"H:\\Video\\a.mkv");   // sorted by path
    CHECK_W(sel[1].filePath, L"H:\\Video\\m.mkv");
    CHECK_W(sel[2].filePath, L"H:\\Video\\z.mkv");
    for (size_t i = 1; i < sel.size(); ++i) CHECK(sel[i - 1].id != sel[i].id);
}

// --- probe verdicts ----------------------------------------------------------

static void t_probe_verdicts() {
    BEGIN_TEST("quarantine: probe failure classification");
    ProbeResult ok;
    ok.ok = true;
    CHECK(classifyProbeFailure(ok) == ProbeVerdict::Usable);
    // A tool that could not run says nothing about the file: the whole job stops.
    CHECK(classifyProbeFailure(probeFail(L"ffprobe not found on PATH")) == ProbeVerdict::ToolUnavailable);
    CHECK(classifyProbeFailure(probeFail(L"CreatePipe failed")) == ProbeVerdict::ToolUnavailable);
    CHECK(classifyProbeFailure(probeFail(L"ffprobe launch failed (error 2)")) == ProbeVerdict::ToolUnavailable);
    // A probe that ran out of time is a property of the one file - a read that
    // never returns - not of the tool. It used to be classed with the failures
    // above, which let a single unreadable file abandon an entire quarantine run
    // (and the same file stopped it at the same candidate every time, because
    // candidates are sorted by path). Now: leave that file alone, carry on.
    CHECK(classifyProbeFailure(probeFail(L"ffprobe timed out after 180s")) == ProbeVerdict::Unverified);
    CHECK(classifyProbeFailure(probeFail(L"ffprobe timed out after 20s")) == ProbeVerdict::Unverified);
    // What the program writes now carries how the allowance was built, which is
    // still a read that ran out of time.
    CHECK(classifyProbeFailure(probeFail(
              L"ffprobe timed out after 2164s (50 GB read at 30 MB/s on a share, +25%)"))
              == ProbeVerdict::Unverified);
    // The same when ffprobe exited but its output could not be read off the pipe.
    CHECK(classifyProbeFailure(probeFail(L"ffprobe produced no readable output (pipe read stalled)"))
              == ProbeVerdict::Unverified);
    // A file the demuxer rejected is a file problem.
    CHECK(classifyProbeFailure(probeFail(L"EBML header parsing failed")) == ProbeVerdict::Unusable);
    CHECK(classifyProbeFailure(probeFail(L"Invalid data found when processing input")) == ProbeVerdict::Unusable);
    CHECK(classifyProbeFailure(probeFail(L"no video stream or zero duration (file corrupt?)")) == ProbeVerdict::Unusable);
    CHECK(classifyProbeFailure(probeFail(L"ffprobe produced no parseable output (corrupt file?)"))
              == ProbeVerdict::Unusable);
}

// --- language tags -----------------------------------------------------------

static void t_language_tags() {
    BEGIN_TEST("quarantine: language tag normalization");
    // The same language reaches us in three spellings: the ISO 639-2/T code
    // ffprobe reports, the older /B code Matroska carries, and a two-letter
    // code someone writes into preferred_languages.
    CHECK_W(normalizeLanguage(L"eng"), L"eng");
    CHECK_W(normalizeLanguage(L"ENG"), L"eng");
    CHECK_W(normalizeLanguage(L" en "), L"eng");
    CHECK_W(normalizeLanguage(L"en-US"), L"eng");
    CHECK_W(normalizeLanguage(L"zh_CN"), L"zho");
    CHECK_W(normalizeLanguage(L"english"), L"eng");
    CHECK_W(normalizeLanguage(L"fre"), L"fra");
    CHECK_W(normalizeLanguage(L"fra"), L"fra");
    CHECK_W(normalizeLanguage(L"GER"), L"deu");
    CHECK_W(normalizeLanguage(L"chi"), L"zho");
    CHECK_W(normalizeLanguage(L"dut"), L"nld");
    CHECK_W(normalizeLanguage(L"rum"), L"ron");
    CHECK_W(normalizeLanguage(L"und"), L"und");   // not an alias: stays itself
    CHECK_W(normalizeLanguage(L""), L"");

    // A stored column, deduplicated and sorted; blanks dropped, 'und' kept so
    // the caller can see that a stream exists but says nothing.
    const std::vector<std::wstring> jpnEng = parseLanguageList(L"jpn,eng,,eng");
    CHECK(jpnEng.size() == 2);
    CHECK_W(jpnEng[0], L"eng");
    CHECK_W(jpnEng[1], L"jpn");
    const std::vector<std::wstring> alias = parseLanguageList(L"fre, ger, chi");
    CHECK(alias.size() == 3);
    CHECK_W(alias[0], L"deu");
    CHECK_W(alias[1], L"fra");
    CHECK_W(alias[2], L"zho");
    CHECK(parseLanguageList(L"").empty());
    const std::vector<std::wstring> und = parseLanguageList(L"und");
    CHECK(und.size() == 1);
    CHECK_W(und[0], L"und");
    CHECK(isUnknownLanguage(L"und"));
    CHECK(isUnknownLanguage(L"mis"));
    CHECK(isUnknownLanguage(L"zxx"));
    CHECK(!isUnknownLanguage(L"eng"));
}

// --- the language rule -------------------------------------------------------

static void t_language_rule() {
    BEGIN_TEST("quarantine: audio language rule");
    const Config cfg = testConfig();
    CHECK(!cfg.quarantineWrongAudioLanguage);   // off by default: it is a taste call

    // The classifier itself answers for every row, switch or not.
    CHECK(classifyLanguages(row(1, L"H:\\a.mkv", status::PARSED, L"", L"", 1080, 5000000,
                               1200.0, L"jpn,eng"), cfg) == LanguageVerdict::Usable);
    CHECK(classifyLanguages(row(1, L"H:\\a.mkv", status::PARSED, L"", L"", 1080, 5000000,
                               1200.0, L"jpn", L"eng"), cfg) == LanguageVerdict::Usable);
    CHECK(classifyLanguages(row(1, L"H:\\a.mkv", status::PARSED, L"", L"", 1080, 5000000,
                               1200.0, L"jpn", L"spa,chi"), cfg) == LanguageVerdict::Unusable);

    std::vector<MediaFile> rows = {
        row(1, L"H:\\Video\\dub.mkv", status::PARSED, L"", L"", 1080, 5000000, 1200.0,
            L"jpn,eng"),                       // English dub track present: fine
        row(2, L"H:\\Video\\foreign.mkv", status::PARSED, L"", L"", 1080, 5000000, 1200.0,
            L"fra", L"eng,spa"),               // no English audio, English subs: fine
        row(3, L"H:\\Video\\subtitled.mkv", status::PARSED, L"", L"", 1080, 5000000, 1200.0,
            L"jpn", L"spa,chi"),               // neither: this is the one
        row(4, L"H:\\Video\\no-subs.mkv", status::PARSED, L"", L"", 1080, 5000000, 1200.0,
            L"kor"),                           // no subtitle streams at all
        row(5, L"H:\\Video\\untagged.mkv", status::PARSED, L"", L"", 1080, 5000000, 1200.0,
            L"und"),                           // muxer wrote no language
        row(6, L"H:\\Video\\no-probe.mkv", status::PARSED, L"", L"", 0, 0, 0.0,
            L"jpn"),                           // empty columns: the probe never ran
        row(7, L"H:\\Video\\alias.mkv", status::PARSED, L"", L"", 1080, 5000000, 1200.0,
            L"fre,ger", L"spa"),               // /B aliases: still no English
    };

    // Only the language rule under test: the other rules would pick up the
    // no-probe row (correctly) and hide what this rule decided.
    auto langCfg = langOnlyCfg;
    Config off = langCfg();
    CHECK(selectQuarantineCandidates(rows, off).empty());   // the rule is off

    Config on = langCfg();
    on.quarantineWrongAudioLanguage = true;
    const auto sel = selectQuarantineCandidates(rows, on);
    CHECK(sel.size() == 3);
    CHECK_W(categoryOf(sel, L"H:\\Video\\subtitled.mkv"), kQuarantineCatLanguage);
    CHECK_W(reasonOf(sel, L"H:\\Video\\subtitled.mkv"), kQuarantineReasonLanguage);
    CHECK_W(categoryOf(sel, L"H:\\Video\\no-subs.mkv"), kQuarantineCatLanguage);
    CHECK_W(categoryOf(sel, L"H:\\Video\\alias.mkv"), kQuarantineCatLanguage);
    CHECK_W(categoryOf(sel, L"H:\\Video\\dub.mkv"), L"<not selected>");
    CHECK_W(categoryOf(sel, L"H:\\Video\\foreign.mkv"), L"<not selected>");
    CHECK_W(categoryOf(sel, L"H:\\Video\\untagged.mkv"), L"<not selected>");
    CHECK_W(categoryOf(sel, L"H:\\Video\\no-probe.mkv"), L"<not selected>");
    for (const auto& c : sel) CHECK(!c.verify);   // never a probe question

    // A trimmed quarantine_reasons list still moves the file, under Unresolved.
    Config trimmed = langCfg();
    trimmed.quarantineWrongAudioLanguage = true;
    trimmed.quarantineReasons = { L"Unresolved", L"File Corrupt" };
    const auto t = selectQuarantineCandidates({ rows[2] }, trimmed);
    CHECK(t.size() == 1);
    CHECK_W(t[0].quarantineReason, L"Unresolved");

    // preferred_languages is the anchor: 'en' in the list reaches the 'eng' tag,
    // and a language added to the list stops being a reason to move.
    Config french = langCfg();
    french.quarantineWrongAudioLanguage = true;
    french.preferredLanguages = { L"fr" };
    CHECK(classifyLanguages(rows[6], french) == LanguageVerdict::Usable); // fre == fr
    CHECK(classifyLanguages(rows[2], french) == LanguageVerdict::Unusable);
    Config none = langCfg();
    none.quarantineWrongAudioLanguage = true;
    none.preferredLanguages.clear();
    CHECK(selectQuarantineCandidates(rows, none).empty());   // nothing to match

    // Subtitles stop rescuing the file when the switch says so.
    Config audioOnly = langCfg();
    audioOnly.quarantineWrongAudioLanguage = true;
    audioOnly.languageAcceptPreferredSubs = false;
    const auto strict = selectQuarantineCandidates(rows, audioOnly);
    CHECK(strict.size() == 4);
    CHECK_W(categoryOf(strict, L"H:\\Video\\foreign.mkv"), kQuarantineCatLanguage);

    // Rows with no audio language tag: off they are left alone, on they count.
    Config unknownAudio = langCfg();
    unknownAudio.quarantineWrongAudioLanguage = true;
    unknownAudio.languageFlagUnknownAudio = true;
    const auto ua = selectQuarantineCandidates(rows, unknownAudio);
    CHECK(ua.size() == 4);
    CHECK_W(categoryOf(ua, L"H:\\Video\\untagged.mkv"), kQuarantineCatLanguage);
    CHECK_W(categoryOf(ua, L"H:\\Video\\no-probe.mkv"), L"<not selected>");

    // Subtitle tags missing: leave the row alone instead of guessing.
    Config unknownSubs = langCfg();
    unknownSubs.quarantineWrongAudioLanguage = true;
    unknownSubs.languageUnknownSubsAreMissing = false;
    const auto us = selectQuarantineCandidates(rows, unknownSubs);
    CHECK(us.size() == 2);
    CHECK_W(categoryOf(us, L"H:\\Video\\no-subs.mkv"), L"<not selected>");
    CHECK_W(categoryOf(us, L"H:\\Video\\subtitled.mkv"), kQuarantineCatLanguage);

    // Aliases off: the /B spelling is no longer folded into the code the config
    // uses, so "fre,ger" cannot match a preferred list that says "deu".
    Config noAlias = langCfg();
    noAlias.quarantineWrongAudioLanguage = true;
    noAlias.preferredLanguages = { L"deu", L"eng" };
    CHECK(classifyLanguages(rows[6], noAlias) == LanguageVerdict::Usable);
    noAlias.languageMatchAliasTags = false;
    CHECK(classifyLanguages(rows[6], noAlias) == LanguageVerdict::Unusable);

    // Precedence: a row with both a name problem and the language problem keeps
    // the name problem, because that is the one that blocks filing it.
    Config both = testConfig();
    both.quarantineWrongAudioLanguage = true;
    std::vector<MediaFile> mixed = {
        row(1, L"H:\\Video\\both.mkv", status::NEEDS_REVIEW, L"", L"Unparseable filename",
            1080, 5000000, 1200.0, L"jpn", L"spa"),
    };
    const auto m = selectQuarantineCandidates(mixed, both);
    CHECK(m.size() == 1);
    CHECK_W(m[0].category, kQuarantineCatUnparseable);
    CHECK_W(m[0].quarantineReason, L"Unresolved");
}

// --- the no-dialogue exception -----------------------------------------------
// A file with nothing to say is never in the wrong language: silent-era
// releases, audio tagged zxx, and titles the user lists as dialogue-free.

static void t_language_no_dialogue() {
    BEGIN_TEST("quarantine: no-dialogue exception");
    CHECK(testConfig().languageExemptNoDialogue);        // on by default
    CHECK(testConfig().languageSilentYearBefore == 1931);
    CHECK(testConfig().languageNoDialogueTitles.empty());

    auto foreignRow = [](long long id, const std::wstring& name) {
        // Not under the destination roots: the job skips those whatever the
        // language says, and the rows would never reach the classifier.
        MediaFile m = row(id, L"H:\\Video\\" + name + L".mkv", status::PARSED, L"", L"",
                          1080, 5000000, 1200.0, L"fra", L"deu");
        m.parsedTitle = name;
        return m;
    };

    // Silent era: a known year below the cutoff exempts the row, the same row
    // with no year does not. officialYear counts when the name had no year.
    MediaFile silent = foreignRow(1, L"City Lights");
    silent.year = 1928;
    CHECK(classifyLanguages(silent, [] {
        Config c = testConfig();
        c.quarantineWrongAudioLanguage = true;
        return c; }()) == LanguageVerdict::Usable);
    Config on = testConfig();
    on.quarantineWrongAudioLanguage = true;
    MediaFile undated = foreignRow(2, L"Breathless");
    CHECK(classifyLanguages(undated, on) == LanguageVerdict::Unusable);
    MediaFile official = foreignRow(3, L"Unnamed Film");
    official.officialYear = 1928;
    CHECK(classifyLanguages(official, on) == LanguageVerdict::Usable);
    MediaFile boundary = foreignRow(4, L"A Star Is Born");
    boundary.year = 1931;                    // the cutoff is exclusive
    CHECK(classifyLanguages(boundary, on) == LanguageVerdict::Unusable);
    on.languageSilentYearBefore = 1950;
    CHECK(classifyLanguages(boundary, on) == LanguageVerdict::Usable);
    on.languageSilentYearBefore = 0;         // 0 turns the test off
    CHECK(classifyLanguages(silent, on) == LanguageVerdict::Unusable);

    // The switch itself: off, the silent row moves like any foreign-audio file.
    Config noExempt = testConfig();
    noExempt.quarantineWrongAudioLanguage = true;
    noExempt.languageExemptNoDialogue = false;
    CHECK(classifyLanguages(silent, noExempt) == LanguageVerdict::Unusable);

    // zxx is the file saying "no linguistic content": a stated fact, and the
    // stronger signal even when unknown audio is being flagged.
    Config flagUnknown = testConfig();
    flagUnknown.quarantineWrongAudioLanguage = true;
    flagUnknown.languageFlagUnknownAudio = true;
    MediaFile zxx = row(5, L"H:\\Movies\\Score.mkv", status::PARSED, L"", L"",
                        1080, 5000000, 1200.0, L"zxx");
    CHECK(classifyLanguages(zxx, flagUnknown) == LanguageVerdict::Usable);
    CHECK(classifyLanguages(zxx, [flagUnknown] {
        Config c = flagUnknown;
        c.languageExemptNoDialogue = false;
        return c; }()) == LanguageVerdict::Unusable);

    // The user's list: substring, case-insensitive, over the parsed title, the
    // official title and the file name; '*' works as a wildcard.
    Config listed = testConfig();
    listed.quarantineWrongAudioLanguage = true;
    listed.languageNoDialogueTitles = { L"Red Turtle", L"koyaanisq*" };
    MediaFile turtle = foreignRow(6, L"The Red Turtle");
    CHECK(classifyLanguages(turtle, listed) == LanguageVerdict::Usable);
    CHECK(titleMatchesAny(L"The Red Turtle", { L"red turtle" }));
    CHECK(titleMatchesAny(L"The Red Turtle", { L"turtle" }));
    CHECK(titleMatchesAny(L"red.turtle.2016.1080p", { L"red turtle" })); // dots
    CHECK(titleMatchesAny(L"The Red Turtle", { L"the-red-turtle" }));    // dashes
    CHECK(titleMatchesAny(L"Koyaanisqatsi (1982)", { L"koyaanisq*" }));
    CHECK(titleMatchesAny(L"A Koyaanisqatsi Story", { L"*koyaanisq*" }));
    CHECK(!titleMatchesAny(L"Koyaanisqatsi", { L"*koyaanisq" }));
    CHECK(!titleMatchesAny(L"Turtle Power", { L"red turtle" }));
    CHECK(!titleMatchesAny(L"Anything", {}));
    CHECK(!titleMatchesAny(L"", { L"red turtle" }));
    CHECK(!titleMatchesAny(L"Anything", { L"  " }));
    MediaFile byOfficial = foreignRow(7, L"Something Else");
    byOfficial.officialName = L"The Red Turtle";
    CHECK(classifyLanguages(byOfficial, listed) == LanguageVerdict::Usable);
    MediaFile byName = foreignRow(8, L"red.turtle.2016.1080p");
    byName.parsedTitle = L"";
    CHECK(classifyLanguages(byName, listed) == LanguageVerdict::Usable);
    CHECK(!noDialogueException(turtle, parseLanguageList(L"fra"), [listed] {
        Config c = listed;
        c.languageNoDialogueTitles.clear();
        return c; }()));

    // End to end: the silent and listed rows stay, the foreign one is planned.
    std::vector<MediaFile> rows = { silent, turtle, undated };
    Config job = langOnlyCfg();
    job.quarantineWrongAudioLanguage = true;
    job.languageNoDialogueTitles = { L"red turtle" };
    const auto sel = selectQuarantineCandidates(rows, job);
    CHECK(sel.size() == 1);
    if (sel.size() == 1) CHECK_W(sel[0].filePath, L"H:\\Video\\Breathless.mkv");
    CHECK_W(categoryOf(sel, L"H:\\Video\\City Lights.mkv"), L"<not selected>");
    CHECK_W(categoryOf(sel, L"H:\\Video\\The Red Turtle.mkv"), L"<not selected>");
}

// --- the share guard rail ----------------------------------------------------

static void t_share_cap() {
    BEGIN_TEST("quarantine: share cap");
    CHECK(!shareCapExceeded(25, 100, 25));    // exactly at the cap is allowed
    CHECK(shareCapExceeded(26, 100, 25));
    CHECK(!shareCapExceeded(9477, 9478, 100));
    CHECK(!shareCapExceeded(9478, 9478, 0));  // 0 disables the cap
    CHECK(!shareCapExceeded(1, 100, -1));
    CHECK(!shareCapExceeded(1, 0, 25));       // nothing to compare against
    CHECK(shareCapExceeded(1, 1, 25));        // one file in a one-file library
    CHECK(!shareCapExceeded(3, 9478, 25));    // the real library: 3 of 9,478
    CHECK(shareCapExceeded(2370, 9478, 25));  // 25.005%
}

// --- the job, end to end on a scratch tree ----------------------------------

// Inserts one inventory row for a file that exists on disk.
long long addRow(Database& db, const fs::path& file, const std::wstring& st,
                 const std::wstring& qreason = L"", long long height = 1080,
                 double duration = 1200.0, const std::wstring& audio = L"",
                 const std::wstring& subs = L"") {
    ScanRecord rec;
    rec.driveRoot = file.parent_path().wstring();
    rec.filePath = file.wstring();
    std::error_code ec;
    rec.fileSize = static_cast<long long>(fs::file_size(file, ec));
    rec.mediaType = L"TV";
    rec.parsedTitle = L"Show";
    rec.videoHeight = height;
    rec.bitrate = height ? 5000000 : 0;
    rec.duration = duration;
    rec.audioLangs = audio;
    rec.subLangs = subs;
    rec.parseSource = L"RULE";
    rec.status = st;
    rec.quarantineReason = qreason;
    const long long id = db.upsertScannedFile(rec);
    db.updateFile(id, { { "review_reason", SqlValue::of(
        st == status::NEEDS_REVIEW ? std::wstring(kQuarantineCatUnparseable) : std::wstring()) } });
    return id;
}

fs::path makeFile(const fs::path& path, const std::string& bytes) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << bytes;
    return path;
}

Config scratchConfig(const fs::path& root) {
    Config cfg;
    cfg.quarantineDir = (root / L"Quarantine").wstring();
    cfg.tvDestinationRoot = (root / L"TV").wstring();
    cfg.movieDestinationRoot = (root / L"Movies").wstring();
    cfg.tmpWorkDir = (root / L"Temp").wstring();
    cfg.dataDir = (root / L"data").wstring();
    cfg.reportsDir = (root / L"data" / L"reports").wstring();
    cfg.logDirectory = (root / L"data" / L"logs").wstring();
    fs::create_directories(cfg.reportsDir);
    fs::create_directories(cfg.logDirectory);
    return cfg;
}

// One scratch tree per end-to-end case, removed again at the end of the case.
// The name has to be unique per *run*, not just per second: `nowReportStamp()`
// only has second resolution, so `mo_tests.exe` followed immediately by
// `ctest` would otherwise share a tree - and the leftover files then look
// like collisions ("no name 1 (1).mkv"). Deleting also has to happen after the
// database and the log file are closed, or remove_all fails on Windows and
// leaves the tree behind for the next run.
struct Scratch {
    fs::path root;
    Config cfg;
    Database db;
    std::unique_ptr<Logger> log;

    explicit Scratch(const wchar_t* tag) {
        static int seq = 0;
        std::wstring name = std::wstring(tag) + L"_" + nowReportStamp() + L"_" +
                            std::to_wstring(GetCurrentProcessId()) + L"_" +
                            std::to_wstring(++seq);
        root = fs::temp_directory_path() / name;
        cfg = scratchConfig(root);
    }
    ~Scratch() {
        db.close();
        log.reset();
        std::error_code ec;
        fs::remove_all(root, ec);
    }
    // Opens the case's database and log; keeps them alive for the job call.
    void open(const Config& c) {
        CHECK(db.open((root / L"data" / L"inv.db").wstring()));
        CHECK(db.initSchema());
        log = std::make_unique<Logger>(c.logDirectory, L"test_quarantine", false);
    }
};

static void t_job_ambiguous_moves() {
    BEGIN_TEST("quarantine: ambiguous rows move in apply mode");
    Scratch s(L"mo_q1");
    const Config& cfg = s.cfg;
    const fs::path qroot(cfg.quarantineDir);
    s.open(cfg);

    const fs::path bad1 = makeFile(s.root / L"Video" / L"no name 1.mkv", "x");
    const fs::path bad2 = makeFile(s.root / L"Video" / L"no name 2.mkv", "x");
    addRow(s.db, bad1, status::NEEDS_REVIEW);
    addRow(s.db, bad2, status::NEEDS_REVIEW);
    for (int i = 0; i < 8; ++i)
        addRow(s.db, makeFile(s.root / L"Video" / (L"show s01e0" + std::to_wstring(i) + L".mkv"), "x"),
               status::PARSED);

    JobContext ctx;
    ctx.cfg = cfg;
    ctx.db = &s.db;
    ctx.log = s.log.get();
    ctx.cfg.verifyProbeBeforeQuarantine = false;   // the ambiguous rule never probes
    ctx.mode = runmode::DRY_RUN;

    const JobOutcome dry = jobQuarantine(ctx);
    CHECK(dry.ok);
    CHECK(fs::exists(bad1) && fs::exists(bad2));   // dry run moves nothing
    CHECK(ctx.plan.rows.size() == 2);
    CHECK(!fs::exists(qroot / L"TV" / L"Unresolved"));

    ctx.plan = PlanTable{};
    ctx.mode = runmode::APPLY;
    const JobOutcome applied = jobQuarantine(ctx);
    CHECK(applied.ok);
    // 0.8: an apply run only records the proposal. Nothing has moved yet.
    CHECK(fs::exists(bad1) && fs::exists(bad2));
    CHECK(s.db.planActionCount(planstatus::PENDING) == 2);
    // Releasing the plan is what changes the files.
    CHECK(applyStagedPlan(ctx, L"").ok);
    CHECK(!fs::exists(bad1) && !fs::exists(bad2));
    CHECK(fs::exists(qroot / L"TV\\Unresolved" / L"no name 1.mkv"));
    CHECK(fs::exists(qroot / L"TV\\Unresolved" / L"no name 2.mkv"));
    MediaFile m;
    CHECK(s.db.getFileById(1, m));
    CHECK_W(m.status, status::QUARANTINED);
    CHECK_W(m.quarantineReason, L"Unresolved");
    CHECK(m.reviewReason.empty());
    CHECK_W(m.filePath, (qroot / L"TV\\Unresolved" / L"no name 1.mkv").wstring());
}

static void t_job_share_cap_blocks_apply() {
    BEGIN_TEST("quarantine: the share cap blocks an oversized apply run");
    Scratch s(L"mo_q2");
    Config cfg = s.cfg;
    cfg.quarantineMaxSharePercent = 25;
    s.open(cfg);

    std::vector<fs::path> amb;
    for (int i = 0; i < 3; ++i)
        amb.push_back(makeFile(s.root / L"Video" / (L"odd" + std::to_wstring(i) + L".mkv"), "x"));
    for (auto& p : amb) addRow(s.db, p, status::NEEDS_REVIEW);
    for (int i = 0; i < 3; ++i)
        addRow(s.db, makeFile(s.root / L"Video" / (L"ok" + std::to_wstring(i) + L".mkv"), "x"),
               status::PARSED);

    JobContext ctx;
    ctx.cfg = cfg;
    ctx.db = &s.db;
    ctx.log = s.log.get();
    ctx.cfg.verifyProbeBeforeQuarantine = false;
    ctx.mode = runmode::APPLY;

    const JobOutcome out = jobQuarantine(ctx);
    CHECK(!out.ok);                                  // 3 of 6 rows is 50% > 25%
    for (const auto& p : amb) CHECK(fs::exists(p));  // nothing moved
    CHECK(!fs::exists(s.root / L"Quarantine"));

    // The same run is allowed in dry run: the plan is still worth reading.
    ctx.plan = PlanTable{};
    ctx.mode = runmode::DRY_RUN;
    CHECK(jobQuarantine(ctx).ok);

    // And with the cap switched off it applies.
    ctx.plan = PlanTable{};
    ctx.cfg.quarantineMaxSharePercent = 0;
    ctx.mode = runmode::APPLY;
    CHECK(jobQuarantine(ctx).ok);
    CHECK(applyStagedPlan(ctx, L"").ok);
    for (const auto& p : amb) CHECK(!fs::exists(p));
}

// A one-frame video that really is playable, for the "the scan was wrong"
// case. Empty when ffmpeg is not available (the case is then skipped).
fs::path makePlayableVideo(const fs::path& path) {
    const std::string cmd = "ffmpeg -v error -y -f lavfi -i color=c=black:s=64x64:d=1 "
                            "-pix_fmt yuv420p \"" + utf8FromWide(path) + "\" 2>NUL";
    if (std::system(cmd.c_str()) != 0) return {};
    std::error_code ec;
    return (fs::exists(path) && fs::file_size(path, ec) > 0) ? path : fs::path();
}

static void t_job_unusable_needs_ffprobe() {
    BEGIN_TEST("quarantine: unusable rows are re-probed and moved");
    if (!ffprobeAvailable()) return;   // the rule is meaningless without ffprobe
    Scratch s(L"mo_q3");
    Config cfg = s.cfg;
    cfg.quarantineMaxSharePercent = 0;   // one row in the library: no cap
    s.open(cfg);

    // Not a video at all: ffprobe rejects it, so the second probe confirms the
    // scan-time verdict and the file is quarantined.
    const fs::path broken = makeFile(s.root / L"Video" / L"broken.mkv",
                                     "this is definitely not matroska");
    addRow(s.db, broken, status::SCANNED, L"File Corrupt", 0, 0.0);

    JobContext ctx;
    ctx.cfg = cfg;
    ctx.db = &s.db;
    ctx.log = s.log.get();
    ctx.mode = runmode::APPLY;

    const JobOutcome out = jobQuarantine(ctx);
    CHECK(out.ok);
    CHECK(applyStagedPlan(ctx, L"").ok);
    CHECK(!fs::exists(broken));
    CHECK(fs::exists(fs::path(cfg.quarantineDir) / L"TV\\File Corrupt" / L"broken.mkv"));
    MediaFile m;
    CHECK(s.db.getFileById(1, m));
    CHECK_W(m.status, status::QUARANTINED);
}

static void t_job_rescues_false_positives() {
    BEGIN_TEST("quarantine: a row the re-probe rescues stays put");
    if (!ffprobeAvailable()) return;
    Scratch s(L"mo_q4");
    Config cfg = s.cfg;
    cfg.quarantineMaxSharePercent = 0;
    const fs::path good = makePlayableVideo(s.root / L"Video" / L"actually-fine.mkv");
    if (good.empty()) return;                     // no ffmpeg: nothing to test
    s.open(cfg);

    // The scan recorded a probe failure that is not reproducible.
    addRow(s.db, good, status::SCANNED, L"File Corrupt", 0, 0.0);

    JobContext ctx;
    ctx.cfg = cfg;
    ctx.db = &s.db;
    ctx.log = s.log.get();
    ctx.mode = runmode::APPLY;

    const JobOutcome out = jobQuarantine(ctx);
    CHECK(out.ok);
    CHECK(fs::exists(good));                                      // never moved
    CHECK(s.db.planActionCount(planstatus::PENDING) == 0);        // and never staged
    CHECK(!fs::exists(fs::path(cfg.quarantineDir) / L"TV\\File Corrupt" / L"actually-fine.mkv"));
    CHECK(ctx.plan.rows.empty());
    MediaFile m;
    CHECK(s.db.getFileById(1, m));
    CHECK(m.quarantineReason.empty());
    CHECK_W(m.status, status::PARSED);
    CHECK(m.videoHeight == 64);
    CHECK(m.duration > 0.0);
    CHECK(m.qualityScore > 0.0);
}

// The language rule needs no ffprobe: the scan already stored the stream
// languages, and a fake file is enough to prove the move happens.
static void t_job_language_moves() {
    BEGIN_TEST("quarantine: wrong-language rows move in apply mode");
    Scratch s(L"mo_q5");
    Config cfg = s.cfg;
    cfg.quarantineWrongAudioLanguage = true;
    cfg.quarantineUnusable = false;
    cfg.quarantineUnparseable = false;
    cfg.quarantineLowConfidence = false;
    cfg.quarantineMaxSharePercent = 0;
    s.open(cfg);

    const fs::path foreign = makeFile(s.root / L"Video" / L"foreign-no-subs.mkv", "x");
    const fs::path withSubs = makeFile(s.root / L"Video" / L"foreign-english-sub.mkv", "x");
    const fs::path dubbed = makeFile(s.root / L"Video" / L"english-dub.mkv", "x");
    addRow(s.db, foreign, status::PARSED, L"", 1080, 1200.0, L"jpn", L"");
    addRow(s.db, withSubs, status::PARSED, L"", 1080, 1200.0, L"fra", L"eng,spa");
    addRow(s.db, dubbed, status::PARSED, L"", 1080, 1200.0, L"jpn,eng", L"jpn");

    JobContext ctx;
    ctx.cfg = cfg;
    ctx.db = &s.db;
    ctx.log = s.log.get();
    ctx.mode = runmode::DRY_RUN;

    const JobOutcome dry = jobQuarantine(ctx);
    CHECK(dry.ok);
    CHECK(ctx.plan.rows.size() == 1);
    // id, file, size, media type, action, quarantine reason, to - the same seven
    // cells the staged plan will show for this file (core/ReportColumns.h). The
    // rule and what it saw share one cell now: `reason` used to sit beside
    // `quarantine_reason` and repeat it.
    CHECK(ctx.plan.columns.size() == 7);
    CHECK_W(ctx.plan.rows[0][4], L"quarantine");
    CHECK(ctx.plan.rows[0][5].find(kQuarantineCatLanguage) != std::wstring::npos);
    CHECK(ctx.plan.rows[0][5].find(L"jpn") != std::wstring::npos);
    CHECK(ctx.plan.rows[0][6].find(L"TV\\Wrong language") != std::wstring::npos);
    CHECK(fs::exists(foreign) && fs::exists(withSubs) && fs::exists(dubbed));
    CHECK(!fs::exists(fs::path(cfg.quarantineDir) / L"TV\\Wrong language"));

    ctx.plan = PlanTable{};
    ctx.mode = runmode::APPLY;
    const JobOutcome applied = jobQuarantine(ctx);
    CHECK(applied.ok);
    CHECK(s.db.planActionCount(planstatus::PENDING) == 1);
    CHECK(applyStagedPlan(ctx, L"").ok);
    CHECK(!fs::exists(foreign));
    CHECK(fs::exists(withSubs) && fs::exists(dubbed));
    CHECK(fs::exists(fs::path(cfg.quarantineDir) / L"TV\\Wrong language" / L"foreign-no-subs.mkv"));
    MediaFile m;
    CHECK(s.db.getFileById(1, m));
    CHECK_W(m.status, status::QUARANTINED);
    CHECK_W(m.quarantineReason, kQuarantineReasonLanguage);
}

// --- what the report says about each file -----------------------------------

// The table's columns, and the sentence in its `quarantine_reason` cell. Both are
// what a person reads after a run - and since 0.19 also what the staged plan
// shows - so each rule has to name itself and what it saw. `reason` used to sit
// beside `quarantine_reason` as a column of its own, repeating it.
static void t_findings() {
    BEGIN_TEST("quarantine: what each rule says about a file");
    const std::vector<std::wstring>& cols = quarantinedFileColumns();
    CHECK(cols.size() == 7);
    CHECK(quarantinedFileColumnCount() == cols.size());
    CHECK_W(cols[0], L"id");
    CHECK_W(cols[1], L"file_path");
    CHECK_W(cols[2], L"size");
    CHECK_W(cols[3], L"media_type");
    CHECK_W(cols[4], L"action");
    CHECK_W(cols[5], L"quarantine_reason");
    CHECK_W(cols[6], L"to");
    CHECK(std::find(cols.begin(), cols.end(), L"reason") == cols.end());

    std::vector<MediaFile> rows = {
        row(1, L"H:\\Video\\probe-error.mkv", status::SCANNED, L"ffprobe error"),
        row(2, L"H:\\Video\\no-data.mkv", status::SCANNED, L"", L"", 0, 0, 0.0),
        row(3, L"H:\\Video\\movie.rmvb", status::SCANNED, L"Not a recognized file format"),
        row(4, L"H:\\Video\\1080p.mkv", status::NEEDS_REVIEW, L"", L"Unparseable filename"),
        row(5, L"H:\\Video\\guess.mkv", status::NEEDS_REVIEW, L"", L"Low-confidence parse"),
    };
    rows[4].parsedTitle = L"Big Bang";
    rows[4].parseConfidence = 0.42;
    Config cfg = testConfig();
    cfg.preferredLanguages = { L"en" };
    cfg.quarantineUnrecognized = true;   // off by default: this row needs it on
    const auto sel = selectQuarantineCandidates(rows, cfg);
    CHECK(sel.size() == 5);
    // Every rule has something to say: an empty cell is the bug this checks for.
    for (const auto& c : sel) CHECK(!c.finding.empty());

    const auto text = [&sel](const std::wstring& path) {
        for (const auto& c : sel)
            if (c.filePath == path) return quarantineFinding(c);
        return std::wstring(L"<not selected>");
    };
    CHECK(text(L"H:\\Video\\probe-error.mkv").find(kQuarantineCatProbeFailed) !=
          std::wstring::npos);
    CHECK(text(L"H:\\Video\\probe-error.mkv").find(L"probe of this file failed") !=
          std::wstring::npos);
    CHECK(text(L"H:\\Video\\no-data.mkv").find(L"no picture, no sound and no length") !=
          std::wstring::npos);
    // The extension, so the rule can be checked against the settings.
    CHECK(text(L"H:\\Video\\movie.rmvb").find(L".rmvb") != std::wstring::npos);
    CHECK(text(L"H:\\Video\\1080p.mkv").find(L"no season or episode") != std::wstring::npos);
    // A low-confidence row says what was guessed and how sure the guess was.
    CHECK(text(L"H:\\Video\\guess.mkv").find(L"Big Bang") != std::wstring::npos);
    CHECK(text(L"H:\\Video\\guess.mkv").find(L"42%") != std::wstring::npos);
    // Category first, then the finding: the cell reads as one sentence.
    const std::wstring prefix = std::wstring(kQuarantineCatLowConfidence) + L": ";
    CHECK(text(L"H:\\Video\\guess.mkv").rfind(prefix, 0) == 0);
    // A candidate with nothing to add still says which rule fired.
    QuarantineCandidate bare;
    bare.category = kQuarantineCatLanguage;
    CHECK_W(quarantineFinding(bare), std::wstring(kQuarantineCatLanguage));
}

} // namespace

void tests_quarantine() {
    t_job_ambiguous_moves();
    t_job_share_cap_blocks_apply();
    t_job_unusable_needs_ffprobe();
    t_job_rescues_false_positives();
    t_job_language_moves();
    t_unusable();
    t_unrecognized();
    t_ambiguous();
    t_language_tags();
    t_language_rule();
    t_language_no_dialogue();
    t_exclusions();
    t_precedence_and_order();
    t_probe_verdicts();
    t_share_cap();
    t_findings();
}
