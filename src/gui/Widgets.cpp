#include "gui/Widgets.h"

#include <algorithm>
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
    const int trackW = 10;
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

void Grid::draw(gp::Graphics& g, POINT mouse, const gp::Font& font,
                const gp::Font& bold) const {
    static_cast<void>(mouse); // reserved: row hover styling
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
    int hx = rc.X + (showCheck ? 24 : 0);
    for (const auto& c : columns) {
        const gp::Rect hr(hx, rc.Y, c.width, Theme::kHeaderRowHeight);
        drawText(g, hr, fitText(g, c.title, bold, (float)c.width - 8), bold, Theme::kText);
        hx += c.width;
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

    const int lh = Theme::kRowHeight - 4;
    const int visible = std::max(1, rc.Height / lh);
    const int end = std::max(0, (int)lines.size() - scrollBack);
    const int start = std::max(0, end - visible);
    int y = rc.Y + rc.Height - lh;
    for (int i = end - 1; i >= start; --i, y -= lh) {
        gp::Color c = Theme::kText;
        if (lines[i].level == 2) c = Theme::kWarn;
        else if (lines[i].level == 3) c = Theme::kErr;
        else if (lines[i].level == 0) c = Theme::kTextDim;
        const gp::Rect lr(rc.X + 6, y - lh, rc.Width - 12, lh);
        drawText(g, lr, fitText(g, lines[i].text, mono, (float)rc.Width - 12), mono, c);
    }
}

// -------------------------------------------------------------- progress bar

void ProgressBar::draw(gp::Graphics& g) const {
    gp::SolidBrush bkg(Theme::kPanel);
    g.FillRectangle(&bkg, rc);
    gp::Pen border(Theme::kGridline);
    g.DrawRectangle(&border, rc);
    if (pct < 0) return; // indeterminate: empty bar (spinner drawn by owner)
    const int w = (int)((double)rc.Width * std::clamp(pct, 0, 100) / 100.0);
    if (w > 0) {
        gp::SolidBrush fill(Theme::kAccent);
        g.FillRectangle(&fill, gp::Rect(rc.X, rc.Y + 2, w, rc.Height - 4));
    }
}

} // namespace mo

