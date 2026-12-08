// src/core/Ffprobe.h - media inspection via the ffprobe CLI
#pragma once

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

// Parses one ffprobe JSON document (`-print_format json -show_format
// -show_streams`). Split out from ffprobeInspect so it can be tested without
// a media file; ok=false when no video stream or zero duration.
ProbeResult parseProbeJson(const std::string& jsonText);

// Runs ffprobe on one file. Never throws; ok=false + error on any failure
// (missing ffprobe, timeout, corrupt file, no video stream).
ProbeResult ffprobeInspect(const std::wstring& path, int timeoutSeconds = 180);

} // namespace mo
