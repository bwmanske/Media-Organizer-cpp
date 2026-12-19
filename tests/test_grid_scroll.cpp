// tests/test_grid_scroll.cpp - the grid's sideways scroll, the geometry of its
// rows' bar, and the words it draws its column headers with.
//
// The grid used to have none: a column could only grow into the room the window
// happened to have, and widths saved in a wide window were scaled back to fit a
// narrow one, so a `file_path` column could never be wide enough to read a path in
// one piece. The columns keep the widths they were given and the view scrolls
// sideways instead, and gui/GridScroll.h holds that arithmetic so it can be checked
// here without opening a window. The rows' bar (0.19) is the same arithmetic
// turned through a right angle: a thumb that is a fraction of its track, and a
// track whose area beside the thumb pages the view.
#include "harness.h"
#include "core/ReportColumns.h"
#include "gui/ColumnTitles.h"
#include "gui/GridScroll.h"

#include <algorithm>

using namespace mo;

namespace {

// One border drag, stepping through the same four moves Grid::dragColumnTo makes:
// scroll for a border that has left the view, the width the pointer asks for, the
// view brought back inside the list, and the width recomputed from where the view
// ended up. `other` is the pinned check column plus every column left of the one
// being dragged, and x=0 is the grid's left edge.
struct Drag {
    int area, other, start, startX;
    int scroll0 = 0, scrollX = 0, width, listW;

    Drag(int areaW, int otherW, int startW)
        : area(areaW), other(otherW), start(startW), startX(otherW + startW),
          width(startW), listW(otherW + startW) {}

    int border() const { return other - scrollX + width; }   // on screen

    void step(int pointerX) {
        const int move = std::min(kGridEdgeScrollStep,
                                  gridBorderScrollWant(border(), area));
        if (move > 0) scrollX = gridClampScrollX(area, listW, scrollX + move);
        apply(pointerX);
        const int before = scrollX;
        scrollX = gridClampScrollX(area, listW, scrollX);
        if (scrollX != before) apply(pointerX);
    }

  private:
    void apply(int pointerX) {
        width = gridDraggedWidth(start, pointerX, startX, scrollX - scroll0,
                                 kGridMaxColumnWidth);
        listW = other + width;
    }
};

} // namespace

static void t_the_area_and_the_bar() {
    BEGIN_TEST("grid: what the columns are drawn in");
    // The vertical thumb track's 10 px are kept whether or not a thumb is drawn: a
    // column layout that moved when a job added enough rows for a bar would be
    // unreadable.
    CHECK(gridColumnAreaWidth(1000) == 990);
    CHECK(gridColumnAreaWidth(kGridTrack) == 0);
    CHECK(gridColumnAreaWidth(4) == 0);          // never negative
    // Equal is not an overflow; one pixel more is.
    CHECK(!gridNeedsXScroll(990, 990));
    CHECK(gridNeedsXScroll(990, 991));
    CHECK(!gridNeedsXScroll(0, 0));
    // The bar costs the rows a track along the bottom, and a short grid still has a
    // body of its own rather than a negative one.
    CHECK(gridBodyHeight(300, false) == 300 - Theme::kHeaderRowHeight);
    CHECK(gridBodyHeight(300, true) == 300 - Theme::kHeaderRowHeight - kGridTrack);
    CHECK(gridBodyHeight(10, true) == 0);
    // visibleRows() divides by the body height, so the bar can never take it to zero.
    CHECK(gridBodyHeight(Theme::kHeaderRowHeight + kGridTrack, true) == 0);
}

