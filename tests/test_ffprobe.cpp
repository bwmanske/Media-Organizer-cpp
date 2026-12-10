// tests/test_ffprobe.cpp - deep probe parsing, track lists, the probe allowance,
// schema migration
#include "harness.h"
#include "core/Database.h"
#include "core/Ffprobe.h"
#include "core/Jobs.h"

#include <windows.h>

#include <filesystem>

using namespace mo;
namespace fs = std::filesystem;

// ffprobe -print_format json -show_format -show_streams, trimmed to the parts
// the parser reads. Shape taken from a real anime Blu-ray rip: two audio
// tracks (one default), subtitle tracks whose Matroska titles say what they are.
static const char* kAnimeJson = R"JSON({
  "streams": [
    { "index": 0, "codec_name": "h264", "codec_type": "video", "profile": "High",
      "level": 41, "width": 1920, "height": 1080, "pix_fmt": "yuv420p",
      "color_space": "bt709", "color_transfer": "bt709", "color_primaries": "bt709" },
    { "index": 1, "codec_name": "flac", "codec_type": "audio",
      "tags": { "language": "jpn", "title": "Japanese FLAC 3.0 [USABD]" } },
    { "index": 2, "codec_name": "eac3", "codec_type": "audio",
      "disposition": { "default": 1 }, "tags": { "language": "eng" } },
    { "index": 3, "codec_name": "ass", "codec_type": "subtitle",
      "tags": { "language": "eng", "title": "Signs/Songs [Astral]" } },
    { "index": 4, "codec_name": "ass", "codec_type": "subtitle",
      "disposition": { "default": 1 }, "tags": { "language": "eng", "title": "Dialogue [Vivid]" } },
    { "index": 5, "codec_name": "subrip", "codec_type": "subtitle",
      "disposition": { "forced": 1 }, "tags": { "language": "spa" } }
  ],
  "format": { "duration": "5398.393", "bit_rate": "12345678" }
})JSON";

static void t_probe_streams() {
    BEGIN_TEST("ffprobe streams");
    const ProbeResult p = parseProbeJson(kAnimeJson);
    CHECK(p.ok);
    CHECK(p.height == 1080);
    CHECK(p.duration > 5398.0 && p.duration < 5399.0);
    CHECK(p.bitrate == 12345678LL);
    CHECK_W(p.videoCodec, L"h264");
    CHECK_W(p.videoProfile, L"High");
    CHECK(p.videoLevel == 41);
    CHECK(p.hdr.empty());

    CHECK(p.audioTracks.size() == 2);
    CHECK_W(p.audioTracks[0].language, L"jpn");
    CHECK_W(p.audioTracks[0].codec, L"flac");
    CHECK(!p.audioTracks[0].isDefault);
    CHECK(p.audioTracks[1].isDefault);

    CHECK(p.subTracks.size() == 3);
    CHECK_W(p.subTracks[0].title, L"Signs/Songs [Astral]");
    CHECK(p.subTracks[1].isDefault);
    CHECK(p.subTracks[2].isForced);
    CHECK_W(p.subTracks[2].language, L"spa");

    // The language sets keep their old meaning: unique, sorted codes.
    CHECK(p.audio.size() == 2 && p.audio[0] == L"eng" && p.audio[1] == L"jpn");
    CHECK(p.subs.size() == 2 && p.subs[0] == L"eng" && p.subs[1] == L"spa");

    CHECK(hasAudioLanguage(p.audioTracks, { L"eng" }));
    CHECK(!hasAudioLanguage(p.audioTracks, { L"fre" }));
    CHECK(hasSubtitleLanguage(p.subTracks, { L"spa" }));
    CHECK(!hasSubtitleLanguage(p.subTracks, { L"deu" }));
    CHECK_W(describeVideo(p), L"h264 High 4.1");
}

static ProbeResult colourProbe(const char* transfer, const char* primaries) {
    std::string j = "{\"streams\":[{\"codec_name\":\"hevc\",\"codec_type\":\"video\","
                    "\"profile\":\"Main 10\",\"level\":150,\"height\":2160,";
    if (transfer)  j += std::string("\"color_transfer\":\"") + transfer + "\",";
    if (primaries) j += std::string("\"color_primaries\":\"") + primaries + "\",";
    j += "\"pix_fmt\":\"yuv420p10le\"}],\"format\":{\"duration\":\"120\",\"bit_rate\":\"9000000\"}}";
    return parseProbeJson(j);
}

