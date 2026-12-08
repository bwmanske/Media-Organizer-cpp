#include "core/Ffprobe.h"
#include "core/PathSafety.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <set>
#include <thread>

namespace mo {

using nlohmann::json;

static std::wstring findOnPath(const wchar_t* exeName) {
    wchar_t pathVar[8192];
    const DWORD n = GetEnvironmentVariableW(L"PATH", pathVar, 8192);
    if (n == 0 || n >= 8192) return {};
    const std::wstring paths(pathVar, n);
    // Search PATH for the executable.
    wchar_t full[MAX_PATH];
    if (SearchPathW(nullptr, exeName, L".exe", MAX_PATH, full, nullptr))
        return full;
    for (const auto& dir : splitOn(paths, L';')) {
        const std::wstring candidate = joinPath(trimWs(dir), exeName);
        if (pathExists(candidate)) return candidate;
    }
    return {};
}

bool ffprobeAvailable() {
    return !findOnPath(L"ffprobe").empty();
}

double levelValue(const std::wstring& codec, int rawLevel) {
    if (rawLevel <= 0) return 0.0;
    const std::wstring c = toLowerAscii(codec);
    if (c == L"h264" || c == L"avc") return rawLevel / 10.0;
    if (c == L"hevc" || c == L"h265" || c == L"dolbyvision") return rawLevel / 30.0;
    if (c == L"av1" || c == L"vp9") return rawLevel / 16.0; // AV1 levels are times 16
    return 0.0;
}

std::wstring describeVideo(const ProbeResult& p) {
    std::wstring s = p.videoCodec.empty() ? L"?" : p.videoCodec;
    if (!p.videoProfile.empty()) s += L" " + p.videoProfile;
    const double lvl = levelValue(p.videoCodec, p.videoLevel);
    if (lvl > 0) {
        wchar_t buf[32];
        swprintf(buf, 32, L" %.1f", lvl);
        s += buf;
    }
    return s;
}

// Flattens a stream title so it cannot break the '|' / ';' separators.
static std::wstring flatten(const std::wstring& s) {
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t c : s)
        out += (c == L'|' || c == L';' || c == L'\r' || c == L'\n') ? L' ' : c;
    return trimWs(out);
}

std::wstring serializeAudioTracks(const std::vector<AudioTrack>& tracks) {
    std::wstring out;
    for (const auto& t : tracks) {
        if (!out.empty()) out += L';';
        out += t.language + L'|' + t.codec + L'|' + (t.isDefault ? L"1" : L"0");
    }
    return out;
}

std::wstring serializeSubTracks(const std::vector<SubtitleTrack>& tracks) {
    std::wstring out;
    for (const auto& t : tracks) {
        if (!out.empty()) out += L';';
        out += t.language + L'|' + flatten(t.title) + L'|' +
               (t.isDefault ? L"1" : L"0") + L'|' + (t.isForced ? L"1" : L"0");
    }
    return out;
}

// Splits one serialized track list into its '|' fields.
static std::vector<std::wstring> fields(const std::wstring& record) {
    std::vector<std::wstring> out;
    std::wstring cur;
    for (wchar_t c : record) {
        if (c == L'|') { out.push_back(cur); cur.clear(); }
        else cur += c;
    }
    out.push_back(cur);
    return out;
}

std::vector<AudioTrack> parseAudioTracks(const std::wstring& text) {
    std::vector<AudioTrack> out;
    for (const auto& record : splitOn(text, L';')) {
        const std::wstring rec = trimWs(record);
        if (rec.empty()) continue;
        const auto f = fields(rec);
        AudioTrack t;
        t.language = f.size() > 0 ? toLowerAscii(f[0]) : L"und";
        if (f.size() > 1) t.codec = toLowerAscii(f[1]);
        t.isDefault = f.size() > 2 && f[2] == L"1";
        out.push_back(t);
    }
    return out;
}

std::vector<SubtitleTrack> parseSubTracks(const std::wstring& text) {
    std::vector<SubtitleTrack> out;
    for (const auto& record : splitOn(text, L';')) {
        const std::wstring rec = trimWs(record);
        if (rec.empty()) continue;
        const auto f = fields(rec);
        SubtitleTrack t;
        t.language = f.size() > 0 ? toLowerAscii(f[0]) : L"und";
        if (f.size() > 1) t.title = f[1];
        t.isDefault = f.size() > 2 && f[2] == L"1";
        t.isForced = f.size() > 3 && f[3] == L"1";
        out.push_back(t);
    }
    return out;
}

