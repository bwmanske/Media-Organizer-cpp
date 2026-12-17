#pragma once
// Custom-drawn widgets for the main window. All widgets are painted by the
// owner window into one double-buffered Graphics; they receive input through
// hit-test helpers the owner dispatches from its WndProc.
#include <algorithm>
#include <deque>
#include <string>
#include <vector>

#include "gui/GridScroll.h"
#include "gui/Theme.h"

namespace mo {

struct Button {
    enum Icon { kIconNone = 0, kIconPencil = 1 };

    gp::Rect rc{0, 0, 0, 0};
    std::wstring label;
    int id = 0;
    bool enabled = true;
    bool primary = false;
    bool danger = false;
    int icon = kIconNone; // drawn instead of the label (see draw)

    bool contains(POINT p) const {
        return p.x >= rc.X && p.x < rc.X + rc.Width && p.y >= rc.Y &&
               p.y < rc.Y + rc.Height;
    }
    void draw(gp::Graphics& g, POINT mouse) const;
};

struct CheckBox {
    gp::Rect rc{0, 0, 0, 0};
    std::wstring label;
    bool* state = nullptr;
    int id = 0;

    bool contains(POINT p) const {
        return p.x >= rc.X && p.x < rc.X + rc.Width && p.y >= rc.Y &&
               p.y < rc.Y + rc.Height;
    }
    void draw(gp::Graphics& g, POINT mouse) const;
};

// Virtual list grid: fixed columns, string cells, optional leading checkbox
// column, single selection, wheel + scrollbar scrolling. The columns are wider
// than the window if the user made them so: the check column stays pinned at the
// left, the data columns slide under the vertical track, and a sideways thumb
// along the bottom moves the view. See gui/GridScroll.h for the arithmetic.
struct Grid {
    struct Column {
        std::wstring title;
        int width = 100;
    };
    std::vector<Column> columns;
    std::vector<std::vector<std::wstring>> rows;
    std::vector<char> checked; // parallel to rows
    // Parallel to rows: a dimmed row is drawn struck through. The plan tabs use
    // it for a change the user excluded (0.8), so a withdrawn proposal is still
    // visible instead of silently disappearing.
    std::vector<char> dimmed;
    bool showCheck = true;
    int sel = -1;
    int firstVisible = 0;      // top row index
    int scrollX = 0;           // px the columns are scrolled sideways
    bool draggingThumb = false;
    bool draggingHThumb = false;
    int dragOffset = 0;
    int hDragOffset = 0;
    gp::Rect rc{0, 0, 0, 0};   // outer rect assigned by the owner

    // Header interaction. A column header is clickable: the owner re-orders its
    // rows on the sorted column and flips the order on the next click. The
    // border between two headers drags the left column's width; the owner keeps
    // that width. sortCol/sortAsc are only state - the widget draws the marker,
    // the owner does the re-ordering (it owns the row order).
    int sortCol = -1;          // -1 = however the owner built the rows
    bool sortAsc = true;
    bool draggingCol = false;
    int dragCol = -1;
    int dragStartX = 0;
    int dragStartWidth = 0;
    // How far the view was scrolled when this border drag began. A column's width
    // comes from where the pointer is *and* from the ground the view covered while
    // the drag was running - the pointer cannot leave the window, so a border taken
    // to the edge of the view keeps widening the column only because the content
    // slides under it. scrollX itself is the only record of that ground, which is
    // why the width is always recomputed from it rather than accumulated.
    int dragStartScroll = 0;