static void t_the_scroll_range() {
    BEGIN_TEST("grid: how far the view may scroll");
    CHECK(gridMaxScrollX(800, 800) == 0);
    CHECK(gridMaxScrollX(800, 1300) == 500);
    CHECK(gridMaxScrollX(800, 100) == 0);        // a list narrower than the view
    CHECK(gridClampScrollX(800, 1300, -5) == 0);
    CHECK(gridClampScrollX(800, 1300, 500) == 500);
    CHECK(gridClampScrollX(800, 1300, 9999) == 500);
    // A column widened by a drag and a window narrowed by the user both move this
    // bound, and the view can never be left outside it.
    CHECK(gridClampScrollX(800, 810, 800) == 10);
    CHECK(gridMaxScrollX(400, 2400) == 2000);
    // What a drag asks for: how far past the right edge of the view a border has
    // been pulled. Inside the view it asks for nothing.
    CHECK(gridBorderScrollWant(700, 800) == 0);
    CHECK(gridBorderScrollWant(800, 800) == 0);
    CHECK(gridBorderScrollWant(810, 800) == 10);
}

static void t_the_thumb() {
    BEGIN_TEST("grid: the sideways thumb");
    // As much of the track as the view is of the list.
    CHECK(gridThumbWidth(800, 800, 1000) == 1000);   // no overflow: the whole track
    CHECK(gridThumbWidth(800, 1600, 1000) == 500);
    CHECK(gridThumbWidth(800, 2400, 1000) == 333);
    // ... and never so thin that there is nothing to grab.
    CHECK(gridThumbWidth(800, 100000, 1000) == kGridMinThumb);
    CHECK(gridThumbWidth(800, 2400, 10) >= 0);       // a track narrower than the thumb
    CHECK(gridThumbWidth(800, 2400, 0) == 0);

    // Along the track as far as the scroll is through the range.
    const int w = gridThumbWidth(800, 1600, 1000);   // 500, so 500 px of travel
    CHECK(gridThumbLeft(800, 1600, 20, 1000, w, 0) == 20);
    CHECK(gridThumbLeft(800, 1600, 20, 1000, w, 400) == 270);   // halfway
    CHECK(gridThumbLeft(800, 1600, 20, 1000, w, 800) == 520);   // the far end
    // No overflow, or no room to move in: the thumb sits at the start of the track.
    CHECK(gridThumbLeft(800, 800, 20, 1000, 1000, 0) == 20);
    CHECK(gridThumbLeft(800, 1600, 20, 100, 500, 800) == 20);
    // A thumb is never drawn outside its track at either end.
    for (int x = 0; x <= 800; x += 25) {
        const int width = gridThumbWidth(800, 2400, 1000);
        const int left = gridThumbLeft(800, 2400, 0, 1000, width, x);
        CHECK(left >= 0);
        CHECK(left + width <= 1000);
    }
}

static void t_dragging_inside_the_window() {
    BEGIN_TEST("grid: a border drag inside the window");
    // Columns exactly filling the view would leave nothing to drag, so start 100 px
    // short of it: view 800, other columns 224, the dragged column 476.
    Drag d(800, 224, 476);
    CHECK(d.border() == 700);
    for (int x = 710; x <= 800; x += 10) {
        d.step(x);
        CHECK(d.border() == x);                     // the border is under the pointer
        CHECK(d.width == 476 + (x - 700));          // and grew by exactly what it moved
        CHECK(d.scrollX == 0);                      // nothing overflows yet
        CHECK(!gridNeedsXScroll(d.area, d.listW));
    }
    CHECK(d.width == 576);
    CHECK(d.listW == 800);                          // the view is exactly full
    CHECK(d.border() == 800);
    // Shrinking by the same amount comes straight back, with nothing left over.
    for (int x = 790; x >= 700; x -= 10) d.step(x);
    CHECK(d.width == 476);
    CHECK(d.scrollX == 0);
    CHECK(d.border() == 700);
}

