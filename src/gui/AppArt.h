#pragma once
// The application's own picture. assets/app.png is embedded in the executable at
// build time as a byte array - cmake/WriteBuildInfo.cmake writes that array on
// every build, only re-writing it when the PNG's bytes actually change - so the
// artwork travels with the exe: no loose file beside it, no resource script, and
// a changed PNG becomes the new About picture and the new window icon on the next
// build (which is also when the About box's build line changes).
//
// Two things are made from these bytes: the About dialog's 128x128 picture
// (src/gui/AboutDialog.cpp) and the window/taskbar icon (MainWindow::create).
#include <windows.h>

#include <cstddef>

namespace Gdiplus { class Bitmap; }

namespace mo {

namespace AppArt {

// The embedded PNG, and its length. Never null.
const unsigned char* pngBytes(size_t* sizeOut);

// The same bytes decoded, once, and kept for the life of the process. Null if the
// embedded bytes cannot be read as a PNG - the About box draws a plain frame in
// that case rather than an empty hole. Needs GDI+ started, so call it after
// GdiplusStartup (both callers do).
Gdiplus::Bitmap* image();

// A square icon of `side` pixels, for WM_SETICON or a window class. Null when
// image() is. The caller owns the handle unless it is handed to WM_SETICON, which
// takes ownership of what it is given.
HICON icon(int side);

} // namespace AppArt

} // namespace mo