    void setRows(std::vector<std::vector<std::wstring>> newRows) {
        rows = std::move(newRows);
        checked.assign(rows.size(), 0);
        dimmed.assign(rows.size(), 0);
        sel = -1;
        firstVisible = 0;
    }
    // Dim (struck-through) rows must be marked after setRows, which clears them.
    void setDimmed(std::vector<char> flags) {
        dimmed.assign(rows.size(), 0);
        for (size_t i = 0; i < dimmed.size() && i < flags.size(); ++i)
            dimmed[i] = flags[i];
    }
    int checkWidth() const { return showCheck ? 24 : 0; }
    // The sideways bar costs the rows a track along the bottom of the grid.
    int bodyHeight() const { return gridBodyHeight(rc.Height, needsXScroll()); }
    int visibleRows() const { return std::max(1, bodyHeight() / Theme::kRowHeight); }
    int lastVisible() const { return std::min((int)rows.size(), firstVisible + visibleRows()); }
    int listWidth() const {
        int w = checkWidth();
        for (const auto& c : columns) w += c.width;
        return w;
    }
    // What the columns are drawn in: the grid less the vertical thumb track, whose
    // room is always kept so the column layout does not move when a bar appears.
    int areaWidth() const { return gridColumnAreaWidth(rc.Width); }
    int areaRight() const { return rc.X + areaWidth(); }
    bool needsXScroll() const { return gridNeedsXScroll(areaWidth(), listWidth()); }
    int maxScrollX() const { return gridMaxScrollX(areaWidth(), listWidth()); }
    void clampScrollX() { scrollX = gridClampScrollX(areaWidth(), listWidth(), scrollX); }
    void scrollXDelta(int dx) {
        scrollX = gridClampScrollX(areaWidth(), listWidth(), scrollX + dx);
    }
    // Screen x of a column's left border. The check column is pinned at the left,
    // so only the data columns carry the scroll.
    int columnLeft(int colIdx) const;
    gp::Rect checkRect(int rowIdx) const;
    gp::Rect cellRect(int rowIdx, int colIdx) const;
    // The rows' bar: the thumb down the right edge, and the track it hangs in.
    // Both are hit-tested, because the difference between them is the difference
    // between moving the view and selecting the row that was drawn there.
    bool needsYScroll() const;
    gp::Rect yTrackRect() const;
    gp::Rect thumbRect() const;
    bool thumbContains(POINT p) const;
    bool yTrackContains(POINT p) const;
    void beginThumbDrag(POINT p);
    void dragThumbTo(POINT p);
    void pageScrollY(POINT p);
    // The sideways bar: its track along the bottom edge of the grid and the thumb
    // in it. Both are drawn - and hit-tested - only while needsXScroll() holds.
    gp::Rect xTrackRect() const;
    gp::Rect xThumbRect() const;
    bool xThumbContains(POINT p) const;
    // Grabbing the thumb, and clicking the track beside it, which pages the view by
    // most of a screen toward where the click landed.
    void beginXScrollDrag(POINT p);
    void dragXThumbTo(POINT p);
    void pageXScroll(POINT p);
    // Returns row index for a point inside the body, or -1.
    int rowAt(POINT p) const;
    // Header hit tests. headerColAt answers which column the point sits over in
    // the header band (-1 outside it); edgeColAt answers which column's *right
    // border* the point is grabbing, which is what a resize drag needs. Both work
    // on the scrolled view: a column that has slid off either side is not there.
    int headerColAt(POINT p) const;
    int edgeColAt(POINT p, int slack = 5) const;
    void beginColumnDrag(int col, POINT p);
    // Applies the drag to the column width and returns the new width. A border
    // dragged to the right edge of the view takes the view with it, which is how a
    // column becomes wider than the window.
    int dragColumnTo(POINT p);
    // Non-zero while a width drag has pulled the dragged column's border past the
    // right edge of the view - the amount the view has to scroll to bring it back.
    int edgeScrollWant() const;
    // The widest a column may become. It is no longer the room the grid happens to
    // have - the body scrolls sideways, so one column can hold a whole path - only
    // the cap that keeps the scroll range in hand.
    int maxColumnWidth(int col) const;
    // The longest cell in a column as it would be drawn, never wider than
    // maxColumnWidth - what double-clicking a header border asks for.
    int fitColumnWidth(gp::Graphics& g, const gp::Font& font, int col, int maxRows) const;
    static constexpr int kMinColumnWidth = kGridMinColumnWidth;
    static constexpr int kMaxColumnWidth = kGridMaxColumnWidth;
    static constexpr int kScrollTrack = kGridTrack;   // the thumb track, both ways
    void scrollDelta(int rowsDelta);
    void draw(gp::Graphics& g, POINT mouse, const gp::Font& font, const gp::Font& bold) const;
};

// Scrolling log pane (monospace, level-colored).
struct LogView {
    struct Line {
        int level; // 0 debug, 1 info, 2 warn, 3 error
        std::wstring text;
    };
    std::deque<Line> lines;
    int scrollBack = 0; // 0 = pinned to bottom
    gp::Rect rc{0, 0, 0, 0};

