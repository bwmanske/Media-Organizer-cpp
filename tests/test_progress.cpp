// tests/test_progress.cpp - what the progress bar prints, and where its numbers
// come from. The bar is GUI-only, but its wording and the fraction behind it are
// arithmetic, and the arithmetic is what the user reads: two decimals, and
// "x of y complete" rather than a bare percentage.
#include "harness.h"
#include "core/Jobs.h"

void tests_progress() {
    BEGIN_TEST("progress");

    // The bar's centre line: the percentage to two decimals, and the counts it
    // came from.
    CHECK_W(mo::formatProgressText(0.125, 1, 8, L""),
            L"12.50%  -  1 of 8 complete");
    CHECK_W(mo::formatProgressText(1.0, 4049, 4049, L""),
            L"100.00%  -  4049 of 4049 complete");
    CHECK_W(mo::formatProgressText(12345.0 / 67588.0, 12345, 67588, L""),
            L"18.27%  -  12345 of 67588 complete");
    CHECK_W(mo::formatProgressText(0.0, 0, 67588, L""),
            L"0.00%  -  0 of 67588 complete");
    // Six decimal places of a big denominator still read as a moving number, which
    // is the point of two decimals: on a 67,000 file scan a whole-number percent
    // sits unchanged for a minute at a time and looks stalled.
    CHECK_W(mo::formatProgressText(1.0 / 67588.0, 1, 67588, L""),
            L"0.00%  -  1 of 67588 complete");
    CHECK_W(mo::formatProgressText(2.0 / 67588.0, 2, 67588, L""),
            L"0.00%  -  2 of 67588 complete");
    CHECK_W(mo::formatProgressText(33780.0 / 67588.0, 33780, 67588, L""),
            L"49.98%  -  33780 of 67588 complete");

    // A count that has walked past a total which changed mid-job still reads 100%.
    CHECK_W(mo::formatProgressText(1.0, 10, 4, L""),
            L"100.00%  -  10 of 4 complete");

    // No counts to print: a fraction on its own, and with neither, the job's label.
    CHECK_W(mo::formatProgressText(0.5, 0, 0, L"ignored"), L"50.00%");
    CHECK_W(mo::formatProgressText(-1.0, 7, 0, L"Starting scan_inventory"),
            L"Starting scan_inventory");
    // Nothing reported yet: no text, so the bar shows that it is working without
    // claiming to know how far along it is.
    CHECK_W(mo::formatProgressText(-1.0, 0, 0, L""), L"");

    // The phase in front of the numbers, for a bar wide enough to show both: TV
    // organize counts series lookups and then files, and the name is what keeps
    // the second "0 of 2950 complete" from looking like a restarted job.
    CHECK_W(mo::formatProgressTextWithLabel(0.5, 5, 10, L"Scanning Q:\\Video"),
            L"Scanning Q:\\Video  -  50.00%  -  5 of 10 complete");
    CHECK_W(mo::formatProgressTextWithLabel(1.0, 481, 481, L"Looking up series on TVDB"),
            L"Looking up series on TVDB  -  100.00%  -  481 of 481 complete");
    // Nothing to put in front, or nothing to put behind: the short line either way.
    CHECK_W(mo::formatProgressTextWithLabel(0.5, 5, 10, L""),
            L"50.00%  -  5 of 10 complete");
    CHECK_W(mo::formatProgressTextWithLabel(-1.0, 7, 0, L"Counting files under Q:\\Video"),
            L"Counting files under Q:\\Video");

    // JobContext::report: the counts are what the job states and the fraction is
    // derived here, so a job cannot disagree with the bar above it.
    mo::JobContext ctx;
    mo::JobProgress got;
    int ticks = 0;
    ctx.progress = [&](const mo::JobProgress& p) { got = p; ++ticks; };

    ctx.report(3, 4, L"three of four");
    CHECK(ticks == 1);
    CHECK(got.done == 3);
    CHECK(got.total == 4);
    CHECK(got.frac > 0.749 && got.frac < 0.751);
    CHECK_W(got.label, L"three of four");

    ctx.report(7, 0, L"counting the tree"); // a crawl with no total
    CHECK(ticks == 2);
    CHECK(got.frac < 0.0);                  // nothing to fill the bar with
    CHECK(got.done == 7);
    CHECK(got.total == 0);

    ctx.report(9, 4);   // overshoot: clamped, not 225%
    CHECK(got.frac == 1.0);
    ctx.report(0, 0);   // an empty job is not a job sitting at 0%
    CHECK(got.frac < 0.0);
    ctx.report(-1, 4);  // an unknown count is not a percentage either
    CHECK(got.frac < 0.0);

    // A context with no callback - how the CLI-less callers and these tests run a
    // job - must survive every report.
    mo::JobContext quiet;
    quiet.report(1, 2, L"nobody listening");
    quiet.report(1, 0);
    CHECK(quiet.progress == nullptr);
}