static void t_growing_past_the_right_edge() {
    BEGIN_TEST("grid: a column dragged past the edge of the window");
    // This is the whole complaint: the border stopped when it reached the right side
    // of the grid, because the pointer cannot leave the window. The view scrolls
    // instead, and every pixel it scrolls is a pixel the column gains.
    Drag d(800, 224, 476);
    for (int x = 710; x <= 800; x += 10) d.step(x);
    CHECK(d.width == 576);
    CHECK(d.listW == 800);

    // Parked 10 px past the right edge of the view: the border sticks there and the
    // column keeps growing, at most kGridEdgeScrollStep per message.
    int previous = d.width;
    for (int msg = 0; msg < 20; ++msg) {
        d.step(810);
        const int grew = d.width - previous;
        CHECK(grew >= 0);
        CHECK(grew <= kGridEdgeScrollStep);
        CHECK(d.border() == 810);                   // still pinned under the pointer
        CHECK(d.scrollX <= gridMaxScrollX(d.area, d.listW));
        CHECK(d.scrollX > 0 || msg == 0);           // the view starts moving at once
        previous = d.width;
    }
    // A column wider than the entire view, which is what the bar is for.
    CHECK(d.width == 776);
    CHECK(d.width > d.area - d.other);
    CHECK(d.listW == 1000);
    CHECK(gridNeedsXScroll(d.area, d.listW));
    CHECK(gridMaxScrollX(d.area, d.listW) == 200);
    CHECK(d.scrollX == 190);                        // the view keeps up but never runs ahead

    // And it comes back with no drift: dragging the border to the place it was
    // grabbed leaves the column exactly as wide as it started.
    previous = d.width;
    for (int x = 800; x >= 700; x -= 10) {
        d.step(x);
        // The border was outside the view when this began, so the first step only
        // brings the view up to it; from there the column narrows every message.
        CHECK(d.width <= previous);
        CHECK(d.border() == x);                     // the border never lags the pointer
        CHECK(d.scrollX >= 0);
        previous = d.width;
    }
    CHECK(d.width == 476);
    CHECK(d.scrollX == 0);
    CHECK(!gridNeedsXScroll(d.area, d.listW));
}

static void t_the_width_limits() {
    BEGIN_TEST("grid: the floor and the ceiling on a column");
    CHECK(gridDraggedWidth(200, 100, 100, 0, 40) == kGridMinColumnWidth);  // the floor
    CHECK(gridDraggedWidth(30, 20, 100, 0, kGridMaxColumnWidth) == kGridMinColumnWidth);
    CHECK(gridDraggedWidth(200, 260, 100, 0, kGridMaxColumnWidth) == 360);
    // The double-click that fits a column to its content runs to the cap: a long
    // path is now allowed to be as wide as it is, and the bar scrolls to its end.
    CHECK(gridDraggedWidth(200, 9000, 100, 0, kGridMaxColumnWidth) == kGridMaxColumnWidth);
    CHECK(kGridMaxColumnWidth > 800);   // wider than a window: that is the point
    // A cap below the floor is a mistake, not a way to make a column disappear.
    CHECK(gridDraggedWidth(10, 10, 10, 0, 1) == kGridMinColumnWidth);
    // The scrolled ground counts: the pointer did not move, the content did.
    CHECK(gridDraggedWidth(200, 300, 300, 500, kGridMaxColumnWidth) == 700);
}

static void t_the_column_names() {
    BEGIN_TEST("grid: the words a report column is drawn with");
    // Two exceptions read better as one word than two; everything else is simply
    // un-snake-cased, which is why a job can name a new column and still get an
    // English header.
    CHECK_W(displayColumnName(L"file_path"), L"file");
    CHECK_W(displayColumnName(L"media_type"), L"media type");
    CHECK_W(displayColumnName(L"quarantine_reason"), L"quarantine reason");
    CHECK_W(displayColumnName(L"keep_score"), L"keep score");
    CHECK_W(displayColumnName(L"plex_path"), L"plex path");
    CHECK_W(displayColumnName(L"drive_root"), L"drive root");
    CHECK_W(displayColumnName(L"why"), L"why");
    CHECK_W(displayColumnName(L"cut points"), L"cut points");
    CHECK(displayColumnName(L"").empty());
    // Idempotent: the staged table and a report table can be compared by header,
    // and a header is translated once when a job's table is adopted.
    for (const auto& c : quarantinedFileColumns()) {
        const std::wstring shown = displayColumnName(c);
        CHECK_W(displayColumnName(shown), shown);
        CHECK(shown.find(L'_') == std::wstring::npos);
        CHECK(defaultColumnWidth(shown) >= 44);
    }
    // The sentence column is the wide one; the numbers are not.
    CHECK(defaultColumnWidth(L"quarantine reason") > defaultColumnWidth(L"media type"));
    CHECK(defaultColumnWidth(L"file") > defaultColumnWidth(L"size"));
    CHECK(defaultColumnWidth(L"id") < defaultColumnWidth(L"size"));
    // Both spellings of the path column - the report's and the staged plan's -
    // start out wide enough to read a path.
    CHECK(defaultColumnWidth(displayColumnName(L"file_path")) >= 400);
    CHECK(defaultColumnWidth(L"to") >= 400);
}

