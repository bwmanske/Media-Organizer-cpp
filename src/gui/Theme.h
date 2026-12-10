#pragma once
// Color palette, fonts, and layout metrics shared by all custom widgets.
#include <windows.h>
#include <objidl.h> // IStream: gdiplus.h needs this with WIN32_LEAN_AND_MEAN
#include <gdiplus.h>

namespace mo {

namespace gp = Gdiplus;

namespace Theme {

// Dark palette. (inline const, not constexpr: Gdiplus::Color's ctor is not
// a constant expression in the Windows SDK.)
inline const gp::Color kBkg(0xFF, 0x1E, 0x1E, 0x1E);
inline const gp::Color kPanel(0xFF, 0x25, 0x25, 0x26);
inline const gp::Color kHeader(0xFF, 0x33, 0x33, 0x33);
inline const gp::Color kRowAlt(0xFF, 0x23, 0x23, 0x23);
inline const gp::Color kText(0xFF, 0xDC, 0xDC, 0xDC);
inline const gp::Color kTextDim(0xFF, 0x9D, 0x9D, 0x9D);
inline const gp::Color kAccent(0xFF, 0x0E, 0x63, 0x9C);
inline const gp::Color kAccentHover(0xFF, 0x11, 0x77, 0xBB);
inline const gp::Color kDanger(0xFF, 0x9E, 0x2A, 0x2A);
inline const gp::Color kDangerHover(0xFF, 0xC4, 0x3B, 0x3B);
inline const gp::Color kSelection(0xFF, 0x2D, 0x4E, 0x78);
inline const gp::Color kGridline(0xFF, 0x3C, 0x3C, 0x3C);
inline const gp::Color kBorder(0xFF, 0x55, 0x55, 0x55);
inline const gp::Color kDisabledText(0xFF, 0x6E, 0x6E, 0x6E);
inline const gp::Color kDisabledBtn(0xFF, 0x3F, 0x3F, 0x46);
inline const gp::Color kWarn(0xFF, 0xD7, 0xBA, 0x7D);
inline const gp::Color kOk(0xFF, 0x6A, 0xB9, 0x5E);
inline const gp::Color kErr(0xFF, 0xF4, 0x87, 0x87);

constexpr int kTabHeight = 34;
constexpr int kToolbarHeight = 36;
constexpr int kStatusHeight = 22;
constexpr int kLogHeight = 130;
// The log pane is resizable: the divider between the grid and the log is this
// tall to grab, and the log never shrinks below this. The grid keeps at least
// kMinGridHeight of its own, which is what limits how tall the log may be.
constexpr int kLogGripHeight = 8;
constexpr int kMinLogHeight = 60;
constexpr int kMinGridHeight = 80;
// The plan summary band on the Cleanup/Duplicates/TV/Movies/Quarantine tabs:
// one line of counts, one line of action chips, one line of destination bars -
// or, when nothing is staged, the counts line plus what the last run reported
// (a dry run's report is never releasable, and saying so takes two lines).
constexpr int kPlanSummaryHeight = 92;
constexpr int kProgressHeight = 20;
constexpr int kRowHeight = 22;
constexpr int kHeaderRowHeight = 24;

} // namespace Theme

} // namespace mo
