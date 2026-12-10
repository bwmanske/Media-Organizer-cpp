// tests/test_logview.cpp - the activity log's row window.
//
// The log pane had a bug where, once it filled up, the oldest line was drawn above
// the panel - across the divider and into the grid - while a blank row sat unused at
// the panel's bottom edge: the draw pass and the scroll clamp had each counted the
// rows their own way. `LogView` now answers both questions from the same place, so
// the arithmetic can be checked here even though only the GUI draws it.
#include "harness.h"
#include "gui/Widgets.h"

namespace {

// The y of the topmost row that `draw` would paint, given the current window.
int topOfDrawnRows(const mo::LogView& lv) {
    const int rows = lv.windowEnd() - lv.windowStart();
    return lv.rowBottom() - rows * mo::LogView::kLineHeight;
}

mo::LogView panelAt(int height) {
    mo::LogView lv;
    // The pane as the window lays it out: full width, its lower edge just above the
    // status bar. Only the height matters here.
    lv.rc = mo::gp::Rect(0, 632, 1384, height);
    return lv;
}

void fill(mo::LogView& lv, int n) {
    for (int i = 0; i < n; ++i)
        lv.append(1, L"line " + std::to_wstring(i));
}

} // namespace

void tests_logview() {
    BEGIN_TEST("logview");

    // A line is 18 px (Theme::kRowHeight - 4), so the default 130 px pane - which
    // loses a pixel to its top border - holds seven rows.
    mo::LogView lv = panelAt(129);
    CHECK(lv.visibleLines() == 7);
    CHECK(mo::LogView::kLineHeight == 18);

    // Nothing to show: no rows at all, so no blank row is invented either.
    CHECK(lv.windowStart() == 0);
    CHECK(lv.windowEnd() == 0);

    // Fewer lines than rows: they sit at the bottom, flush with the panel's lower
    // edge, and the empty space is left at the top, where a log is read from.
    fill(lv, 3);
    CHECK(lv.windowStart() == 0);
    CHECK(lv.windowEnd() == 3);
    CHECK(lv.rowBottom() == 632 + 129);
    CHECK(topOfDrawnRows(lv) >= lv.rc.Y);

    // More lines than rows: the newest seven are shown, and those seven rows fit
    // between the top border and the bottom edge. This is the invariant that broke -
    // the old loop started a row-height above the bottom edge and still drew seven
    // rows, so the eighth row's worth of text landed on top of the grid.
    lv = panelAt(129);
    fill(lv, 11);
    CHECK(lv.windowStart() == 4);
    CHECK(lv.windowEnd() == 11);
    CHECK(topOfDrawnRows(lv) == 632 + 129 - 7 * 18);
    CHECK(topOfDrawnRows(lv) >= lv.rc.Y);

    // Wheel up looks back through older lines, three lines to a notch.
    lv.scrollDelta(1);
    CHECK(lv.scrollBack == 3);
    CHECK(lv.windowStart() == 1);
    CHECK(lv.windowEnd() == 8);

    // And it stops at the oldest line that can be shown: the bottom row is always a
    // line of text, never the blank row scrolling by.
    lv.scrollDelta(10);
    CHECK(lv.scrollBack == 11 - 7);
    CHECK(lv.windowStart() == 0);
    CHECK(lv.windowEnd() == 7);
    CHECK(topOfDrawnRows(lv) == 632 + 129 - 7 * 18);
    lv.scrollDelta(100);
    CHECK(lv.scrollBack == 4);

    // Wheel back down returns to the newest line; a new line jumps there too.
    lv.scrollDelta(-10);
    CHECK(lv.scrollBack == 0);
    CHECK(lv.windowEnd() == 11);
    lv.scrollDelta(2);
    CHECK(lv.scrollBack == 11 - 7); // four is as far back as eleven lines go
    lv.append(1, L"Sorted by media_type (A-Z)");
    CHECK(lv.scrollBack == 0);
    CHECK(lv.windowEnd() == 12);

    // The pane dragged to its 60 px floor: three rows, and eleven lines still fit
    // inside the panel.
    mo::LogView short1 = panelAt(60);
    fill(short1, 11);
    CHECK(short1.visibleLines() == 3);
    CHECK(short1.windowStart() == 8);
    CHECK(short1.windowEnd() == 11);
    CHECK(topOfDrawnRows(short1) >= short1.rc.Y);
    short1.scrollDelta(5);
    CHECK(short1.windowStart() == 0);
    CHECK(short1.windowEnd() == 3);
    CHECK(topOfDrawnRows(short1) >= short1.rc.Y);

    // The other extreme: the pane stretched the height of the window. It shows every
    // line and keeps its blank space at the top.
    mo::LogView tall = panelAt(554);
    fill(tall, 11);
    CHECK(tall.visibleLines() == 30);
    CHECK(tall.windowStart() == 0);
    CHECK(tall.windowEnd() == 11);
    tall.scrollDelta(1);
    CHECK(tall.scrollBack == 0); // nothing older to show

    // Panel heights between the floor and the ceiling, line counts either side of
    // the number that fills a pane, and scroll positions forward and back: the rows
    // that get drawn must always fit under the top border and must always reach the
    // bottom edge.
    const int heights[] = {60, 78, 129, 200, 300, 554};
    const int counts[] = {0, 1, 3, 6, 7, 8, 11, 12, 40};
    for (int h : heights) {
        for (int n : counts) {
            mo::LogView p = panelAt(h);
            fill(p, n);
            for (int notch = -4; notch <= 4; ++notch) {
                p.scrollDelta(notch);
                const int rows = p.windowEnd() - p.windowStart();
                CHECK(rows <= p.visibleLines());
                CHECK(rows <= (int)p.lines.size());
                CHECK(p.windowEnd() + p.scrollBack == (int)p.lines.size());
                CHECK(topOfDrawnRows(p) >= p.rc.Y);            // never over the top
                CHECK(p.rowBottom() == p.rc.Y + p.rc.Height);  // never above the bottom
            }
        }
    }

    // The buffer stays bounded, so a long run cannot grow the pane's memory.
    mo::LogView big = panelAt(129);
    for (int i = 0; i < 3100; ++i) big.append(0, L"x");
    CHECK(big.lines.size() <= 3000);
    CHECK(big.windowEnd() == (int)big.lines.size());
}