static void t_the_rows_bar() {
    BEGIN_TEST("grid: the rows' thumb, and the track beside it");
    const int trackY = 30, trackH = 300;
    // A thumb as tall as its track means nothing to scroll: the rows fit.
    CHECK(gridVThumbHeight(trackH, 10, 20) == trackH);
    CHECK(gridVThumbHeight(trackH, 20, 20) == trackH);
    CHECK(gridVThumbHeight(0, 500, 20) == 0);
    // Proportional otherwise, and never so small that there is nothing to grab.
    CHECK(gridVThumbHeight(trackH, 300, 30) == 30);
    CHECK(gridVThumbHeight(trackH, 100000, 30) == kGridMinThumb);
    CHECK(gridMaxScrollY(10, 20) == 0);
    CHECK(gridMaxScrollY(300, 30) == 270);

    // The thumb stays inside its track at both ends and in between, for a spread
    // of file sizes and scroll positions. (Sampled rather than exhaustive: the
    // point is the shape of the curve, and a sweep of every row index would add
    // twenty thousand checks to the suite to say it.)
    for (int rows : {21, 30, 300, 5000}) {
        const int visible = 20;
        const int thumbH = gridVThumbHeight(trackH, rows, visible);
        CHECK(thumbH >= kGridMinThumb);
        CHECK(thumbH <= trackH);
        int lastTop = -1;
        const int range = gridMaxScrollY(rows, visible);
        for (int step = 0; step <= 12; ++step) {
            const int first = range * step / 12;
            const int top = gridVThumbTop(trackY, trackH, thumbH, first, rows, visible);
            CHECK(top >= trackY);
            CHECK(top + thumbH <= trackY + trackH);
            CHECK(top >= lastTop);   // scrolling down never moves the thumb up
            lastTop = top;
        }
        // The bottom of the track is the last page, and the top is the first.
        CHECK(gridVThumbTop(trackY, trackH, thumbH, gridMaxScrollY(rows, visible), rows,
                            visible) == trackY + trackH - thumbH);
        CHECK(gridVThumbTop(trackY, trackH, thumbH, 0, rows, visible) == trackY);
        // Grabbing the thumb at the bottom of its track shows the last page: the
        // thumb and the view agree at both ends, not just in the middle.
        CHECK(gridVFirstFromThumb(trackH, thumbH, 0, rows, visible) == 0);
        CHECK(gridVFirstFromThumb(trackH, thumbH, trackH - thumbH, rows, visible) ==
              gridMaxScrollY(rows, visible));
        // A pointer taken outside the track is clamped, not wrapped.
        CHECK(gridVFirstFromThumb(trackH, thumbH, -40, rows, visible) == 0);
        CHECK(gridVFirstFromThumb(trackH, thumbH, trackH + 40, rows, visible) ==
              gridMaxScrollY(rows, visible));
    }

    // Clicking the track pages by most of a screen, so some rows stay in sight;
    // and repeated page clicks walk to the end without overshooting into blanks.
    CHECK(gridVPageStep(20) == 15);
    CHECK(gridVPageStep(1) == 1);
    CHECK(gridVPageStep(0) == 1);
    int first = 0;
    const int rows = 100, visible = 20;
    for (int i = 0; i < 20; ++i) first = gridVPageFirst(first, rows, visible, false);
    CHECK(first == gridMaxScrollY(rows, visible));
    CHECK(gridVPageFirst(0, rows, visible, true) == 0);
    CHECK(gridVPageFirst(5, rows, visible, true) == 0);   // never below the top
    CHECK(gridVPageFirst(90, rows, visible, true) == 90 - gridVPageStep(visible));
    CHECK(gridVPageFirst(95, rows, visible, true) == gridMaxScrollY(rows, visible));

    // Half-open edges: the pixel between the thumb and the track beside it belongs
    // to exactly one of them, so a click there cannot start two gestures.
    CHECK(gridPointInRect(POINT{5, 10}, 0, 10, 10, 10));
    CHECK(!gridPointInRect(POINT{5, 20}, 0, 10, 10, 10));
    CHECK(!gridPointInRect(POINT{10, 15}, 0, 10, 10, 10));
    CHECK(gridPointInRect(POINT{9, 19}, 0, 10, 10, 10));
}

