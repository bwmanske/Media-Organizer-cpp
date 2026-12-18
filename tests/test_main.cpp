// tests/test_main.cpp - unit test entry point (CTest target: unit_tests)
#include "harness.h"

#ifdef _DEBUG
#include <crtdbg.h>
#endif

#include <exception>

// An uncaught exception ends in abort(), and in a Debug build abort() raises a modal
// dialog: the suite stops with "abort() has been called" and no word about which
// check did it. Say what was thrown, and which test it was thrown in, instead - and
// do not stop for a click.
static void reportTerminate() {
    std::fprintf(stderr, "UNCAUGHT EXCEPTION in [%s] after %d checks:", currentTest(),
                 checkCount());
    if (const std::exception_ptr e = std::current_exception()) {
        try {
            std::rethrow_exception(e);
        } catch (const std::exception& ex) {
            std::fprintf(stderr, " %s\n", ex.what());
        } catch (...) {
            std::fputs(" not a std::exception\n", stderr);
        }
    } else {
        std::fputs(" none in flight\n", stderr);
    }
    std::fflush(stderr);
    std::exit(3);
}

int main() {
    // Unbuffered: a crash mid-suite must still show the checks that ran.
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::set_terminate(reportTerminate);
#ifdef _DEBUG
    // A CRT assertion would otherwise raise a modal dialog and the suite would
    // just stop with no explanation (exit code 3).
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    // Same for abort()'s own dialog, which is what an uncaught exception reaches.
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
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
    tests_settings_pages();
    tests_grid_scroll();
    tests_split_files();
    tests_split_encode();

    std::printf("\n%d checks, %d failures\n", checkCount(), failureCount());
    return failureCount() == 0 ? 0 : 1;
}
