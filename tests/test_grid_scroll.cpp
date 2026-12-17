// tests/test_grid_scroll.cpp - the grid's sideways scroll.
//
// The grid used to have none: a column could only grow into the room the window
// happened to have, and widths saved in a wide window were scaled back to fit a
// narrow one, so a `file_path` column could never be wide enough to read a path in
// one piece. The columns keep the widths they were given and the view scrolls
// sideways instead, and gui/GridScroll.h holds that arithmetic so it can be checked
// here without opening a window.
#include "harness.h"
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

void tests_grid_scroll() {
    t_the_area_and_the_bar();
    t_the_scroll_range();
    t_the_thumb();
    t_dragging_inside_the_window();
    t_growing_past_the_right_edge();
    t_the_width_limits();
}
