// tests/test_main.cpp - unit test entry point (CTest target: unit_tests)
#include "harness.h"

int main() {
    std::printf("Media Organizer unit tests\n");
    tests_util();
    tests_textmatch();
    tests_nameparse();
    tests_path();
    tests_hash();
    tests_db();
    tests_fileops();
    tests_scoring();
    tests_config();
    tests_quarantine();
    tests_tvdb();

    std::printf("\n%d checks, %d failures\n", checkCount(), failureCount());
    return failureCount() == 0 ? 0 : 1;
}