// The check column is pinned: it keeps its own strip at the left of the grid and the
// data columns are drawn - and cut off - to the right of it. This is the arithmetic
// the draw pass clips by, which is the part that used to be missing: a column scrolled
// to the left carried on drawing into the strip and covered the check boxes.
static void t_the_pinned_check_column() {
    BEGIN_TEST("grid: the pinned check column keeps its own space");
    const int gridX = 100, check = 24;
    CHECK(gridPinRight(gridX, check) == gridX + check);
    // A tab with no check column has no strip: the columns start at the grid's edge.
    CHECK(gridPinRight(gridX, 0) == gridX);

    // The strip and the scrolling area divide the grid's width, with the vertical
    // track's room left as always: the pinned column takes its room out of the
    // columns' area rather than being drawn on top of it at one width and not another.
    for (const int w : {200, 400, 700, 964, 1400}) {
        CHECK(gridScrollAreaWidth(w, check) + check + kGridTrack == w);
        CHECK(gridScrollAreaWidth(w, 0) == gridColumnAreaWidth(w));
        CHECK(gridScrollAreaWidth(w, check) == gridColumnAreaWidth(w) - check);
    }

    // Sweeping a 900 px column across a 964 px view: the column is asked about at
    // every scroll, and the answer is what is drawn - a column that has gone wholly
    // past the pinned edge stops, a column part past it is drawn and cut there.
    const int gridW = 964;
    const int pinRight = gridPinRight(gridX, check);
    const int areaRight = gridX + gridColumnAreaWidth(gridW);
    for (int scroll = 0; scroll <= 1400; scroll += 20) {
        const int left = gridX + check - scroll;      // where columnLeft(0) is
        const bool shows = gridColumnShows(left, 900, pinRight, areaRight);
        CHECK(shows == (left < areaRight && left + 900 > pinRight));
        if (left + 900 <= pinRight) CHECK(!shows);    // scrolled out behind the strip
        if (left >= areaRight) CHECK(!shows);         // scrolled out to the right
    }
    // The area the clip leaves is exactly the room between the strip and the end of
    // the columns' area - which is what the pinned column costs, once, at any scroll.
    CHECK(gridScrollAreaWidth(gridW, check) == areaRight - pinRight);
    // The two edges of that question, exactly.
    CHECK(!gridColumnShows(pinRight - 900, 900, pinRight, areaRight));   // ends on it
    CHECK(gridColumnShows(pinRight - 899, 900, pinRight, areaRight));    // one px in
    CHECK(gridColumnShows(pinRight, 900, pinRight, areaRight));          // starts on it
    CHECK(!gridColumnShows(areaRight, 900, pinRight, areaRight));
    CHECK(gridColumnShows(areaRight - 1, 1, pinRight, areaRight));
    // A zero-width column is nowhere.
    CHECK(!gridColumnShows(pinRight, 0, pinRight, areaRight));
}

void tests_grid_scroll() {
    t_the_area_and_the_bar();
    t_the_scroll_range();
    t_the_thumb();
    t_dragging_inside_the_window();
    t_growing_past_the_right_edge();
    t_the_width_limits();
    t_the_column_names();
    t_the_pinned_check_column();
    t_the_rows_bar();
}
