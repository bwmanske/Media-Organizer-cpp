// tests/harness.h - minimal test harness
#pragma once

#include <cstdio>
#include <filesystem>
#include <string>

#include "core/common.h"   // nowFileStamp, and windows.h for GetCurrentProcessId

inline int& checkCount() { static int v = 0; return v; }
inline int& failureCount() { static int v = 0; return v; }
inline const char*& currentTest() { static const char* v = "?"; return v; }

#define CHECK(cond)                                                            \
    do {                                                                       \
        ++checkCount();                                                        \
        if (!(cond)) {                                                         \
            ++failureCount();                                                  \
            std::printf("FAIL [%s] %s:%d: %s\n", currentTest(), __FILE__,      \
                        __LINE__, #cond);                                      \
        }                                                                      \
    } while (0)

#define CHECK_W(actual, expected)                                              \
    do {                                                                       \
        ++checkCount();                                                        \
        const std::wstring a_ = (actual), e_ = (expected);                     \
        if (a_ != e_) {                                                        \
            ++failureCount();                                                  \
            std::printf("FAIL [%s] %s:%d:\n  expected: %ls\n  actual:   %ls\n",\
                        currentTest(), __FILE__, __LINE__, e_.c_str(), a_.c_str()); \
        }                                                                      \
    } while (0)

#define BEGIN_TEST(name) currentTest() = name;

// One scratch folder per test, unique per run of the test binary. A
// second-precision stamp on its own was not enough: starting the suite twice
// inside the same second gave both runs the same folder, and the second run then
// found the first run's database and files still in place - which showed up as
// unrelated failures in whichever test happened to use that folder.
inline std::filesystem::path scratchDir(const wchar_t* tag) {
    static const std::wstring runId =
        L"_" + std::to_wstring(GetCurrentProcessId()) + L"_" + mo::nowFileStamp();
    return std::filesystem::temp_directory_path() / (std::wstring(tag) + runId);
}

// One aggregator per test file, called from test_main.cpp.
void tests_util();
void tests_textmatch();
void tests_nameparse();
void tests_path();
void tests_identity();
void tests_hash();
void tests_db();
void tests_fileops();
void tests_scoring();
void tests_ffprobe();
void tests_plex();
void tests_config();
void tests_quarantine();
void tests_stale_rows();
void tests_plan();
void tests_tvdb();
void tests_logview();
void tests_progress();
void tests_settings_layout();
void tests_grid_scroll();
void tests_split_files();
void tests_split_encode();
