// src/core/Ffprobe.h - media inspection via the ffprobe CLI
#pragma once

#include "core/Config.h"
#include "core/common.h"

#include <optional>
#include <string>
#include <vector>

namespace mo {

// One audio or subtitle stream, with the flags Plex uses to pick a default.
// ffprobe reports `default`/`forced` only when set, and Matroska tracks carry
// a `title` ("Signs", "Dialogue", "English DD+ 2.0") that says what the track
// is for - the subtitle rules cannot be evaluated without it.
struct AudioTrack {
    std::wstring language; // lowercase three-letter code, "und" when untaged
    std::wstring codec;    // "aac", "ac3", "eac3", "flac", ...
    bool isDefault = false;
};

struct SubtitleTrack {
    std::wstring language;
    std::wstring title; // stream title, empty when the muxer left it off
    bool isDefault = false;
    bool isForced = false;
};

struct ProbeResult {
    bool ok = false;
    int height = 0;
    long long bitrate = 0;
    double duration = 0;
    std::wstring videoCodec;   // "h264", "hevc", "av1", ...
    std::wstring videoProfile; // "High", "Main 10", "Main 10", "High 10"
    int videoLevel = 0;        // ffprobe's raw level (h264 41 = 4.1, hevc 120 = 4.0)
    std::wstring hdr;          // "", "HDR10", "HLG", "BT2020"
    std::wstring pixFmt;       // "yuv420p" (8-bit), "yuv420p10le" (10-bit)
    std::vector<std::wstring> audio; // language codes, sorted, unique
    std::vector<std::wstring> subs;
    std::vector<AudioTrack> audioTracks; // in stream order
    std::vector<SubtitleTrack> subTracks;
    std::wstring error;
};

// ffprobe's level integer depends on the codec: H.264 levels are times ten
// (41 = 4.1), HEVC levels are times thirty (120 = 4.0). Returns 0 when the
// codec or level is unknown, so callers can tell "absent" from "level 0".
double levelValue(const std::wstring& videoCodec, int rawLevel);

// Human-readable codec/profile/level, e.g. "h264 High 4.1" or "hevc Main 10 4.0".
std::wstring describeVideo(const ProbeResult& p);

// Track lists in the compact form stored in media_files.audio_tracks /
// .sub_tracks: fields split by '|', tracks split by ';'. Titles containing a
// separator are flattened so the format stays parseable.
std::wstring serializeAudioTracks(const std::vector<AudioTrack>& tracks);
std::wstring serializeSubTracks(const std::vector<SubtitleTrack>& tracks);
std::vector<AudioTrack> parseAudioTracks(const std::wstring& text);
std::vector<SubtitleTrack> parseSubTracks(const std::wstring& text);

// True when any audio track's language is in `langs` (compared as codes).
bool hasAudioLanguage(const std::vector<AudioTrack>& tracks,
                      const std::vector<std::wstring>& langs);
bool hasSubtitleLanguage(const std::vector<SubtitleTrack>& tracks,
                         const std::vector<std::wstring>& langs);

// True when ffprobe.exe can be found on PATH.
bool ffprobeAvailable();

// --- how long one probe is allowed to take ---------------------------------
//
// A probe reads the container header and the index at the end of the file, so a
// healthy file is probed in well under a second whatever its size. The size
// matters when the file is damaged, or when a share answers for the listing and
// then stalls on the bytes: ffprobe keeps scanning, and the worst case is a read
// of the whole file. So the allowance is what that read costs at the speed this
// kind of source answers at, with room for a slow moment on the disk or the
// network and a fixed allowance for a spindle that has to come up to speed.
//
// The speeds are the measured ones on this library: a local disk reads at about
// 60 MB/s, a share (SMB, including the Plex box) delivers about 30 MB/s however
// fast the wire is. A 50 GB UHD remux on the share therefore gets around half an
// hour, and the same file on a local disk about a quarter of it.
//
// There is a floor as well, because a probe that is not allowed to be slow is
// what makes one unreadable file look like a broken tool: it used to end the
// whole quarantine run.
struct ProbeLimits {
    // MB = 1,048,576 bytes, the way a disk reports its size.
    int minSeconds = 180;      // never below this, whatever the size
    int localMBPerSecond = 60; // a local volume, spinning or solid state
    int shareMBPerSecond = 30; // a UNC share or a mapped network drive
    int marginPercent = 25;    // drive and network slowdowns
    int spinUpSeconds = 30;    // a spinning disk starting up
};

// Past this a probe is not slow, it is stuck: the allowance stops scaling with
// the size. One day, so a whole-library scan cannot be held up by one file for
// longer than a day.
constexpr int kProbeBudgetMaxSeconds = 24 * 60 * 60;

// The limits as configured under File > Settings > Probe and scanning.
ProbeLimits probeLimitsFrom(const Config& cfg);

// The allowance for one file, in seconds. `sizeBytes` <= 0 (a file whose size
// could not be read) gives the floor. Kept inside one day: past that a probe is
// not slow, it is stuck.
int probeBudgetSeconds(long long sizeBytes, bool onShare, const ProbeLimits& limits);

// True when the file has to be read over the network: a UNC path, or a drive
// letter that stands for a share.
bool pathOnShare(const std::wstring& path);

// The size of the file to probe, or -1 when it cannot be read. The listing is
// asked for, never the contents: a share that stalls on the bytes still answers
// this.
long long probeFileSize(const std::wstring& path);

// Parses one ffprobe JSON document (`-print_format json -show_format
// -show_streams`). Split out from ffprobeInspect so it can be tested without
// a media file; ok=false when no video stream or zero duration.
ProbeResult parseProbeJson(const std::string& jsonText);

// Runs ffprobe on one file, with the allowance its size and source imply. The
// error of a probe that ran out of time says what that allowance was built from,
// so the number in the log can be argued with.
// Never throws; ok=false + error on any failure (missing ffprobe, timeout,
// corrupt file, no video stream).
ProbeResult ffprobeInspect(const std::wstring& path, const Config& cfg);

// ... with the limits given directly, and with one fixed number of seconds.
ProbeResult ffprobeInspect(const std::wstring& path, const ProbeLimits& limits);
ProbeResult ffprobeInspectSeconds(const std::wstring& path, int timeoutSeconds);

} // namespace mo
