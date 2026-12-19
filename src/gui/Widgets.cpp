#include "gui/Widgets.h"

#include <algorithm>
#include <cstdio>   // swprintf: the bar's two-decimal percentage
#include <cstdlib>
#include <map>
#include <memory>
#include <utility>

#include "core/Common.h"

namespace mo {

// ---------------------------------------------------------------- text utils

void drawText(gp::Graphics& g, const gp::Rect& rc, const std::wstring& text,
              const gp::Font& font, const gp::Color& color, gp::StringAlignment align,
              bool singleLine) {
    gp::SolidBrush brush(color);
    gp::StringFormat fmt;
    fmt.SetAlignment(align);
    fmt.SetLineAlignment(gp::StringAlignmentCenter);
    if (singleLine) fmt.SetTrimming(gp::StringTrimmingEllipsisCharacter);
    const gp::RectF r(static_cast<gp::REAL>(rc.X), static_cast<gp::REAL>(rc.Y),
                      static_cast<gp::REAL>(rc.Width), static_cast<gp::REAL>(rc.Height));
    g.DrawString(text.c_str(), (int)text.size(), &font, r, &fmt, &brush);
}

std::wstring fitText(gp::Graphics& g, const std::wstring& text, const gp::Font& font,
                     float maxWidth) {
    const gp::RectF big(0, 0, 1000000.0f, 100.0f); // no wrapping while measuring
    gp::RectF bound;
    g.MeasureString(text.c_str(), (int)text.size(), &font, big, &bound);
    if (bound.Width <= maxWidth) return text;
    // Binary search the longest prefix that fits with an ellipsis.
    const gp::RectF box(0, 0, maxWidth, 100.0f);
    size_t lo = 0, hi = text.size();
    while (lo < hi) {
        const size_t mid = (lo + hi + 1) / 2;
        std::wstring cand = text.substr(0, mid) + L"\x2026";
        g.MeasureString(cand.c_str(), (int)cand.size(), &font, big, &bound);
        if (bound.Width <= maxWidth) lo = mid;
        else hi = mid - 1;
    }
    return text.substr(0, lo) + L"\x2026";
}

gp::Font* makeFont(gp::Graphics&, float sizePx, bool bold) {
    // Pixel units on purpose: the app runs DPI-virtualized (96dpi space), so
    // point sizes would be rendered at the real display DPI and overflow the
    // layout. Pixel sizes keep text and layout in the same coordinate system.
    static std::map<std::pair<float, bool>, std::unique_ptr<gp::Font>> cache;
    const auto key = std::make_pair(sizePx, bold);
    auto it = cache.find(key);
    if (it == cache.end()) {
        gp::FontFamily family(L"Segoe UI");
        const UINT style = bold ? gp::FontStyleBold : gp::FontStyleRegular;
        it = cache.emplace(key,
                           std::make_unique<gp::Font>(&family, sizePx, style, gp::UnitPixel))
                 .first;
    }
    return it->second.get();
}

// ------------------------------------------------------------------- button

// Small pencil glyph (edit affordance): tip bottom-left, eraser top-right.
static void drawPencil(gp::Graphics& g, const gp::Rect& rc, const gp::Color& ink) {
    const gp::REAL cx = rc.X + rc.Width / static_cast<gp::REAL>(2);
    const gp::REAL cy = rc.Y + rc.Height / static_cast<gp::REAL>(2);
    const gp::REAL ux = static_cast<gp::REAL>(0.7071), uy = static_cast<gp::REAL>(-0.7071);
    const gp::REAL vx = static_cast<gp::REAL>(0.7071), vy = static_cast<gp::REAL>(0.7071);
    auto at = [&](gp::REAL along, gp::REAL side) {
        return gp::PointF(cx + along * ux + side * vx, cy + along * uy + side * vy);
    };
    const gp::SmoothingMode old = g.GetSmoothingMode();
    g.SetSmoothingMode(gp::SmoothingModeAntiAlias);
    gp::SolidBrush body(ink);
    const gp::PointF tip[3] = {at(-9.0f, 0.0f), at(-5.5f, 2.0f), at(-5.5f, -2.0f)};
    g.FillPolygon(&body, tip, 3);
    const gp::PointF shaft[4] = {at(-5.5f, 2.0f), at(6.0f, 2.0f),
                                 at(6.0f, -2.0f), at(-5.5f, -2.0f)};
    g.FillPolygon(&body, shaft, 4);
    gp::SolidBrush eraser(Theme::kWarn);
    const gp::PointF band[4] = {at(6.0f, 2.0f), at(9.0f, 2.0f),
                                at(9.0f, -2.0f), at(6.0f, -2.0f)};
    g.FillPolygon(&eraser, band, 4);
    g.SetSmoothingMode(old);
}

void Button::draw(gp::Graphics& g, POINT mouse) const {
    gp::Color fill = Theme::kPanel;
    if (!enabled) fill = Theme::kDisabledBtn;
    else if (primary) fill = contains(mouse) ? Theme::kAccentHover : Theme::kAccent;
    else if (danger) fill = contains(mouse) ? Theme::kDangerHover : Theme::kDanger;
    else if (contains(mouse)) fill = gp::Color(0xFF, 0x2F, 0x2F, 0x33);

    gp::SolidBrush b(fill);
    g.FillRectangle(&b, rc);
    gp::Pen pen(Theme::kBorder);
    g.DrawRectangle(&pen, rc);
    const gp::Color text = enabled ? Theme::kText : Theme::kDisabledText;
    if (icon == kIconPencil) drawPencil(g, rc, text);
    else drawText(g, rc, label, *makeFont(g, 12.0f, false), text, gp::StringAlignmentCenter);
}

// ----------------------------------------------------------------- checkbox

void CheckBox::draw(gp::Graphics& g, POINT mouse) const {
    const int box = 16;
    const gp::Rect boxRc(rc.X, rc.Y + (rc.Height - box) / 2, box, box);
    gp::Pen pen(Theme::kBorder);
    g.DrawRectangle(&pen, boxRc);
    if (state && *state) {
        gp::SolidBrush fill(Theme::kAccent);
        g.FillRectangle(&fill, gp::Rect(boxRc.X + 3, boxRc.Y + 3, box - 6, box - 6));
    }
    const gp::Rect textRc(boxRc.X + box + 6, rc.Y, rc.Width - box - 6, rc.Height);
    const gp::Color c = contains(mouse) ? Theme::kText : Theme::kTextDim;
    drawText(g, textRc, label, *makeFont(g, 12.0f, false), c);
}

// --------------------------------------------------------------------- grid

gp::Rect Grid::checkRect(int rowIdx) const {
    const int y = rc.Y + Theme::kHeaderRowHeight + (rowIdx - firstVisible) * Theme::kRowHeight;
    return gp::Rect(rc.X + 4, y + 4, 14, 14);
}

int Grid::columnLeft(int colIdx) const {
    int x = rc.X + checkWidth() - scrollX;
    if (colIdx < 0) return x;
    const int last = std::min(colIdx, (int)columns.size());
    for (int i = 0; i < last; ++i) x += columns[i].width;
    return x;
}

gp::Rect Grid::cellRect(int rowIdx, int colIdx) const {
    if (colIdx < 0 || colIdx >= (int)columns.size()) return gp::Rect(0, 0, 0, 0);
    const int y = rc.Y + Theme::kHeaderRowHeight + (rowIdx - firstVisible) * Theme::kRowHeight;
    return gp::Rect(columnLeft(colIdx), y, columns[colIdx].width, Theme::kRowHeight);
}

// The rows' bar: a track down the right edge of the grid's body, and a thumb in
// it whose height is the fraction of the file that is on screen. The arithmetic is
// gui/GridScroll.h's, so the draw pass, the drag and the page click cannot each
// have their own idea of where the thumb is.
gp::Rect Grid::yTrackRect() const {
    return gp::Rect(rc.X + rc.Width - kScrollTrack, rc.Y + Theme::kHeaderRowHeight,
                    kScrollTrack, bodyHeight());
}

bool Grid::needsYScroll() const { return (int)rows.size() > visibleRows(); }

gp::Rect Grid::thumbRect() const {
    const gp::Rect track = yTrackRect();
    if (rows.empty()) return track;
    const int h = gridVThumbHeight(track.Height, (int)rows.size(), visibleRows());
    return gp::Rect(track.X,
                    gridVThumbTop(track.Y, track.Height, h, firstVisible,
                                  (int)rows.size(), visibleRows()),
                    track.Width, h);
}

bool Grid::thumbContains(POINT p) const {
    if (!needsYScroll()) return false;
    const gp::Rect t = thumbRect();
    return gridPointInRect(p, t.X, t.Y, t.Width, t.Height);
}

bool Grid::yTrackContains(POINT p) const {
    if (!needsYScroll()) return false;
    const gp::Rect t = yTrackRect();
    return gridPointInRect(p, t.X, t.Y, t.Width, t.Height);
}

void Grid::beginThumbDrag(POINT p) {
    draggingThumb = true;
    dragOffset = p.y - thumbRect().Y;
}

void Grid::dragThumbTo(POINT p) {
    const gp::Rect track = yTrackRect();
    const int h = gridVThumbHeight(track.Height, (int)rows.size(), visibleRows());
    firstVisible = gridVFirstFromThumb(track.Height, h,
                                       static_cast<int>(p.y) - dragOffset - track.Y,
                                       (int)rows.size(), visibleRows());
}

void Grid::pageScrollY(POINT p) {
    // The track above the thumb pages up, the track below it pages down. A click
    // beside the thumb used to reach the row hit test instead, which selected a
    // row nobody meant to pick and left the view exactly where it was.
    const gp::Rect thumb = thumbRect();
    firstVisible = gridVPageFirst(firstVisible, (int)rows.size(), visibleRows(),
                                  p.y < thumb.Y);
}

gp::Rect Grid::xTrackRect() const {
    return gp::Rect(rc.X, rc.Y + rc.Height - kScrollTrack, rc.Width, kScrollTrack);
}

gp::Rect Grid::xThumbRect() const {
    const gp::Rect track = xTrackRect();
    const int w = gridThumbWidth(areaWidth(), listWidth(), track.Width);
    return gp::Rect(gridThumbLeft(areaWidth(), listWidth(), track.X, track.Width, w, scrollX),
                    track.Y, w, kScrollTrack);
}

bool Grid::xThumbContains(POINT p) const {
    if (!needsXScroll()) return false;
    const gp::Rect t = xThumbRect();
    return gridPointInRect(p, t.X, t.Y, t.Width, t.Height);
}

void Grid::beginXScrollDrag(POINT p) {
    draggingHThumb = true;
    hDragOffset = p.x - xThumbRect().X;
}

void Grid::dragXThumbTo(POINT p) {
    const gp::Rect track = xTrackRect();
    const gp::Rect thumb = xThumbRect();      // its width is fixed by the ratio
    const int room = std::max(0, track.Width - thumb.Width);
    const int left = std::clamp(static_cast<int>(p.x) - hDragOffset - track.X, 0, room);
    scrollX = room == 0 ? 0
            : (int)((double)left / (double)room * (double)maxScrollX() + 0.5);
}

void Grid::pageXScroll(POINT p) {
    // Clicking the track beside the thumb moves the view most of a screen that
    // way, the way a vertical track is clicked.
    const gp::Rect thumb = xThumbRect();
    const int step = std::max(1, areaWidth() * 3 / 4);
    scrollXDelta(p.x < thumb.X ? -step : step);
}

int Grid::rowAt(POINT p) const {
    if (p.x < rc.X || p.x >= rc.X + rc.Width || p.y < rc.Y + Theme::kHeaderRowHeight ||
        p.y >= rc.Y + rc.Height)
        return -1;
    const int idx = firstVisible + (p.y - (rc.Y + Theme::kHeaderRowHeight)) / Theme::kRowHeight;
    if (idx < 0 || idx >= (int)rows.size()) return -1;
    return idx;
}

void Grid::scrollDelta(int rowsDelta) {
    const int maxFirst = std::max(0, (int)rows.size() - visibleRows());
    firstVisible = std::clamp(firstVisible + rowsDelta, 0, maxFirst);
}

int Grid::headerColAt(POINT p) const {
    if (rc.Width <= 0 || p.x < rc.X || p.x >= rc.X + rc.Width) return -1;
    if (p.y < rc.Y || p.y >= rc.Y + Theme::kHeaderRowHeight) return -1;
    // The scrolled view: a column that has slid out to the left or right of the
    // area is not clickable, and the check column is pinned, so it is never a
    // column header.
    if (p.x < gridPinRight(rc.X, checkWidth()) || p.x >= areaRight()) return -1;
    for (size_t i = 0; i < columns.size(); ++i) {
        const int x = columnLeft((int)i);
        if (p.x >= x && p.x < x + columns[i].width) return (int)i;
    }
    return -1;
}

int Grid::edgeColAt(POINT p, int slack) const {
    if (columns.empty()) return -1;
    if (rc.Width <= 0 || p.y < rc.Y || p.y >= rc.Y + Theme::kHeaderRowHeight) return -1;
    // Walk the columns once: the point is on a border when it sits within `slack`
    // pixels of the x where a column ends. A border that the scroll has carried off
    // the area - either side - has nothing visible to grab, so it is skipped.
    const int left = gridPinRight(rc.X, checkWidth());
    for (size_t i = 0; i < columns.size(); ++i) {
        const int x = columnLeft((int)i) + columns[i].width;
        if (x < left || x > areaRight()) continue;
        if (std::abs(p.x - x) <= slack) return (int)i;
    }
    return -1;
}

void Grid::beginColumnDrag(int col, POINT p) {
    if (col < 0 || col >= (int)columns.size()) return;
    draggingCol = true;
    dragCol = col;
    dragStartX = p.x;
    dragStartWidth = columns[col].width;
    dragStartScroll = scrollX;
}

// Non-zero while a width drag has pulled the dragged column's border past the right
// edge of the view: how far the view has to scroll to bring it back. The owner arms
// a timer on this, because a pointer parked at the edge sends no more mouse
// messages and the column would stop growing there.
int Grid::edgeScrollWant() const {
    if (!draggingCol || dragCol < 0 || dragCol >= (int)columns.size()) return 0;
    return gridBorderScrollWant(columnLeft(dragCol) + columns[dragCol].width, areaRight());
}

int Grid::maxColumnWidth(int) const {
    // The grid scrolls sideways, so the only limit on a column is the cap: a
    // `file_path` column can be as wide as the longest path it holds instead of
    // as wide as the window happens to be.
    return kMaxColumnWidth;
}

int Grid::dragColumnTo(POINT p) {
    if (!draggingCol || dragCol < 0 || dragCol >= (int)columns.size()) return 0;
    // A border dragged past the right edge of the view takes the view with it, a
    // step at a time: that is how a column becomes wider than the window.
    const int step = std::min(kGridEdgeScrollStep, edgeScrollWant());
    if (step > 0) scrollXDelta(step);

    // The width the pointer asks for, counting the ground the view covered. Every
    // call recomputes it from scrollX, so the drag cannot drift.
    const auto apply = [&] {
        columns[dragCol].width = gridDraggedWidth(dragStartWidth, p.x, dragStartX,
                                                 scrollX - dragStartScroll,
                                                 maxColumnWidth(dragCol));
    };
    apply();
    // A column narrowed under the scroll may leave the view past the end of the
    // list. Bring it home and let the width follow, so a border dragged back to
    // where it was grabbed leaves the column exactly as wide as it started.
    const int before = scrollX;
    clampScrollX();
    if (scrollX != before) apply();
    return columns[dragCol].width;
}

int Grid::fitColumnWidth(gp::Graphics& g, const gp::Font& font, int col, int maxRows) const {
    if (col < 0 || col >= (int)columns.size()) return 0;
    int widest = 0;
    const gp::RectF big(0.0f, 0.0f, 100000.0f, 20.0f);
    // Measuring every row of a 4,000-row plan costs a visible pause, and the
    // longest path is nearly always in the first stretch of rows.
    const int limit = std::min((int)rows.size(), std::max(1, maxRows));
    for (int i = 0; i < limit; ++i) {
        if (col >= (int)rows[i].size()) continue;
        const std::wstring& text = rows[i][col];
        if (text.empty()) continue;
        gp::RectF box;
        g.MeasureString(text.c_str(), (int)text.size(), &font, big, &box);
        widest = std::max(widest, static_cast<int>(box.Width) + 10);
    }
    return std::clamp(widest, kMinColumnWidth, maxColumnWidth(col));
}

void Grid::draw(gp::Graphics& g, POINT mouse, const gp::Font& font,
                const gp::Font& bold) const {
    // body background
    gp::SolidBrush bkg(Theme::kBkg);
    g.FillRectangle(&bkg, rc);

    // A column may be wider than the grid - that is what the sideways bar is for -
    // so the header and the rows are clipped to the grid: a column sliding out at
    // the left of a scrolled view must not paint over the window beside it, and one
    // running off the right must not reach past the vertical thumb track.
    gp::Region was;
    g.GetClip(&was);

    // The check column is pinned: it owns its own 24 px at the left edge of the grid
    // and the data columns scroll behind it. The clip set below is what makes it
    // pinned. Without it a column scrolled to the left carries on drawing into that
    // strip - its last characters land on top of the check boxes, which are drawn
    // before the cells and so are the ones that disappear.
    const int pinRight = gridPinRight(rc.X, checkWidth());

    // header
    const gp::Rect headerRc(rc.X, rc.Y, rc.Width, Theme::kHeaderRowHeight);
    {
        gp::Region clip(headerRc);
        g.SetClip(&clip, gp::CombineModeReplace);
        gp::SolidBrush header(Theme::kHeader);
        g.FillRectangle(&header, headerRc);
        gp::Pen line(Theme::kGridline);
        g.DrawLine(&line, rc.X, rc.Y + Theme::kHeaderRowHeight, rc.X + rc.Width,
                   rc.Y + Theme::kHeaderRowHeight);
        // Titles, the sort caret and the resize borders all belong to the scrolled
        // half of the header, so they stop at the pinned column's right edge, and at
        // the columns' right edge where the rows' thumb track is.
        gp::Region scrolled(gp::Rect(pinRight, rc.Y,
                                     gridScrollAreaWidth(rc.Width, checkWidth()),
                                     Theme::kHeaderRowHeight));
        g.SetClip(&scrolled, gp::CombineModeReplace);
        // A header is clickable (sort) and its right border is draggable (resize),
        // so the border is drawn and the sorted column gets a caret plus the accent
        // colour. The border under the mouse is drawn in the accent to show that the
        // drag will grab it.
        const int hoverEdge = edgeColAt(mouse);
        for (size_t i = 0; i < columns.size(); ++i) {
            const int hx = columnLeft((int)i);
            if (hx >= areaRight()) break;                 // the rest is scrolled away
            if (!gridColumnShows(hx, columns[i].width, pinRight, areaRight())) continue;
            const bool sorted = ((int)i == sortCol);
            const gp::Rect hr(hx, rc.Y, columns[i].width, Theme::kHeaderRowHeight);
            const int textW = columns[i].width - (sorted ? 24 : 8);
            drawText(g, gp::Rect(hx, rc.Y, std::max(8, textW), Theme::kHeaderRowHeight),
                     fitText(g, columns[i].title, bold, (float)std::max(8, textW)), bold,
                     sorted ? Theme::kAccent : Theme::kText);
            if (sorted) {
                // Up = A-Z, down = Z-A.
                const int cx = hx + columns[i].width - 14;
                const int cy = rc.Y + Theme::kHeaderRowHeight / 2;
                gp::PointF pts[3];
                if (sortAsc) {
                    pts[0] = gp::PointF(static_cast<FLOAT>(cx), static_cast<FLOAT>(cy - 4));
                    pts[1] = gp::PointF(static_cast<FLOAT>(cx - 5), static_cast<FLOAT>(cy + 3));
                    pts[2] = gp::PointF(static_cast<FLOAT>(cx + 5), static_cast<FLOAT>(cy + 3));
                } else {
                    pts[0] = gp::PointF(static_cast<FLOAT>(cx), static_cast<FLOAT>(cy + 4));
                    pts[1] = gp::PointF(static_cast<FLOAT>(cx - 5), static_cast<FLOAT>(cy - 3));
                    pts[2] = gp::PointF(static_cast<FLOAT>(cx + 5), static_cast<FLOAT>(cy - 3));
                }
                gp::SolidBrush caret(Theme::kAccent);
                g.FillPolygon(&caret, pts, 3);
            }
            const int borderX = hx + columns[i].width;
            if (borderX >= pinRight && borderX <= areaRight()) {
                gp::Pen divider(hoverEdge == (int)i ? Theme::kAccent : Theme::kBorder);
                g.DrawLine(&divider, borderX, rc.Y + 3, borderX,
                           rc.Y + Theme::kHeaderRowHeight - 3);
            }
        }
    }

    // Rows, in the three spaces they have: the row's own background, then the
    // scrolled columns cut off at the pinned column's right edge, then the check box
    // in its own strip. The boxes come last so that even a mistake in the clip leaves
    // a box visible rather than buried under a path, and the fill runs the full width
    // so the zebra stripes carry on under the pinned column.
    {
        const int bodyTop = rc.Y + Theme::kHeaderRowHeight;
        const gp::Rect bodyRc(rc.X, bodyTop, rc.Width, bodyHeight());
        gp::Region body(bodyRc);
        g.SetClip(&body, gp::CombineModeReplace);
        for (int i = firstVisible; i < lastVisible(); ++i) {
            const int y = bodyTop + (i - firstVisible) * Theme::kRowHeight;
            const gp::Color rowFill = (i == sel) ? Theme::kSelection
                                  : (i % 2 ? Theme::kRowAlt : Theme::kBkg);
            gp::SolidBrush rb(rowFill);
            g.FillRectangle(&rb, gp::Rect(rc.X, y, rc.Width, Theme::kRowHeight));
        }

        gp::Region scrolled(gp::Rect(pinRight, bodyTop,
                                     gridScrollAreaWidth(rc.Width, checkWidth()),
                                     bodyRc.Height));
        g.SetClip(&scrolled, gp::CombineModeReplace);
        for (int i = firstVisible; i < lastVisible(); ++i) {
            const int y = bodyTop + (i - firstVisible) * Theme::kRowHeight;
            const bool dimRow = i < (int)dimmed.size() && dimmed[i];
            const gp::Color cellColor = dimRow ? Theme::kDisabledText : Theme::kText;
            const int textLeft = columnLeft(0);
            int cx = textLeft;
            for (size_t c = 0; c < columns.size() && c < rows[i].size(); ++c) {
                if (cx >= areaRight()) break;             // the rest is scrolled away
                if (gridColumnShows(cx, columns[c].width, pinRight, areaRight()))
                    drawText(g, gp::Rect(cx, y, columns[c].width, Theme::kRowHeight),
                             fitText(g, rows[i][c], font, (float)columns[c].width - 8), font,
                             cellColor);
                cx += columns[c].width;
            }
            if (dimRow && !rows[i].empty()) {
                // Struck through: the row is still shown, but it is visibly out.
                const int strikeW = cx - textLeft - 4;
                if (strikeW > 0) {
                    gp::Pen strike(Theme::kDanger);
                    g.DrawLine(&strike, textLeft, y + Theme::kRowHeight / 2,
                               textLeft + strikeW, y + Theme::kRowHeight / 2);
                }
            }
        }

        if (showCheck) {
            gp::Region pin(gp::Rect(rc.X, bodyTop, checkWidth(), bodyRc.Height));
            g.SetClip(&pin, gp::CombineModeReplace);
            for (int i = firstVisible; i < lastVisible(); ++i) {
                const gp::Rect cb = checkRect(i);
                gp::Pen pen(Theme::kBorder);
                g.DrawRectangle(&pen, cb);
                const bool dimRow = i < (int)dimmed.size() && dimmed[i];
                if (checked[i]) {
                    // A checked box means "this change is withdrawn" on the plan tabs,
                    // so it is drawn in the muted colour rather than the accent.
                    gp::SolidBrush fill(dimRow ? Theme::kTextDim : Theme::kAccent);
                    g.FillRectangle(&fill, gp::Rect(cb.X + 3, cb.Y + 3, cb.Width - 6, cb.Height - 6));
                }
            }
            // The pin's own edge, header to bottom of the body: the line that says
            // this 24 px belongs to the check column and not to the first data
            // column, which is the difference between a pinned column and a margin.
            gp::Region whole(rc);
            g.SetClip(&whole, gp::CombineModeReplace);
            gp::Pen edge(Theme::kGridline);
            g.DrawLine(&edge, pinRight, rc.Y, pinRight, bodyTop + bodyRc.Height);
        }
    }

    // scrollbars: the thumb track down the right edge for the rows, and, when the
    // columns are wider than the grid, one along the bottom edge for the columns.
    {
        gp::Region clip(rc);
        g.SetClip(&clip, gp::CombineModeReplace);
        if (needsYScroll()) {
            const gp::Rect track = yTrackRect();
            gp::SolidBrush trackBrush(gp::Color(0xFF, 0x18, 0x18, 0x18));
            g.FillRectangle(&trackBrush, track);
            const gp::Rect thumb = thumbRect();
            // Same read as the sideways thumb: held or under the mouse means it is
            // the thing that moves the rows.
            const bool hot = draggingThumb || gridPointInRect(mouse, thumb.X, thumb.Y,
                                                              thumb.Width, thumb.Height);
            gp::SolidBrush thumbBrush(hot ? Theme::kAccent : Theme::kBorder);
            g.FillRectangle(&thumbBrush, thumb);
        }
        if (needsXScroll()) {
            const gp::Rect track = xTrackRect();
            gp::SolidBrush trackBrush(gp::Color(0xFF, 0x18, 0x18, 0x18));
            g.FillRectangle(&trackBrush, track);
            const gp::Rect thumb = xThumbRect();
            // Brighter while it is held or under the mouse, so it reads as the
            // thing that moves the columns.
            const bool hot = draggingHThumb || (mouse.x >= thumb.X && mouse.x < thumb.X + thumb.Width &&
                                                mouse.y >= thumb.Y && mouse.y < thumb.Y + thumb.Height);
            gp::SolidBrush thumbBrush(hot ? Theme::kAccent : Theme::kBorder);
            g.FillRectangle(&thumbBrush, thumb);
        }
    }

    g.SetClip(&was, gp::CombineModeReplace);
}

// ------------------------------------------------------------------ log view

void LogView::draw(gp::Graphics& g, const gp::Font& mono) const {
    gp::SolidBrush bkg(Theme::kPanel);
    g.FillRectangle(&bkg, rc);
    gp::Pen top(Theme::kGridline);
    g.DrawLine(&top, rc.X, rc.Y, rc.X + rc.Width, rc.Y);

    const int lh = kLineHeight;
    const int start = windowStart();
    const int end = windowEnd();
    // Newest at the bottom, measuring up from the panel's lower edge: `y` is the
    // *bottom* of the line about to be drawn, so the newest line sits flush with
    // that edge - nothing is wasted on a blank line under it - and never more than
    // `visibleLines()` lines are drawn between the top border and that edge. The
    // row loop used to start a line-height above the edge, which both left the
    // bottom row empty and let the oldest line climb over the top of the panel and
    // paint across the divider into the grid.
    int y = rowBottom();
    // Clip as well as count: the row math above is what keeps the text inside the
    // pane, and the clip is what keeps a mistake in that math from writing over the
    // grid instead.
    gp::GraphicsState state = g.Save();
    g.SetClip(rc);
    for (int i = end - 1; i >= start; --i, y -= lh) {
        gp::Color c = Theme::kText;
        if (lines[i].level == 2) c = Theme::kWarn;
        else if (lines[i].level == 3) c = Theme::kErr;
        else if (lines[i].level == 0) c = Theme::kTextDim;
        const gp::Rect lr(rc.X + 6, y - lh, rc.Width - 12, lh);
        drawText(g, lr, fitText(g, lines[i].text, mono, (float)rc.Width - 12), mono, c);
    }
    g.Restore(state);
}

// -------------------------------------------------------------- progress bar

std::wstring ProgressBar::centerText() const {
    return formatProgressText(frac, done, total, label);
}

std::wstring ProgressBar::centerTextWithLabel() const {
    return formatProgressTextWithLabel(frac, done, total, label);
}

void ProgressBar::draw(gp::Graphics& g, const gp::Font& font) const {
    gp::SolidBrush bkg(Theme::kPanel);
    g.FillRectangle(&bkg, rc);
    gp::Pen border(Theme::kGridline);
    g.DrawRectangle(&border, rc);

    gp::GraphicsState state = g.Save();
    g.SetClip(rc); // whatever is drawn below is the bar's own rectangle only
    if (frac >= 0.0) {
        const int w = static_cast<int>((double)(rc.Width - 2) * std::clamp(frac, 0.0, 1.0));
        if (w > 0) {
            gp::SolidBrush fill(Theme::kAccent);
            g.FillRectangle(&fill, gp::Rect(rc.X + 1, rc.Y + 2, w, rc.Height - 4));
        }
    } else {
        // No total: the bar cannot honestly claim how far along the job is, so it
        // says the job is working instead - stripes that advance with the count.
        // Translucent on purpose: opaque accent would look like a bar half full,
        // which is the one claim there is no basis for.
        gp::SolidBrush stripe(gp::Color(0x4A, 0x0E, 0x63, 0x9C));
        constexpr int kPeriod = 16, kWidth = 8;
        const int off = (int)(done % 8) * (kPeriod / 8);
        for (int x = rc.X - kPeriod + off; x < rc.X + rc.Width; x += kPeriod)
            g.FillRectangle(&stripe, gp::Rect(x, rc.Y + 2, kWidth, rc.Height - 4));
    }

    // The phase name goes in front of the numbers when the bar is wide enough for
    // both: TV organize counts 481 series lookups and then 2950 files, so a bar
    // that reads "100.00% - 481 of 481 complete" and falls back to "0.00% - 0 of
    // 2950 complete" is two phases, not a job that finished and started again -
    // but only the label says so. Too narrow: keep the numbers, drop the name.
    const float maxW = static_cast<float>(rc.Width) - 8.0f;
    const gp::RectF measureBox(0, 0, 1000000.0f, 100.0f); // no wrapping while measuring
    const auto fits = [&](const std::wstring& s) {
        gp::RectF bound;
        g.MeasureString(s.c_str(), (int)s.size(), &font, measureBox, &bound);
        return bound.Width <= maxW;
    };
    std::wstring text = centerTextWithLabel();
    if (text.empty() || !fits(text)) text = centerText();
    if (!text.empty()) {
        if (!fits(text)) text = fitText(g, text, font, maxW);
        drawText(g, rc, text, font, Theme::kText, gp::StringAlignmentCenter);
    }
    g.Restore(state);
}

} // namespace mo