static void t_probe_hdr() {
    BEGIN_TEST("ffprobe hdr");
    // PQ (smpte2084) is HDR10; arib-std-b67 is HLG.
    CHECK_W(colourProbe("smpte2084", "bt2020").hdr, L"HDR10");
    CHECK_W(colourProbe("arib-std-b67", "bt2020").hdr, L"HLG");
    // bt2020 primaries without a transfer characteristic is wide-gamut SDR.
    CHECK_W(colourProbe("bt709", "bt2020").hdr, L"BT2020");
    // Plain SDR, and a file whose ffprobe output carries no colour metadata.
    CHECK(colourProbe("bt709", "bt709").hdr.empty());
    CHECK(colourProbe(nullptr, nullptr).hdr.empty());
    CHECK_W(describeVideo(colourProbe("smpte2084", "bt2020")), L"hevc Main 10 5.0");
}

static void t_probe_levels() {
    BEGIN_TEST("ffprobe levels");
    // H.264 levels are times ten, HEVC times thirty, AV1 times sixteen.
    CHECK(levelValue(L"h264", 41) == 4.1);
    CHECK(levelValue(L"h264", 50) == 5.0);
    CHECK(levelValue(L"hevc", 120) == 4.0);
    CHECK(levelValue(L"hevc", 150) == 5.0);
    CHECK(levelValue(L"av1", 80) == 5.0);
    CHECK(levelValue(L"mpeg2video", 41) == 0.0); // unknown codec: no claim
    CHECK(levelValue(L"h264", 0) == 0.0);        // ffprobe reports 0 for unknown
    // The user's preferred encode: H.264 High profile at level 4.1.
    CHECK(levelValue(L"h264", 41) == 4.1);
}

static void t_track_lists() {
    BEGIN_TEST("track lists");
    const ProbeResult p = parseProbeJson(kAnimeJson);
    const std::wstring audio = serializeAudioTracks(p.audioTracks);
    const std::wstring subs = serializeSubTracks(p.subTracks);
    CHECK_W(audio, L"jpn|flac|0;eng|eac3|1");
    CHECK_W(subs, L"eng|Signs/Songs [Astral]|0|0;eng|Dialogue [Vivid]|1|0;spa||0|1");

    // The stored text has to survive the trip back, or the comparison rules
    // would read a different file than the probe found.
    const auto audio2 = parseAudioTracks(audio);
    CHECK(audio2.size() == 2 && audio2[1].isDefault && audio2[1].codec == L"eac3");
    const auto subs2 = parseSubTracks(subs);
    CHECK(subs2.size() == 3);
    CHECK_W(subs2[0].title, L"Signs/Songs [Astral]");
    CHECK(subs2[1].isDefault && !subs2[2].isDefault);
    CHECK(subs2[2].isForced);
    CHECK_W(subs2[2].title, L"");

    // A title containing a separator must not split into two fields.
    std::vector<SubtitleTrack> odd = { { L"eng", L"English | Full [CR]; SDH", true, false } };
    const std::wstring text = serializeSubTracks(odd);
    CHECK_W(text, L"eng|English   Full [CR]  SDH|1|0");
    const auto back = parseSubTracks(text);
    CHECK(back.size() == 1 && back[0].isDefault);
    CHECK_W(back[0].title, L"English   Full [CR]  SDH");

    // Empty / missing text parses to nothing rather than one empty track.
    CHECK(parseSubTracks(L"").empty());
    CHECK(parseAudioTracks(L";;").empty());
}

