// tests/harness.h - minimal test harness
#pragma once

#include <cstdio>
#include <string>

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
void tests_plan();
void tests_tvdb();
