#pragma once
// How the grid shares its width between its columns and a sideways scroll bar.
//
// The columns are the user's: a dragged width is remembered per tab and column and
// comes back at the next start. Until 0.16 the grid had no sideways scroll at all,
// which forced two things that both made the wide columns useless: a column could
// only grow into the room the window happened to have (widening `file_path` ate the
// other columns until they ran out), and widths saved in a wide window were scaled
// back to fit a narrow one, so a long path could never be read in one piece. The
// answer here is the ordinary one - the columns keep the widths they were given and
// the view scrolls sideways - and the arithmetic is kept out of the widget, in this
// header, so it can be checked without opening a window.
#include "gui/Theme.h"

#include <algorithm>

namespace mo {

// The scroll thumb track: 10 px along the right edge for the rows and, when the
// columns do not fit, 10 px along the bottom edge for the columns. The vertical
// track's room is always subtracted from the column area, whether or not a thumb
// is drawn there: a column layout that shifted every time a job added enough rows
// to need one would be unreadable.
constexpr int kGridTrack = 10;
// The narrowest a column may be dragged, and the widest it may become. The ceiling
// is what a sideways scroll can reach in practice - the longest path this program
// can hold is a few hundred characters - and it keeps one stray drag from turning
// the scroll range into thousands of pixels.
constexpr int kGridMinColumnWidth = 44;
constexpr int kGridMaxColumnWidth = 2400;
// The shortest thumb either bar may draw. A 2,400 px column in a 1,000 px view
// would otherwise give a thumb a few pixels wide and nothing to grab.
constexpr int kGridMinThumb = 24;
// The most the view moves sideways for one mouse message while a border is dragged
// past the edge of the view. It bounds the feedback loop (scrolling widens the
// dragged column, which widens the scroll range) so a column grows at a usable rate
// instead of running away between two mouse messages.
constexpr int kGridEdgeScrollStep = 10;
// One wheel notch on the sideways bar.
constexpr int kGridWheelStep = 80;

// The room the columns are drawn in: the grid's width less the vertical track.
inline int gridColumnAreaWidth(int gridWidth) {
    return std::max(0, gridWidth - kGridTrack);
}

// ---------------------------------------------------------------------------
// The pinned check column
//
// The check box column does not scroll: it keeps its own strip at the left edge of
// the grid and the data columns slide behind it. That is only true of the drawing,
// which is why it used to be untrue on screen - the cells were drawn from their
// scrolled left edge with nothing cutting them off, so a column scrolled to the left
// wrote its last characters across the boxes and the boxes vanished. These three
// answers are what the draw pass clips and skips by.

// The x the scrolling columns are clipped to: the right edge of the pinned strip.
inline int gridPinRight(int gridX, int checkWidth) { return gridX + checkWidth; }

// The width a scrolled column is drawn in: the grid, less the pinned strip and the
// vertical track.
inline int gridScrollAreaWidth(int gridWidth, int checkWidth) {
    return std::max(0, gridWidth - checkWidth - kGridTrack);
}

// Is any part of the column that starts at `left` worth drawing? A column scrolled
// out to the left of the pinned strip, or off the right edge of the view, is not -
// and anything that is partly in view is drawn from its own left and cut by the clip,
// which is what makes it read as sliding under the pinned column.
inline bool gridColumnShows(int left, int width, int pinRight, int areaRight) {
    return left < areaRight && left + width > pinRight;
}

// Do the columns need the sideways bar?
inline bool gridNeedsXScroll(int areaWidth, int listWidth) {
    return listWidth > areaWidth;
}

// Is the point inside this rect? Half-open on both edges, which is how every hit
// test here works: a thumb and the track beside it must not both claim the pixel
// between them, or a click there starts two gestures and finishes neither.
inline bool gridPointInRect(POINT p, int x, int y, int width, int height) {
    return p.x >= x && p.x < x + width && p.y >= y && p.y < y + height;
}

// The rows' part of the grid - what is left of the height once the header row and,
// when there is a sideways bar, its track are off the bottom.
inline int gridBodyHeight(int gridHeight, bool xScrolling) {
    return std::max(0, gridHeight - Theme::kHeaderRowHeight -
                           (xScrolling ? kGridTrack : 0));
}

// How far the view may scroll: the part of the column list the area cannot show.
inline int gridMaxScrollX(int areaWidth, int listWidth) {
    return std::max(0, listWidth - areaWidth);
}

inline int gridClampScrollX(int areaWidth, int listWidth, int scrollX) {
    return std::clamp(scrollX, 0, gridMaxScrollX(areaWidth, listWidth));
}

// The sideways thumb: as much of the track as the area is of the whole list, and
// along the track as far as the scroll is through the range.
inline int gridThumbWidth(int areaWidth, int listWidth, int trackWidth) {
    if (trackWidth <= 0 || listWidth <= 0) return std::max(0, trackWidth);
    if (!gridNeedsXScroll(areaWidth, listWidth)) return trackWidth;
    return std::max(kGridMinThumb, static_cast<int>(trackWidth *
                                                     (double(areaWidth) / double(listWidth))));
}
inline int gridThumbLeft(int areaWidth, int listWidth, int trackX, int trackWidth,
                         int thumbWidth, int scrollX) {
    const int range = gridMaxScrollX(areaWidth, listWidth);
    const int room = std::max(0, trackWidth - thumbWidth);
    if (range <= 0 || room <= 0) return trackX;
    return trackX + static_cast<int>((double(scrollX) / double(range)) * room + 0.5);
}

// How far the view has to move sideways to keep a dragged column's border inside
// it: the amount by which that border has been pulled past the right edge of the
// view. The pointer cannot leave the window, so without this a border stopped at the
// edge and the column stopped with it, and no column could be wider than a window.
inline int gridBorderScrollWant(int borderX, int areaRight) {
    return std::max(0, borderX - areaRight);
}

// The width a column takes from a border drag. `scrolledDuringDrag` is how far the
// view moved sideways while this drag was running: the pointer stayed where it was
// but the content slid left under it, and the column gained exactly that width.
inline int gridDraggedWidth(int startWidth, int pointerX, int startPointerX,
                            int scrolledDuringDrag, int cap) {
    const int want = startWidth + (pointerX - startPointerX) + scrolledDuringDrag;
    const int ceiling = std::max(kGridMinColumnWidth, cap);
    return std::clamp(want, kGridMinColumnWidth, ceiling);
}

// ---------------------------------------------------------------------------
// The rows' bar: the thumb down the right edge.
//
// Same arithmetic as the sideways bar, and as of 0.19 the same three gestures:
// drag the thumb, click the track beside it to page, and turn the wheel. The
// middle one used to be missing, which made the track look like part of the
// scrollbar and behave like part of the grid - a click below the thumb selected
// whatever row was behind it instead of moving the view. The arithmetic lives
// here because the thumb's shape and the page step both have to agree with what
// is drawn, and a window cannot be opened in a test.

// How far the view may scroll down: the rows it cannot show.
inline int gridMaxScrollY(int rows, int visibleRows) {
    return std::max(0, rows - visibleRows);
}

// The thumb is as much of the track as the visible rows are of all of them.
inline int gridVThumbHeight(int trackHeight, int rows, int visibleRows) {
    if (trackHeight <= 0) return 0;
    if (rows <= visibleRows) return trackHeight;
    return std::max(kGridMinThumb,
                    static_cast<int>(trackHeight * (double(visibleRows) / double(rows))));
}

// ... and it sits along the track as far down as the first visible row is
// through the scroll range.
inline int gridVThumbTop(int trackY, int trackHeight, int thumbHeight, int firstVisible,
                         int rows, int visibleRows) {
    const int range = gridMaxScrollY(rows, visibleRows);
    const int room = std::max(0, trackHeight - thumbHeight);
    if (range <= 0 || room <= 0) return trackY;
    return trackY + static_cast<int>((double(firstVisible) / double(range)) * room + 0.5);
}

// Dragging the thumb `thumbTopInTrack` px down its track shows rows starting at...
inline int gridVFirstFromThumb(int trackHeight, int thumbHeight, int thumbTopInTrack,
                               int rows, int visibleRows) {
    const int range = gridMaxScrollY(rows, visibleRows);
    const int room = std::max(0, trackHeight - thumbHeight);
    if (range <= 0 || room <= 0) return 0;
    const int offset = std::clamp(thumbTopInTrack, 0, room);
    return static_cast<int>((double(offset) / double(room)) * range + 0.5);
}

// A click on the track moves the view most of a screen that way: most, so some
// rows stay in sight and the place you were reading is not lost between clicks.
inline int gridVPageStep(int visibleRows) {
    return std::max(1, visibleRows * 3 / 4);
}

// ... and never past the last page, which is what lets a page click land on the
// bottom row instead of leaving a screen of nothing above it.
inline int gridVPageFirst(int firstVisible, int rows, int visibleRows, bool backward) {
    const int target = firstVisible + (backward ? -gridVPageStep(visibleRows)
                                                : gridVPageStep(visibleRows));
    return std::clamp(target, 0, gridMaxScrollY(rows, visibleRows));
}

} // namespace mo
