// src/core/Logger.h - timestamped run logs (file + console + GUI callback)
//
// Every run produces a "<script>-<timestamp>.log" file under
// <data>/logs, exactly like the Python scripts.
#pragma once

#include "core/common.h"

#include <functional>
#include <fstream>
#include <mutex>
#include <string>

namespace mo {

enum class LogLevel { Debug, Info, Warning, Error };

class Logger {
public:
    // Opens <logDirectory>/<scriptName>-<stamp>.log. Returns false when the
    // log file cannot be created (logging still works to console/callback).
    Logger(const std::wstring& logDirectory, const std::wstring& scriptName,
           bool alsoConsole = false);
    ~Logger();

    void setUiCallback(std::function<void(const std::wstring&)> cb);
    void setLevelDebug(bool debug);

    void debug(const std::wstring& msg);
    void info(const std::wstring& msg);
    void warning(const std::wstring& msg);
    void error(const std::wstring& msg);

    const std::wstring& logFilePath() const { return logPath_; }

private:
    void write(LogLevel level, const std::wstring& msg);

    std::wstring logPath_;
    std::ofstream file_;
    bool alsoConsole_ = false;
    bool debug_ = false;
    std::function<void(const std::wstring&)> uiCb_;
    std::mutex mutex_;
};

} // namespace mo
