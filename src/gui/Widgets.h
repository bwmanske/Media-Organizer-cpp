#pragma once
// Custom-drawn widgets for the main window. All widgets are painted by the
// owner window into one double-buffered Graphics; they receive input through
// hit-test helpers the owner dispatches from its WndProc.
#include <algorithm>
#include <deque>
#include <string>
#include <vector>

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
// column, single selection, wheel + scrollbar scrolling.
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
    bool draggingThumb = false;
    int dragOffset = 0;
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
    int bodyHeight() const { return std::max(0, rc.Height - Theme::kHeaderRowHeight); }
    int visibleRows() const { return std::max(1, bodyHeight() / Theme::kRowHeight); }
    int lastVisible() const { return std::min((int)rows.size(), firstVisible + visibleRows()); }
    int listWidth() const {
        int w = showCheck ? 24 : 0;
        for (const auto& c : columns) w += c.width;
        return w;
    }
    gp::Rect checkRect(int rowIdx) const;
    gp::Rect cellRect(int rowIdx, int colIdx) const;
    gp::Rect thumbRect() const;
    // Returns row index for a point inside the body, or -1.
    int rowAt(POINT p) const;
    // Header hit tests. headerColAt answers which column the point sits over in
    // the header band (-1 outside it); edgeColAt answers which column's *right
    // border* the point is grabbing, which is what a resize drag needs.
    int headerColAt(POINT p) const;
    int edgeColAt(POINT p, int slack = 5) const;
    void beginColumnDrag(int col, POINT p);
    // Applies the drag to the column width and returns the new width.
    int dragColumnTo(POINT p);
    // The widest a column may become: the grid body has no horizontal scroll, so
    // a column can only grow by the room the grid still has. Everything else
    // (the check column, the other columns, the scrollbar track) is subtracted.
    int maxColumnWidth(int col) const;
    // The longest cell in a column as it would be drawn, never wider than
    // maxColumnWidth - what double-clicking a header border asks for.
    int fitColumnWidth(gp::Graphics& g, const gp::Font& font, int col, int maxRows) const;
    // Brings the row of columns back inside the grid. Used when the widths on
    // screen came from a wider window (config.json): the body does not scroll
    // sideways, so every column is scaled by the same factor - the ratios the user
    // set survive - and the widest give up only the last few pixels, down to
    // kMinColumnWidth.
    void fitToAvailableWidth();
    static constexpr int kMinColumnWidth = 44;
    static constexpr int kMaxColumnWidth = 1600;
    static constexpr int kScrollTrack = 10;   // the thumb track, at the right edge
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