static void t_probe_failures() {
    BEGIN_TEST("ffprobe failures");
    const ProbeResult empty = parseProbeJson("");
    CHECK(!empty.ok);
    CHECK(!empty.error.empty());
    const ProbeResult noVideo = parseProbeJson(
        R"({"streams":[{"codec_name":"aac","codec_type":"audio","tags":{"language":"eng"}}],)"
        R"("format":{"duration":"100","bit_rate":"128000"}})");
    CHECK(!noVideo.ok);
    CHECK_W(noVideo.videoCodec, L"");
    // A video stream with no duration is treated as unreadable.
    const ProbeResult zeroDur = parseProbeJson(
        R"({"streams":[{"codec_name":"h264","codec_type":"video","height":720}],)"
        R"("format":{"duration":"0"}})");
    CHECK(!zeroDur.ok);
    CHECK(zeroDur.height == 720); // still reported, so the row keeps the value
}

// The probe allowance: what one file's read is allowed to cost. Sizes are exact
// multiples of 1 MB = 1,048,576 bytes, so the expected numbers below can be worked
// out by hand: seconds = ceil(MB / MB/s), +25%, +30s spin-up, never under 180s.
static void t_probe_budget() {
    BEGIN_TEST("probe allowance");
    const ProbeLimits def;
    CHECK(def.minSeconds == 180);
    CHECK(def.localMBPerSecond == 60);
    CHECK(def.shareMBPerSecond == 30);
    CHECK(def.marginPercent == 25);
    CHECK(def.spinUpSeconds == 30);

    const long long MB = 1024LL * 1024LL;
    // A 1024 MB file on a local disk: 18s at 60 MB/s, 23s with the margin, 53s
    // once the spindle is allowed for - and the 180s floor takes over.
    CHECK(probeBudgetSeconds(1024 * MB, false, def) == 180);
    // 2048 MB on a share: 69s at 30 MB/s, 87s + 30s = 117s, still under the floor.
    CHECK(probeBudgetSeconds(2048 * MB, true, def) == 180);
    // A UHD disc rip's worth of bytes: 51200 MB at 30 MB/s is 1707s, 2134s with
    // the margin, 2164s including the spin-up. Fixed timeouts of a few minutes
    // report this file as unreadable every time.
    CHECK(probeBudgetSeconds(50LL * 1024 * MB, true, def) == 2164);
    // The same file on a local disk gets a third of it, and a share is always the
    // slower of the two.
    CHECK(probeBudgetSeconds(50LL * 1024 * MB, false, def) == 1098);
    CHECK(probeBudgetSeconds(50LL * 1024 * MB, true, def) >
          probeBudgetSeconds(50LL * 1024 * MB, false, def));
    // Bigger file, longer allowance.
    CHECK(probeBudgetSeconds(100LL * 1024 * MB, true, def) >
          probeBudgetSeconds(50LL * 1024 * MB, true, def));
    // No listing to read the size from: the floor is all there is.
    CHECK(probeBudgetSeconds(0, true, def) == def.minSeconds);
    CHECK(probeBudgetSeconds(-1, false, def) == def.minSeconds);
    // A one-byte file still gets the floor: a file that opens badly can spend
    // its whole read failing, whatever its size says.
    CHECK(probeBudgetSeconds(1, false, def) == def.minSeconds);

    // The floor, the margin and the spin-up all belong to the user.
    ProbeLimits tuned;
    tuned.minSeconds = 600;
    CHECK(probeBudgetSeconds(1 * MB, false, tuned) == 600);
    tuned.minSeconds = 0;                 // never allow a probe with no time in it
    CHECK(probeBudgetSeconds(1 * MB, false, tuned) >= 1);
    tuned = ProbeLimits{};
    tuned.minSeconds = 1;
    tuned.marginPercent = 0;
    tuned.spinUpSeconds = 0;
    CHECK(probeBudgetSeconds(2048 * MB, true, tuned) == 69);
    // A rate of zero would mean "read it forever"; 1 MB/s is the floor.
    tuned = ProbeLimits{};
    tuned.minSeconds = 1;
    tuned.localMBPerSecond = 0;
    tuned.marginPercent = 0;
    tuned.spinUpSeconds = 0;
    CHECK(probeBudgetSeconds(1 * MB, false, tuned) == 1);
    // Past a day a probe is not slow, it is stuck: the allowance stops scaling.
    tuned = ProbeLimits{};
    tuned.localMBPerSecond = 1;
    CHECK(probeBudgetSeconds(200LL * 1024 * MB, false, tuned) == kProbeBudgetMaxSeconds);
    CHECK(probeBudgetSeconds(200LL * 1024 * MB, false, tuned) == 24 * 60 * 60);
}

