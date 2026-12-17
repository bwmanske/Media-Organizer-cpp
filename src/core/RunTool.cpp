// src/core/RunTool.cpp - see RunTool.h for what this is for and the two
// lessons (drain the pipe while the tool runs; be able to let go of a stuck one)
// that shape it.
#include "core/RunTool.h"
#include "core/PathSafety.h"

#include <algorithm>
#include <fstream>
#include <memory>

namespace mo {

namespace {

// Reads a handle until EOF. Called on the helper thread while the tool is still
// running, so it returns as soon as the write end closes - the tool exiting, or
// the parent closing its own duplicate of the write end.
std::string readHandle(HANDLE h) {
    std::string out;
    char buf[16384];
    DWORD got = 0;
    while (ReadFile(h, buf, sizeof(buf), &got, nullptr) && got > 0)
        out.append(buf, got);
    return out;
}

// The reader is a Win32 thread rather than a std::thread so that a tool which
// has to be killed can also have its pending read cancelled. It owns the handle
// it reads and the string it fills, so nothing dangles if runTool gives up on it
// and returns first.
struct PipeReader {
    HANDLE pipe;
    std::shared_ptr<std::string> text;
};

DWORD WINAPI readPipeThread(LPVOID param) {
    const std::unique_ptr<PipeReader> r(static_cast<PipeReader*>(param));
    *r->text = readHandle(r->pipe);
    CloseHandle(r->pipe);
    return 0;
}

// One argument, quoted the way CreateProcessW un-quotes it. The rule the C
// runtime uses: backslashes before a quote double, and the whole argument is
// quoted when it contains a space, a tab, a quote or is empty. Paths in this
// program routinely contain spaces ("Split File Encodes") and apostrophes
// ("Daniel's Birthday"), and both have to survive the trip.
std::wstring quoteArg(const std::wstring& arg) {
    if (arg.empty()) return L"\"\"";
    bool needs = false;
    for (wchar_t ch : arg)
        if (ch == L' ' || ch == L'\t' || ch == L'"') { needs = true; break; }
    if (!needs) return arg;
    std::wstring out = L"\"";
    size_t backslashes = 0;
    for (wchar_t ch : arg) {
        if (ch == L'\\') { ++backslashes; continue; }
        if (ch == L'"') {
            out.append(backslashes * 2, L'\\');
            out += L"\\\"";
        } else {
            out.append(backslashes, L'\\');
            out += ch;
        }
        backslashes = 0;
    }
    out.append(backslashes * 2, L'\\');
    out += L'"';
    return out;
}

} // namespace

std::wstring toolCommandLine(const std::wstring& exe,
                             const std::vector<std::wstring>& args) {
    std::wstring cmd = quoteArg(exe);
    for (const auto& a : args) {
        cmd += L" ";
        cmd += quoteArg(a);
    }
    return cmd;
}

ToolRun runTool(const std::wstring& exe, const std::vector<std::wstring>& args,
                int timeoutSeconds, const std::wstring& logPath,
                const std::function<bool()>& cancelled) {
    ToolRun bad;
    if (exe.empty()) {
        bad.error = L"no tool to run";
        return bad;
    }

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE readPipe = nullptr, writePipe = nullptr;
    // A generous buffer, but the code does not rely on it: ffmpeg's log for a
    // long scan is megabytes, far past any pipe capacity, which is why the read
    // runs concurrently with the wait.
    if (!CreatePipe(&readPipe, &writePipe, &sa, 1u << 20)) {
        bad.error = L"could not create the output pipe for " + baseNameOf(exe);
        return bad;
    }
    SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    // stdout and stderr share the pipe: the lines callers look for are written
    // to stderr by ffmpeg and HandBrake alike, and interleaving them is harmless
    // when the text is matched by pattern rather than parsed.
    si.hStdOutput = writePipe;
    si.hStdError = writePipe;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);

    PROCESS_INFORMATION pi{};
    std::wstring cmd = toolCommandLine(exe, args);
    std::wstring mutableCmd = cmd;   // CreateProcessW may modify the buffer
    const bool started = CreateProcessW(nullptr, mutableCmd.data(), nullptr, nullptr,
                                        TRUE, CREATE_NO_WINDOW, nullptr, nullptr,
                                        &si, &pi);
    CloseHandle(writePipe);          // the child has its own duplicate
    if (!started) {
        CloseHandle(readPipe);
        bad.error = baseNameOf(exe) + L" could not be started (error " +
                    std::to_wstring(GetLastError()) + L")";
        return bad;
    }
    ToolRun r;
    r.started = true;

