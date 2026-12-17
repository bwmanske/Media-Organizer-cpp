// tests/test_main.cpp - unit test entry point (CTest target: unit_tests)
#include "harness.h"

#ifdef _DEBUG
#include <crtdbg.h>
#endif

int main() {
    // Unbuffered: a crash mid-suite must still show the checks that ran.
    std::setvbuf(stdout, nullptr, _IONBF, 0);
#ifdef _DEBUG
    // A CRT assertion would otherwise raise a modal dialog and the suite would
    // just stop with no explanation (exit code 3).
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
#endif
    std::printf("Media Organizer unit tests\n");
    tests_util();
    tests_textmatch();
    tests_nameparse();
    tests_path();
    tests_identity();
    tests_hash();
    tests_db();
    tests_fileops();
    tests_scoring();
    tests_ffprobe();
    tests_plex();
    tests_config();
    tests_quarantine();
    tests_stale_rows();
    tests_plan();
    tests_tvdb();
    tests_logview();
    tests_progress();
    tests_settings_layout();
    tests_grid_scroll();
    tests_split_files();
    tests_split_encode();

    std::printf("\n%d checks, %d failures\n", checkCount(), failureCount());
    return failureCount() == 0 ? 0 : 1;
}