// Local volume or share - which decides which read speed the allowance is built
// from. The UNC forms are decided by their spelling; a drive letter is asked of
// Windows, which is why the local case uses the system drive.
static void t_probe_share_detection() {
    BEGIN_TEST("probe share detection");
    // A drive letter is asked of Windows rather than guessed, so the local case
    // uses a file the system guarantees: system32\kernel32.dll.
    wchar_t sysDir[MAX_PATH] = {};
    const DWORD n = GetSystemDirectoryW(sysDir, MAX_PATH);
    CHECK(n > 0 && n < MAX_PATH);
    const std::wstring localFile = std::wstring(sysDir, n) + L"\\kernel32.dll";
    CHECK(!pathOnShare(localFile));
    CHECK(!pathOnShare(L"C:\\media\\My Hero Academia.mkv"));
    CHECK(pathOnShare(L"\\\\bmanske-plex-pc\\Plex-K\\Overflow\\a.mkv"));
    CHECK(pathOnShare(L"\\\\?\\UNC\\server\\share\\a.mkv"));
    // The long-path prefix in front of a local volume is still a local volume.
    CHECK(!pathOnShare(L"\\\\?\\C:\\media\\a.mkv"));
    CHECK(!pathOnShare(L"relative\\path\\a.mkv"));
    CHECK(!pathOnShare(L""));

    CHECK(probeFileSize(localFile) > 0);       // a real file reports a size
    CHECK(probeFileSize(L"C:\\nope\\not-here.mkv") <= 0);
}

// The allowance is what a probe runs with, and the failure it produces says how
// the number was arrived at.
static void t_probe_limits_from_config() {
    BEGIN_TEST("allowance from config");
    Config cfg;
    cfg.probeTimeoutSeconds = 90;
    cfg.probeLocalMBPerSecond = 12;
    cfg.probeShareMBPerSecond = 7;
    cfg.probeMarginPercent = 50;
    cfg.probeSpinUpSeconds = 10;
    const ProbeLimits lim = probeLimitsFrom(cfg);
    CHECK(lim.minSeconds == 90);
    CHECK(lim.localMBPerSecond == 12);
    CHECK(lim.shareMBPerSecond == 7);
    CHECK(lim.marginPercent == 50);
    CHECK(lim.spinUpSeconds == 10);
    const long long MB = 1024 * 1024LL;
    // 2048 MB / 12 MB/s = 171s, +50% = 257s, +10s = 267s.
    CHECK(probeBudgetSeconds(2048 * MB, false, lim) == 267);
}

// The 0.4.x table, copied column for column from that release's schema.
static const char* kLegacySchema = R"SQL(
    CREATE TABLE media_files (
        id INTEGER PRIMARY KEY AUTOINCREMENT, drive_root TEXT, file_path TEXT UNIQUE,
        file_size INTEGER, file_mtime REAL, media_type TEXT, parsed_title TEXT,
        season INTEGER, episode INTEGER, year INTEGER, video_height INTEGER,
        bitrate INTEGER, duration REAL, video_codec TEXT, audio_langs TEXT,
        sub_langs TEXT, quality_score REAL, quick_hash TEXT, parse_source TEXT,
        parse_confidence REAL, tvdb_id INTEGER, tmdb_id INTEGER, official_name TEXT,
        official_year INTEGER, episode_name TEXT, status TEXT DEFAULT 'SCANNED',
        target_path TEXT, quarantine_reason TEXT, review_reason TEXT, updated_at TEXT
    );
)SQL";