bool hasAudioLanguage(const std::vector<AudioTrack>& tracks,
                      const std::vector<std::wstring>& langs) {
    for (const auto& t : tracks)
        for (const auto& want : langs)
            if (t.language == toLowerAscii(want)) return true;
    return false;
}

bool hasSubtitleLanguage(const std::vector<SubtitleTrack>& tracks,
                         const std::vector<std::wstring>& langs) {
    for (const auto& t : tracks)
        for (const auto& want : langs)
            if (t.language == toLowerAscii(want)) return true;
    return false;
}

ProbeResult parseProbeJson(const std::string& jsonText) {
    ProbeResult r;
    json data;
    try {
        data = json::parse(jsonText);
    } catch (const json::exception&) {
        r.error = L"ffprobe produced no parseable output (corrupt file?)";
        return r;
    }

    std::set<std::wstring> audio, subs;
    if (data.contains("streams") && data["streams"].is_array()) {
        for (const auto& stream : data["streams"]) {
            const std::string codecType =
                stream.contains("codec_type") && stream["codec_type"].is_string()
                    ? stream["codec_type"].get<std::string>() : "";
            std::wstring lang = L"und";
            if (stream.contains("tags") && stream["tags"].is_object() &&
                stream["tags"].contains("language") &&
                stream["tags"]["language"].is_string())
                lang = wideFromUtf8(stream["tags"]["language"].get<std::string>());
            lang = toLowerAscii(trimWs(lang));
            const std::wstring codec =
                stream.contains("codec_name") && stream["codec_name"].is_string()
                    ? toLowerAscii(wideFromUtf8(stream["codec_name"].get<std::string>()))
                    : std::wstring();

            // ffprobe only reports the disposition flags that are set.
            auto flag = [&](const char* name) {
                return stream.contains("disposition") && stream["disposition"].is_object() &&
                       stream["disposition"].contains(name) &&
                       stream["disposition"][name].is_number() &&
                       stream["disposition"][name].get<int>() != 0;
            };

            if (codecType == "video") {
                int h = 0;
                if (stream.contains("height") && stream["height"].is_number())
                    h = stream["height"].get<int>();
                r.height = std::max(r.height, h);
                if (r.videoCodec.empty()) r.videoCodec = codec;
                if (r.videoProfile.empty() && stream.contains("profile") &&
                    stream["profile"].is_string())
                    r.videoProfile = wideFromUtf8(stream["profile"].get<std::string>());
                if (r.videoLevel == 0 && stream.contains("level") &&
                    stream["level"].is_number())
                    r.videoLevel = stream["level"].get<int>();
                // HDR is reported through the colour volume, not a flag: PQ
                // (smpte2084) is HDR10, arib-std-b67 is HLG, and bt2020
                // primaries without either mean wide-gamut but still SDR.
                auto colour = [&](const char* key) {
                    return stream.contains(key) && stream[key].is_string()
                        ? toLowerAscii(wideFromUtf8(stream[key].get<std::string>()))
                        : std::wstring();
                };
                if (r.pixFmt.empty() && stream.contains("pix_fmt") &&
                    stream["pix_fmt"].is_string())
                    r.pixFmt = toLowerAscii(wideFromUtf8(stream["pix_fmt"].get<std::string>()));
                const std::wstring transfer = colour("color_transfer");
                const std::wstring primaries = colour("color_primaries");
                if (transfer.find(L"smpte2084") != std::wstring::npos ||
                    transfer.find(L"hdr") != std::wstring::npos)
                    r.hdr = L"HDR10";
                else if (transfer.find(L"arib-std-b67") != std::wstring::npos ||
                         transfer.find(L"hlg") != std::wstring::npos)
                    r.hdr = L"HLG";
                else if (primaries.find(L"bt2020") != std::wstring::npos)
                    r.hdr = L"BT2020";
            } else if (codecType == "audio") {
                audio.insert(lang);
                r.audioTracks.push_back({ lang, codec, flag("default") });
            } else if (codecType == "subtitle") {
                subs.insert(lang);
                std::wstring title;
                if (stream.contains("tags") && stream["tags"].is_object() &&
                    stream["tags"].contains("title") &&
                    stream["tags"]["title"].is_string())
                    title = trimWs(wideFromUtf8(stream["tags"]["title"].get<std::string>()));
                r.subTracks.push_back({ lang, title, flag("default"), flag("forced") });
            }
        }
    }
    if (data.contains("format") && data["format"].is_object()) {
        const auto& fmt = data["format"];
        if (fmt.contains("bit_rate") && fmt["bit_rate"].is_number())
            r.bitrate = fmt["bit_rate"].get<long long>();
        else if (fmt.contains("bit_rate") && fmt["bit_rate"].is_string()) {
            try { r.bitrate = std::stoll(fmt["bit_rate"].get<std::string>()); }
            catch (...) { r.bitrate = 0; }
        }
        if (fmt.contains("duration") && fmt["duration"].is_number())
            r.duration = fmt["duration"].get<double>();
        else if (fmt.contains("duration") && fmt["duration"].is_string()) {
            try { r.duration = std::stod(fmt["duration"].get<std::string>()); }
            catch (...) { r.duration = 0.0; }
        }
    }
    r.audio.assign(audio.begin(), audio.end());
    r.subs.assign(subs.begin(), subs.end());
    std::sort(r.audio.begin(), r.audio.end());
    std::sort(r.subs.begin(), r.subs.end());

    r.ok = r.height > 0 && r.duration > 0;
    if (!r.ok && r.error.empty())
        r.error = L"no video stream or zero duration (file corrupt?)";
    return r;
}


