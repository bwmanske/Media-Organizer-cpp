// src/core/RunTool.h - run an external console tool with a time allowance
//
// Three of the organizer's jobs ask a program that is not part of it to do
// something: ffprobe reads a file's metadata, ffmpeg's blackdetect filter finds
// the fades inside a video, HandBrakeCLI re-encodes a part of one. All three
// are the same problem: a child process whose output is a pipe, that may take a
// long time, and that must never be able to hang the job.
//
// Two lessons the ffprobe path learned the hard way and that apply to all three:
//
//   The pipe has to be drained while the process runs. ffmpeg writes hundreds of
//   kilobytes of progress to its log; an anonymous pipe holds a few, so a job
//   that waits for the process first deadlocks - the tool blocks writing, the
//   job blocks waiting, and the whole allowance burns doing nothing.
//
//   A timeout has to be able to let go. A tool stuck in a read the kernel will
//   not release - a damaged file, a share that answers for the directory
//   listing and then stalls on the bytes - is not reaped by TerminateProcess, so
//   its end of the pipe stays open and joining the reader would hang the job
//   forever. The reader is cancelled, and if it still will not stop it is left
//   to finish on its own: it owns its handle and its string, so nothing dangles.
//
// The child's standard output and standard error both go to the same pipe, in
// whatever order the tool writes them: the two things this is used for (a black
// filter's log lines, an encoder's progress) are matched by pattern, not parsed
// as a document. Callers that need a clean document keep their own runner.
#pragma once

#include <functional>
#include <string>
#include <vector>

namespace mo {

struct ToolRun {
    bool started = false;     // the process was created at all
    bool timedOut = false;    // the allowance ran out and the tool was ended
    bool cancelled = false;   // the caller asked for the job to stop mid-tool
    bool outputStalled = false; // the reader never came back: no usable output
    long long exitCode = 0;
    std::string output;       // everything the tool printed, UTF-8 bytes
    std::wstring error;       // what went wrong, empty when it ran

    bool ran() const { return started && !timedOut && !cancelled; }
};

// Runs `exe` with `args`, waiting up to `timeoutSeconds`. When `logPath` is not
// empty, the captured output is also written to that file - which is where a
// five-minute encode's evidence goes, so a failed chunk can be read later.
// Never throws; anything that goes wrong comes back in `error`.
//
// `cancelled`, when given, is asked on a two-second pulse while the tool runs.
// A black-frame scan costs seconds and can be left alone; an encode costs
// minutes, and a user pressing Cancel while one is running must not wait for it
// to finish. The child is ended and the result says so, which is also what keeps
// a cancelled batch from counting a half-written file as an output.
ToolRun runTool(const std::wstring& exe, const std::vector<std::wstring>& args,
                int timeoutSeconds, const std::wstring& logPath = std::wstring(),
                const std::function<bool()>& cancelled = std::function<bool()>());

// Finds a tool by name: PATH first (the winget ffmpeg install is there on this
// machine), then the folders a GUI installer would have put it in. Empty when
// the tool is not installed, which callers report rather than guess around.
std::wstring findTool(const wchar_t* exeName);

// The same lookup, restricted to an explicit path the user configured; falls
// back to the PATH search when that path is empty or does not exist.
std::wstring findTool(const wchar_t* exeName, const std::wstring& configuredPath);

// The command line as it was passed, quoted the way CreateProcessW reads it.
// For the log: half of "why did that encode fail" is knowing what was run.
std::wstring toolCommandLine(const std::wstring& exe,
                             const std::vector<std::wstring>& args);

} // namespace mo
