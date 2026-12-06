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

    json data;
    try {
        data = json::parse(stdoutText);
    } catch (const json::exception&) {
        bad.error = L"ffprobe produced no parseable output (corrupt file?)";
        return bad;
    }

    ProbeResult r;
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

            if (codecType == "video") {
                int h = 0;
                if (stream.contains("height") && stream["height"].is_number())
                    h = stream["height"].get<int>();
                r.height = std::max(r.height, h);
                if (r.videoCodec.empty() && stream.contains("codec_name") &&
                    stream["codec_name"].is_string())
                    r.videoCodec = wideFromUtf8(stream["codec_name"].get<std::string>());
            } else if (codecType == "audio") {
                audio.insert(lang);
            } else if (codecType == "subtitle") {
                subs.insert(lang);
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
    if (!r.ok) r.error = L"no video stream or zero duration (file corrupt?)";
    return r;
}

} // namespace mo