    // One row of log text is this tall; both the draw pass and the scroll clamp
    // need it, and they have to agree or a scroll can leave blank lines at the
    // bottom of the panel.
    static constexpr int kLineHeight = Theme::kRowHeight - 4;
    int visibleLines() const {
        return std::max(1, rc.Height / kLineHeight);
    }
    // Which lines are on screen, and where the newest one sits: [windowStart,
    // windowEnd) drawn upward from rowBottom(). Exposed because the row count that
    // the draw pass fits into the panel is the same count that has to bound the
    // wheel scroll - the bug this guards is the two of them disagreeing, which let
    // the text spill over the top of the panel and left a blank row at its bottom.
    int windowEnd() const { return std::max(0, (int)lines.size() - scrollBack); }
    int windowStart() const { return std::max(0, windowEnd() - visibleLines()); }
    int rowBottom() const { return rc.Y + rc.Height; }
    void append(int level, const std::wstring& text) {
        lines.push_back(Line{level, text});
        if (lines.size() > 3000) lines.erase(lines.begin(), lines.begin() + 500);
        scrollBack = 0;
    }
    void scrollDelta(int notches) {
        // Wheel up (a positive notch) looks further back through the log, and the
        // oldest line that can be shown is the limit: scrolling past it would move
        // the text up and leave the bottom of the panel empty.
        const int maxBack = std::max(0, (int)lines.size() - visibleLines());
        scrollBack = std::clamp(scrollBack + notches * 3, 0, maxBack);
    }
    void draw(gp::Graphics& g, const gp::Font& mono) const;
};

// Horizontal progress bar. It carries what the job reported - the counts, not just
// a percentage - and prints them in the middle of the bar.
struct ProgressBar {
    // `total == 0` means the job does not know how many things there are (a crawl
    // before it has counted the tree), so there is no percentage to print and the
    // label is all the bar can say; `frac < 0` is the same case from the bar's
    // side: nothing to fill it with.
    double frac = -1.0;
    long long done = 0;
    long long total = 0;
    std::wstring label;
    gp::Rect rc{0, 0, 0, 0};

    // "12.34%  -  1234 of 10000 complete", or the counts' absence: a bare
    // percentage when a job has a fraction but no counts, the label when it has
    // neither. Split out because it is the part worth testing.
    std::wstring centerText() const;
    // The same line with the job's phase in front of it ("Planning The Chi S2  -
    // 12.34%  -  364 of 2950 complete"), used when the bar is wide enough.
    std::wstring centerTextWithLabel() const;
    void draw(gp::Graphics& g, const gp::Font& font) const;
};

// Text helpers.
void drawText(gp::Graphics& g, const gp::Rect& rc, const std::wstring& text,
              const gp::Font& font, const gp::Color& color,
              gp::StringAlignment align = gp::StringAlignmentNear,
              bool singleLine = true);
std::wstring fitText(gp::Graphics& g, const std::wstring& text, const gp::Font& font,
                     float maxWidth);
gp::Font* makeFont(gp::Graphics& g, float sizePt, bool bold);

} // namespace mo
