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

gp::Rect Grid::cellRect(int rowIdx, int colIdx) const {
    const int y = rc.Y + Theme::kHeaderRowHeight + (rowIdx - firstVisible) * Theme::kRowHeight;
    int x = rc.X + (showCheck ? 24 : 0);
    for (int i = 0; i < colIdx; ++i) x += columns[i].width;
    return gp::Rect(x, y, columns[colIdx].width, Theme::kRowHeight);
}

gp::Rect Grid::thumbRect() const {
    const int trackW = kScrollTrack;
    const gp::Rect track(rc.X + rc.Width - trackW, rc.Y + Theme::kHeaderRowHeight,
                         trackW, bodyHeight());
    if (rows.empty()) return track;
    const double frac = std::min(1.0, (double)visibleRows() / (double)rows.size());
    const int thumbH = std::max(24, (int)(track.Height * frac));
    const int maxTop = track.Height - thumbH;
    const double rowFrac =
        rows.size() <= visibleRows() ? 0.0
        : (double)firstVisible / (double)(rows.size() - visibleRows());
    const int top = track.Y + (int)(rowFrac * maxTop);
    return gp::Rect(track.X, top, trackW, thumbH);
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
    int x = rc.X + (showCheck ? 24 : 0);
    for (size_t i = 0; i < columns.size(); ++i) {
        if (p.x >= x && p.x < x + columns[i].width) return (int)i;
        x += columns[i].width;
    }
    return -1;
}

