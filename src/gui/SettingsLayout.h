#pragma once
// How the Settings tab shares its vertical space between the settings form and
// the activity log.
//
// The form is painted straight onto the window, one row below the next, and the
// log panel paints over whatever falls below it - so a log pane dragged up hid the
// last settings rows, and with more than a dozen log lines the two sets of text
// read as one mixed block. The window answers both halves of that from the two
// numbers below, which is why they live here where a test can reach them without
// having to open a window.
#include "gui/Theme.h"

namespace mo {

// The form's rows step down from the top of the content area by this much when
// there is room, and never tighter than kFormMinPitch (the edit boxes are 26 tall).
constexpr int kFormPitch = 32;
constexpr int kFormMinPitch = 28;
// Rows the form occupies: rows 0..fieldRow(kFieldNoDialogueTitles). The five
// Advanced numbers sit in the Advanced columns instead of on rows of their own.
constexpr int kFormRows = 15;
// Air kept between the last form row and the log divider.
constexpr int kFormLogGap = 4;

struct SettingsSplit {
    int logHeight;   // how tall the log pane is on the Settings tab
    int logMax;      // the most the form leaves it, whatever was asked for
    int rowPitch;    // what the form's rows are spaced by
};

// `clientH` is the window's client height, `gridTop` the first row of the form
// (just under the status line), and `wanted` the log height the user set by
// dragging the divider. The log gives way first: it may not rise above where the
// last form row sits at the tightest pitch. Only when even that leaves the form
// too little room do the rows start packing together.
inline SettingsSplit settingsSplit(int clientH, int gridTop, int wanted) {
    const int cap = clientH - Theme::kProgressHeight - Theme::kLogGripHeight -
                    gridTop - kFormLogGap - kFormRows * kFormMinPitch;
    int log = wanted > cap ? cap : wanted;
    if (log < Theme::kMinLogHeight) log = Theme::kMinLogHeight;

    const int room = clientH - Theme::kProgressHeight - log - Theme::kLogGripHeight -
                     kFormLogGap - gridTop;
    int pitch = room / kFormRows;
    if (pitch > kFormPitch) pitch = kFormPitch;
    if (pitch < kFormMinPitch) pitch = kFormMinPitch;
    return { log, cap, pitch };
}

} // namespace mo