    auto text = std::make_shared<std::string>();
    auto* readerArg = new PipeReader{ readPipe, text };
    HANDLE hReader = CreateThread(nullptr, 0, readPipeThread, readerArg, 0, nullptr);
    if (!hReader) {
        delete readerArg;
        CloseHandle(readPipe);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
        r.error = baseNameOf(exe) + L" produced no readable output";
        r.outputStalled = true;
        return r;
    }

    const DWORD waitMs =
        static_cast<DWORD>(std::max(1, timeoutSeconds)) * 1000u;
    // Waited for in two-second pieces so a cancel is seen while the tool runs:
    // one long WaitForSingleObject would answer the cancel request minutes late.
    const ULONGLONG deadline = GetTickCount64() + waitMs;
    DWORD wait = WAIT_TIMEOUT;
    bool stopAsked = false;
    while (true) {
        wait = WaitForSingleObject(pi.hProcess, 2000);
        if (wait == WAIT_OBJECT_0) break;
        if (cancelled && cancelled()) { stopAsked = true; break; }
        if (GetTickCount64() >= deadline) break;
    }
    if (wait == WAIT_TIMEOUT || stopAsked) {
        TerminateProcess(pi.hProcess, 1);
        WaitForSingleObject(pi.hProcess, 2000);
        // A tool stuck in a read the kernel will not release is not reaped, so
        // its end of the pipe stays open and the reader would never return.
        // Cancel the read; if the thread still will not stop, leave it: it owns
        // its handle and its string, so one parked thread per stuck file is the
        // price of not parking the whole job.
        CancelSynchronousIo(hReader);
        WaitForSingleObject(hReader, 3000);
        CloseHandle(hReader);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
        if (stopAsked) {
            r.cancelled = true;
            r.error = baseNameOf(exe) + L" was stopped at your request";
        } else {
            r.timedOut = true;
            r.error = baseNameOf(exe) + L" timed out after " +
                      std::to_wstring(timeoutSeconds) + L"s";
        }
        return r;
    }

    const bool readerStopped = WaitForSingleObject(hReader, 5000) == WAIT_OBJECT_0;
    CloseHandle(hReader);
    DWORD exitCode = 0;
    if (GetExitCodeProcess(pi.hProcess, &exitCode)) r.exitCode = exitCode;
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);

    if (!readerStopped) {
        r.outputStalled = true;
        r.error = baseNameOf(exe) + L" produced no readable output (pipe read stalled)";
        return r;
    }
    r.output = *text;
    if (!logPath.empty()) {
        // The log is written next to the work, not into the data folder: whoever
        // looks at a failed encode looks at the file it was making.
        createDirectories(dirNameOf(logPath));
        std::ofstream out(std::filesystem::path(apiPath(logPath)),
                          std::ios::binary | std::ios::trunc);
        if (out) out << "REM " << utf8FromWide(cmd) << "\n" << r.output;
    }
    return r;
}

std::wstring findTool(const wchar_t* exeName) {
    wchar_t full[MAX_PATH];
    if (SearchPathW(nullptr, exeName, L".exe", MAX_PATH, full, nullptr))
        return full;

    wchar_t pathVar[8192];
    const DWORD n = GetEnvironmentVariableW(L"PATH", pathVar, 8192);
    if (n && n < 8192) {
        const std::wstring paths(pathVar, n);
        for (const auto& dir : splitOn(paths, L';')) {
            const std::wstring candidate = joinPath(trimWs(dir), std::wstring(exeName) + L".exe");
            if (pathExists(candidate)) return candidate;
        }
    }
    return {};
}

std::wstring findTool(const wchar_t* exeName, const std::wstring& configuredPath) {
    if (!configuredPath.empty()) {
        const std::wstring p = apiPath(configuredPath);
        if (pathExists(p)) return configuredPath;
        // A name rather than a path: treat it as another thing to look for.
        if (configuredPath.find_first_of(L"\\/") == std::wstring::npos) {
            const std::wstring found = findTool(configuredPath.c_str());
            if (!found.empty()) return found;
        }
        return {};
    }
    return findTool(exeName);
}

} // namespace mo