int Grid::edgeColAt(POINT p, int slack) const {
    if (columns.empty()) return -1;
    if (rc.Width <= 0 || p.y < rc.Y || p.y >= rc.Y + Theme::kHeaderRowHeight) return -1;
    // Walk the header once: the point is on a border when it sits within `slack`
    // pixels of the x where a column ends. A column whose right edge falls off the
    // grid has nothing visible to grab, so it is skipped.
    int x = rc.X + (showCheck ? 24 : 0);
    for (size_t i = 0; i < columns.size(); ++i) {
        x += columns[i].width;
        if (x > rc.X + rc.Width) break;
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
}

int Grid::maxColumnWidth(int col) const {
    if (col < 0 || col >= (int)columns.size() || rc.Width <= 0) return kMinColumnWidth;
    // Everything except this column, plus the thumb track that always sits at the
    // right edge of the body.
    int used = (showCheck ? 24 : 0) + kScrollTrack;
    for (size_t i = 0; i < columns.size(); ++i)
        if ((int)i != col) used += columns[i].width;
    const int room = rc.Width - used;
    return std::max(kMinColumnWidth, std::min(kMaxColumnWidth, room));
}

int Grid::dragColumnTo(POINT p) {
    if (!draggingCol || dragCol < 0 || dragCol >= (int)columns.size()) return 0;
    const int want = dragStartWidth + (p.x - dragStartX);
    columns[dragCol].width = std::clamp(want, kMinColumnWidth, maxColumnWidth(dragCol));
    return columns[dragCol].width;
}

void Grid::fitToAvailableWidth() {
    if (columns.empty() || rc.Width <= 0) return;
    const int fixed = (showCheck ? 24 : 0) + kScrollTrack;
    int total = fixed;
    for (const auto& c : columns) total += c.width;
    if (total <= rc.Width) return;
    // Widths restored from config.json were dragged in whatever window the user
    // last used, and a narrower window cannot show all of them: the body does not
    // scroll sideways, so something has to give. Scaling every column by the same
    // factor is the answer that keeps what the user meant - `file` twice as wide
    // as `to` stays twice as wide - where taking it all off the widest column
    // would collapse one and leave the others alone. Only this pass asks for it:
    // the widths that were set stay in MainWindow, and a wider window shows them
    // again.
    const int room = rc.Width - fixed;
    if (room < (int)columns.size() * kMinColumnWidth) return;   // nothing to do
    const double scale = double(room) / double(total - fixed);
    for (auto& c : columns)
        c.width = std::max(kMinColumnWidth, int(c.width * scale));
    // The 44 px floor can leave a little over: the widest columns give way first.
    total = fixed;
    for (const auto& c : columns) total += c.width;
    while (total > rc.Width) {
        int widest = -1;
        for (int i = 0; i < (int)columns.size(); ++i)
            if (columns[i].width > kMinColumnWidth &&
                (widest < 0 || columns[i].width > columns[widest].width))
                widest = i;
        if (widest < 0) break;   // everything is at the floor: let it overflow
        const int give = std::min(total - rc.Width, columns[widest].width - kMinColumnWidth);
        if (give <= 0) break;
        columns[widest].width -= give;
        total -= give;
    }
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

    // header
    gp::SolidBrush header(Theme::kHeader);
    const gp::Rect headerRc(rc.X, rc.Y, rc.Width, Theme::kHeaderRowHeight);
    g.FillRectangle(&header, headerRc);
    gp::Pen line(Theme::kGridline);
    g.DrawLine(&line, rc.X, rc.Y + Theme::kHeaderRowHeight, rc.X + rc.Width,
               rc.Y + Theme::kHeaderRowHeight);
    // A header is clickable (sort) and its right border is draggable (resize), so
    // the border is drawn and the sorted column gets a caret plus the accent
    // colour. The border under the mouse is drawn in the accent to show that the
    // drag will grab it.
    const int hoverEdge = edgeColAt(mouse);
    int hx = rc.X + (showCheck ? 24 : 0);
    for (size_t i = 0; i < columns.size(); ++i) {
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
        if (borderX < rc.X + rc.Width) {
            gp::Pen divider(hoverEdge == (int)i ? Theme::kAccent : Theme::kBorder);
            g.DrawLine(&divider, borderX, rc.Y + 3, borderX,
                       rc.Y + Theme::kHeaderRowHeight - 3);
        }
        hx += columns[i].width;
    }

    // rows
    for (int i = firstVisible; i < lastVisible(); ++i) {
        const int y = rc.Y + Theme::kHeaderRowHeight + (i - firstVisible) * Theme::kRowHeight;
        const gp::Rect rowRc(rc.X, y, rc.Width, Theme::kRowHeight);
        gp::Color rowFill = (i == sel) ? Theme::kSelection
                        : (i % 2 ? Theme::kRowAlt : Theme::kBkg);
        gp::SolidBrush rb(rowFill);
        g.FillRectangle(&rb, rowRc);

        if (showCheck) {
            const gp::Rect cb = checkRect(i);
            gp::Pen pen(Theme::kBorder);
            g.DrawRectangle(&pen, cb);
            if (checked[i]) {
                // A checked box means "this change is withdrawn" on the plan tabs,
                // so it is drawn in the muted colour rather than the accent.
                gp::SolidBrush fill(dimmed[i] ? Theme::kTextDim : Theme::kAccent);
                g.FillRectangle(&fill, gp::Rect(cb.X + 3, cb.Y + 3, cb.Width - 6, cb.Height - 6));
            }
        }
        const bool dimRow = i < (int)dimmed.size() && dimmed[i];
        gp::Color cellColor = dimRow ? Theme::kDisabledText : Theme::kText;
        int cx = rc.X + (showCheck ? 24 : 0);
        const int textLeft = cx;
        for (size_t c = 0; c < columns.size() && c < rows[i].size(); ++c) {
            const gp::Rect cr(cx, y, columns[c].width, Theme::kRowHeight);
            drawText(g, cr, fitText(g, rows[i][c], font, (float)columns[c].width - 8), font,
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

    // scrollbar
    if ((int)rows.size() > visibleRows()) {
        const int trackW = 10;
        gp::SolidBrush track(gp::Color(0xFF, 0x18, 0x18, 0x18));
        g.FillRectangle(&track, gp::Rect(rc.X + rc.Width - trackW,
                                         rc.Y + Theme::kHeaderRowHeight, trackW, bodyHeight()));
        gp::SolidBrush thumb(Theme::kBorder);
        g.FillRectangle(&thumb, thumbRect());
    }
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