static void t_migration() {
    BEGIN_TEST("schema migration");
    const fs::path tmp = scratchDir(L"mo_mig_");
    Database db;
    std::wstring err;
    CHECK(db.open((tmp / "old.db").wstring(), &err));
    CHECK(db.exec(kLegacySchema, &err));
    CHECK(db.exec("INSERT INTO media_files (file_path, media_type, file_size, status)"
                  " VALUES ('Q:\\Video\\Only.mkv', 'TV', 42, 'PARSED')", &err));

    // The upgrade runs on every start, so it has to add the new columns without
    // disturbing rows an inventory already holds.
    CHECK(db.initSchema(&err));
    CHECK(db.countFiles() == 1);
    auto rows = db.getFiles("file_path = ?", { SqlValue::of(L"Q:\\Video\\Only.mkv") });
    CHECK(rows.size() == 1);
    CHECK(rows[0].fileSize == 42);
    CHECK_W(rows[0].status, L"PARSED");
    CHECK_W(rows[0].sourceKind, L"source"); // the DEFAULT backfills as they are added
    CHECK(rows[0].videoProfile.empty());   // no probe detail yet -> scan backfills it

    // Idempotent: a second run must not fail on columns that already exist.
    CHECK(db.initSchema(&err));
    CHECK(db.countFiles() == 1);

    // And the fresh-schema path carries the same columns: a new row can store
    // the deep probe detail either way.
    ScanRecord rec;
    rec.filePath = L"F:\\Video\\Movies\\New.mkv";
    rec.mediaType = L"MOVIE";
    rec.status = L"PARSED";
    rec.videoProfile = L"Main 10";
    rec.videoLevel = 150;
    rec.videoHdr = L"HDR10";
    rec.audioTracks = L"eng|eac3|1";
    rec.subTracks = L"eng|Signs|0|0";
    const long long id = db.upsertScannedFile(rec);
    CHECK(id > 0);
    MediaFile m;
    CHECK(db.getFileById(id, m));
    CHECK_W(m.videoProfile, L"Main 10");
    CHECK(m.videoLevel == 150);
    CHECK_W(m.videoHdr, L"HDR10");
    CHECK_W(m.audioTracks, L"eng|eac3|1");
    CHECK_W(m.subTracks, L"eng|Signs|0|0");
    std::error_code ec;
    fs::remove_all(tmp, ec);
}

static void t_provenance() {
    BEGIN_TEST("provenance");
    const fs::path tmp = scratchDir(L"mo_src_");
    Database db;
    std::wstring err;
    CHECK(db.open((tmp / "kind.db").wstring(), &err));
    CHECK(db.initSchema(&err));

    ScanRecord rec;
    rec.filePath = L"F:\\Video\\TV\\Show (2010) S01E01.mkv";
    rec.mediaType = L"TV";
    rec.status = L"PARSED";
    rec.sourceKind = L"plex";
    const long long id = db.upsertScannedFile(rec);
    MediaFile m;
    CHECK(db.getFileById(id, m));
    CHECK_W(m.sourceKind, L"plex");
    CHECK(m.isPlex());

    // The same path reached through an ordinary source drive stays curated:
    // the library answer is the more specific one.
    rec.sourceKind = L"source";
    CHECK(db.upsertScannedFile(rec) == id);
    CHECK(db.getFileById(id, m));
    CHECK_W(m.sourceKind, L"plex");

    // A row with no provenance at all is a normal source row.
    ScanRecord plain;
    plain.filePath = L"H:\\Overflow\\Video\\Plain.mkv";
    plain.mediaType = L"MOVIE";
    plain.status = L"PARSED";
    CHECK(db.upsertScannedFile(plain) > 0);
    CHECK(db.getFileById(db.findFileByPath(plain.filePath).value_or(0), m));
    CHECK_W(m.sourceKind, L"source");
    CHECK(!m.isPlex());

    // The jobs' guard: curated rows are excluded unless the switch allows it.
    Config cfg;
    CHECK(plexRowFilter(cfg).find("source_kind") != std::string::npos);
    CHECK(!cfg.plexAllowJobs);
    cfg.plexAllowJobs = true;
    CHECK(plexRowFilter(cfg).empty());
    auto kept = db.getFiles("1=1" + plexRowFilter(Config()), {});
    CHECK(kept.size() == 1); // only the uncurated row
    auto all = db.getFiles("1=1" + plexRowFilter(cfg), {});
    CHECK(all.size() == 2);
    std::error_code ec;
    fs::remove_all(tmp, ec);
}

void tests_ffprobe() {
    t_probe_streams();
    t_probe_hdr();
    t_probe_levels();
    t_track_lists();
    t_probe_failures();
    t_probe_budget();
    t_probe_share_detection();
    t_probe_limits_from_config();
    t_migration();
    t_provenance();
}
