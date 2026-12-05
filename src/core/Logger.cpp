#include "core/Logger.h"

#include <filesystem>
#include <iostream>

namespace mo {

static const char* levelName(LogLevel l) {
    switch (l) {
        case LogLevel::Debug:   return "DEBUG";
        case LogLevel::Warning: return "WARNING";
        case LogLevel::Error:   return "ERROR";
        default:                return "INFO";
    }
}

Logger::Logger(const std::wstring& logDirectory, const std::wstring& scriptName,
               bool alsoConsole)
    : alsoConsole_(alsoConsole) {
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(logDirectory), ec);
    logPath_ = logDirectory + L"\\" + scriptName + L"-" + nowFileStamp() + L".log";
    file_.open(std::filesystem::path(logPath_), std::ios::binary | std::ios::app);
}

Logger::~Logger() {
    if (file_.is_open()) file_.close();
}

void Logger::setUiCallback(std::function<void(const std::wstring&)> cb) {
    std::lock_guard<std::mutex> lock(mutex_);
    uiCb_ = std::move(cb);
}

void Logger::setLevelDebug(bool debug) { debug_ = debug; }

void Logger::debug(const std::wstring& msg) {
    if (debug_) write(LogLevel::Debug, msg);
}
void Logger::info(const std::wstring& msg)    { write(LogLevel::Info, msg); }
void Logger::warning(const std::wstring& msg) { write(LogLevel::Warning, msg); }
void Logger::error(const std::wstring& msg)   { write(LogLevel::Error, msg); }

void Logger::write(LogLevel level, const std::wstring& msg) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (level == LogLevel::Debug && !debug_) return;

    const std::wstring line = wideFromUtf8(nowLogStamp()) + L" [" +
                              wideFromUtf8(levelName(level)) + L"] " + msg;

    if (file_.is_open()) {
        file_ << utf8FromWide(line) << "\n";
        file_.flush();
    }
    if (alsoConsole_) {
        // Console output uses the system code page; enough for CLI mode.
        std::wcout << line << L"\n";
    }
    if (uiCb_) uiCb_(line);
}

} // namespace mo
