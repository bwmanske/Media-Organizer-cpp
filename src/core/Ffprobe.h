// src/core/Ffprobe.h - media inspection via the ffprobe CLI
#pragma once

#include "core/common.h"

#include <optional>
#include <string>
#include <vector>

namespace mo {

struct ProbeResult {
    bool ok = false;
    int height = 0;
    long long bitrate = 0;
    double duration = 0;
    std::wstring videoCodec;
    std::vector<std::wstring> audio; // language codes, sorted, unique
    std::vector<std::wstring> subs;
    std::wstring error;
};

// True when ffprobe.exe can be found on PATH.
bool ffprobeAvailable();

// Runs ffprobe on one file. Never throws; ok=false + error on any failure
// (missing ffprobe, timeout, corrupt file, no video stream).
ProbeResult ffprobeInspect(const std::wstring& path, int timeoutSeconds = 180);

} // namespace mo