// Reads a whole handle until EOF. Safe to call from a helper thread while the
// producing process is still running: it returns as soon as the write end of
// the pipe closes (process exit, or the parent closing its duplicate).
static std::string readHandle(HANDLE h) {
    std::string out;
    char buf[16384];
    DWORD got = 0;
    while (ReadFile(h, buf, sizeof(buf), &got, nullptr) && got > 0)
        out.append(buf, got);
    return out;
}

ProbeResult ffprobeInspect(const std::wstring& path, int timeoutSeconds) {
    ProbeResult bad;
    const std::wstring exe = findOnPath(L"ffprobe");
    if (exe.empty()) {
        bad.ok = false;
        bad.error = L"ffprobe not found on PATH";
        return bad;
    }

    // Build the command line (paths with spaces/CJK are quoted).
    const std::wstring cmd = L"\"" + exe + L"\" -v quiet -print_format json "
                             LR"(-show_format -show_streams ")" + path + L"\"";

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE readPipe = nullptr, writePipe = nullptr;
    // Ask for a generous buffer, but never rely on it: the JSON for a file
    // with many streams routinely exceeds the 8KB default, which is why the
    // pipe must be drained concurrently with the wait (see below).
    if (!CreatePipe(&readPipe, &writePipe, &sa, 1u << 20)) {
        bad.error = L"CreatePipe failed";
        return bad;
    }
    SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = writePipe;
    si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);

    PROCESS_INFORMATION pi{};
    std::wstring mutableCmd = cmd; // CreateProcessW may modify
    bool started = CreateProcessW(nullptr, mutableCmd.data(), nullptr, nullptr,
                                  TRUE, CREATE_NO_WINDOW, nullptr, nullptr,
                                  &si, &pi);
    CloseHandle(writePipe);
    if (!started) {
        bad.error = L"ffprobe launch failed (error " +
                    std::to_wstring(GetLastError()) + L")";
        CloseHandle(readPipe);
        return bad;
    }

    // Drain the pipe on a helper thread. ffprobe's JSON for a multi-stream
    // file is routinely 30-100KB, far past the anonymous-pipe capacity, so
    // waiting for the process first would deadlock: ffprobe blocks writing,
    // we block waiting for ffprobe, and every probe burns the full timeout.
    std::string stdoutText;
    std::thread reader([&] { stdoutText = readHandle(readPipe); });

    const DWORD waitMs = static_cast<DWORD>(timeoutSeconds) * 1000u;
    const DWORD wait = WaitForSingleObject(pi.hProcess, waitMs);
    if (wait == WAIT_TIMEOUT) {
        TerminateProcess(pi.hProcess, 1);
        WaitForSingleObject(pi.hProcess, 2000);
        reader.join(); // write end is gone now, so the reader sees EOF
        CloseHandle(readPipe);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
        bad.error = L"ffprobe timed out after " + std::to_wstring(timeoutSeconds) + L"s";
        return bad;
    }
    reader.join();
    CloseHandle(readPipe);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);

    ProbeResult r = parseProbeJson(stdoutText);
    if (!r.ok && r.error.find(L"parseable") != std::wstring::npos) {
        // An empty document usually means the file itself is unreadable rather
        // than that ffprobe is missing, so keep the original wording.
        bad.error = L"ffprobe produced no parseable output (corrupt file?)";
        return bad;
    }
    return r;
}

} // namespace mo
