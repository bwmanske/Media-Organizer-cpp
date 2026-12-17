#pragma once
// How the Settings tab shares its vertical space between the settings form, the
// Advanced block beside it, and the activity log.
//
// The form is painted straight onto the window, one row below the next, and the
// log panel paints over whatever falls below it - so a log pane dragged up hid the
// last settings rows, and with more than a dozen log lines the two sets of text
// read as one mixed block. The Advanced block standing to the right of the form is
// clipped by that same panel, exactly like a form row is: a column of checkboxes
// with numbers under it has a height of its own, and more switches or more numbers
// push it down past the divider. The window answers all of that from the numbers
// below, which is why they live here where a test can reach them without having to
// open a window.
#include "gui/Theme.h"

#include <algorithm>

namespace mo {

// The form's rows step down from the top of the content area by this much when
// there is room, and never tighter than kFormMinPitch (the edit boxes are 26 tall).
constexpr int kFormPitch = 32;
constexpr int kFormMinPitch = 28;
// Rows the form occupies: rows 0..fieldRow(kFieldSplitPreset) - the split-encode
// folders, the folder their episode files go to, and the encoder that makes them
// close the form, on the rows after the no-dialogue titles. The Advanced numbers
// sit in the Advanced columns instead of on rows of their own.
constexpr int kFormRows = 19;
// Air kept between the last form row and the log divider.
constexpr int kFormLogGap = 4;

// The Advanced block: a heading, captioned groups of checkboxes, and under each
// column its own numeric fields.
constexpr int kAdvHeading = 52;     // block heading plus the column's first caption
constexpr int kAdvCaptionRow = 22;  // a group caption inside a column
constexpr int kAdvNumberRow = 32;   // one numeric field (its edit is 26 tall)
constexpr int kAdvTailPad = 8;      // air under the last row
constexpr int kAdvColumnGap = 24;   // between two Advanced columns
constexpr int kAdvWidePitch = 26;   // checkbox rows when there is room to spare
constexpr int kAdvNarrowPitch = 20; // ... and with only two columns
// The tightest the checkbox rows may be packed: the labels are drawn at 12 px, so
// below this the rows of the Advanced block touch each other. When even this does
// not fit the tab scrolls instead of cramming (see settingsScrollMax).
constexpr int kAdvMinPitch = 18;

// True when the Advanced block stands beside the path/key fields rather than
// stacking below them: the fields keep their minimum width and a column of the
// block still fits.
inline bool advSideBySide(int gridX, int gridWidth, int advW) {
    const int right = gridX + gridWidth - 4;
    constexpr int minFormW = 220;   // path/key edits never get narrower
    return gridWidth >= 820 && gridX + 230 + minFormW + 40 + advW <= right;
}

// How many Advanced columns the width allows: 1 stacked under the path/key fields,
// or 2-3 beside them. A column is only added when it really fits beside a
// still-usable form column. The layout pass uses this too, so the block that is
// measured here is the block that gets drawn.
inline int advColumnsFor(int gridX, int gridWidth, int advW) {
    const int right = gridX + gridWidth - 4;
    const int edits = gridX + 230;      // where the field edits start
    constexpr int minFormW = 220;       // path/key edits never get narrower
    constexpr int gap = 24;
    const bool sideBySide = gridWidth >= 820 && edits + minFormW + 40 + advW <= right;
    const bool twoCols = sideBySide && edits + minFormW + 40 + 2 * advW + gap <= right;
    const bool threeCols =
        twoCols && edits + minFormW + 40 + 3 * advW + 2 * gap <= right;
    return threeCols ? 3 : (twoCols ? 2 : 1);
}

// One Advanced column, counted: the switches drawn in it, the group captions above
// those switches, and the numeric fields stacked under them.
struct AdvancedRows {
    int switches = 0;
    int captions = 0;
    int numbers = 0;
};

// What a column costs, top to bottom, at a given checkbox pitch.
inline int advColumnHeight(const AdvancedRows& col, int pitch) {
    return kAdvHeading + col.captions * kAdvCaptionRow +
           col.numbers * kAdvNumberRow + kAdvTailPad + col.switches * pitch;
}

// The pitch every column is drawn at: the widest that still fits `availH` in the
// tallest column, never wider than `widePitch` and never tighter than kAdvMinPitch.
// When even the tightest pitch does not fit, the block is taller than the room and
// the log above it has to give way - and when the log has given all it can, the tab
// scrolls (see settingsScrollMax).
inline int advPitchFor(int availH, const AdvancedRows cols[3], int columns,
                       int widePitch) {
    int pitch = widePitch;
    for (int c = 0; c < columns && c < 3; ++c) {
        if (!cols[c].switches) continue;
        const int fixed = kAdvHeading + cols[c].captions * kAdvCaptionRow +
                          cols[c].numbers * kAdvNumberRow + kAdvTailPad;
        pitch = std::min(pitch, std::max(kAdvMinPitch,
                                         (availH - fixed) / cols[c].switches));
    }
    return pitch;
}

// The height the tallest column insists on at `pitch`: what the block needs before
// its rows are packed any further, and so what the log has to leave it.
inline int advHeightNeed(const AdvancedRows cols[3], int columns, int pitch) {
    int need = 0;
    for (int c = 0; c < columns && c < 3; ++c)
        need = std::max(need, advColumnHeight(cols[c], pitch));
    return need;
}

struct SettingsSplit {
    int logHeight;   // how tall the log pane is on the Settings tab
    int logMax;      // the most the blocks leave it, whatever was asked for
    int rowPitch;    // what the form's rows are spaced by
};

// `clientH` is the window's client height, `gridTop` the first row of the form
// (just under the status line), `wanted` the log height the user set by dragging
// the divider, and `advHeight` the height the Advanced block needs (0 when there is
// no block to fit). The log gives way first: it may not rise above where the taller
// of the two blocks - the form, or the Advanced columns - sits at its tightest
// pitch. Only when even that leaves them too little room do the rows start packing
// together.
inline SettingsSplit settingsSplit(int clientH, int gridTop, int wanted,
                                   int advHeight = 0) {
    const int blockNeed = std::max(kFormRows * kFormMinPitch, advHeight);
    const int cap = clientH - Theme::kProgressHeight - Theme::kLogGripHeight -
                    gridTop - kFormLogGap - blockNeed;
    int log = wanted > cap ? cap : wanted;
    if (log < Theme::kMinLogHeight) log = Theme::kMinLogHeight;

    const int room = clientH - Theme::kProgressHeight - log - Theme::kLogGripHeight -
                     kFormLogGap - gridTop;
    int pitch = room / kFormRows;
    if (pitch > kFormPitch) pitch = kFormPitch;
    if (pitch < kFormMinPitch) pitch = kFormMinPitch;
    return { log, cap, pitch };
}

// ------------------------------------------------------------- scrolling
//
// Fourteen settings plus thirty-odd Advanced switches need more height than a
// short window has, at any pitch that is still readable: at 1000 px wide the
// Advanced block alone wants more than twice the room under the status line. The
// log pane gives way as far as its minimum, and the rest is reached by scrolling
// the tab - so the last switch is never simply cut off, whatever the window size.
constexpr int kSettingsWheelStep = 40;  // how far one wheel notch scrolls
constexpr int kSettingsBarWidth = 10;   // the strip down the right edge
constexpr int kSettingsThumbMin = 28;   // a thumb small enough to grab anyway

// How far the tab can scroll: what hangs below the visible band. `viewHeight` is
// the height of the band the form and the Advanced block are drawn in (under the
// status line, above the log), `contentHeight` the height of everything they hold.
inline int settingsScrollMax(int viewHeight, int contentHeight) {
    return contentHeight > viewHeight ? contentHeight - viewHeight : 0;
}

inline int clampSettingsScroll(int scroll, int scrollMax) {
    if (scroll < 0) return 0;
    return scroll > scrollMax ? scrollMax : scroll;
}

// Where the thumb sits in its track: the same share of the track the visible band
// is of the whole content, with the thumb at least kSettingsThumbMin tall.
struct SettingsThumb {
    int top;
    int height;
};

inline SettingsThumb settingsThumb(int trackTop, int trackHeight, int viewHeight,
                                   int contentHeight, int scroll) {
    if (trackHeight <= 0 || viewHeight <= 0 || contentHeight <= viewHeight)
        return { trackTop, trackHeight };
    const int height = std::max(
        kSettingsThumbMin,
        static_cast<int>(static_cast<long long>(trackHeight) * viewHeight / contentHeight));
    const int maxTop = std::max(0, trackHeight - height);
    const int scrollable = std::max(1, contentHeight - viewHeight);
    return { trackTop + static_cast<int>(static_cast<long long>(maxTop) *
                                         clampSettingsScroll(scroll, scrollable) / scrollable),
             height };
}

} // namespace mo
