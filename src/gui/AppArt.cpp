#include "gui/AppArt.h"

#include <objidl.h>    // IStream: gdiplus.h needs this with WIN32_LEAN_AND_MEAN
#include <gdiplus.h>

#include <cstring>
#include <vector>

namespace mo {

namespace gp = Gdiplus;

// Defined in the generated app_art.cpp (see cmake/WriteBuildInfo.cmake), which is
// why the array is declared here rather than in a header: nothing but this file
// needs to see it.
extern const unsigned char kAppPng[];
extern const size_t kAppPngSize;

namespace AppArt {

const unsigned char* pngBytes(size_t* sizeOut) {
    if (sizeOut) *sizeOut = kAppPngSize;
    return kAppPng;
}

gp::Bitmap* image() {
    // Decoded once. The stream is deliberately kept alive: Gdiplus::Bitmap reads
    // lazily, and freeing the stream under it would make the picture unreadable
    // later. This is a process-lifetime object either way - the icon and the About
    // box both use it, and the process ends without releasing it.
    static gp::Bitmap* cached = nullptr;
    static bool tried = false;
    if (tried) return cached;
    tried = true;

    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, kAppPngSize);
    if (!mem) return nullptr;
    void* p = GlobalLock(mem);
    if (!p || kAppPngSize == 0) {
        GlobalUnlock(mem);
        GlobalFree(mem);
        return nullptr;
    }
    std::memcpy(p, kAppPng, kAppPngSize);
    GlobalUnlock(mem);

    IStream* stream = nullptr;
    if (FAILED(CreateStreamOnHGlobal(mem, TRUE, &stream)) || !stream) {
        GlobalFree(mem);
        return nullptr;
    }
    gp::Bitmap* bmp = gp::Bitmap::FromStream(stream);
    if (!bmp || bmp->GetLastStatus() != gp::Ok) {
        if (bmp) delete bmp;
        stream->Release();
        return nullptr;
    }
    cached = bmp;
    return cached;
}

HICON icon(int side) {
    gp::Bitmap* src = image();
    if (!src || side <= 0) return nullptr;

    // GetHICON() makes an icon the size of the bitmap it is called on, so the
    // picture has to be resampled first. That is done into a 32-bit DIB section -
    // a device GDI+ can draw onto and CreateIconIndirect can take apart - rather
    // than into a Gdiplus::Bitmap, which cannot be drawn on without the Graphics
    // the object owns.
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = side;
    bi.bmiHeader.biHeight = side;      // bottom-up, which is what GDI+ draws as too
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HDC screen = GetDC(nullptr);
    HBITMAP color = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!color || !bits) {
        ReleaseDC(nullptr, screen);
        return nullptr;
    }
    HDC mem = CreateCompatibleDC(screen);
    HBITMAP oldBmp = static_cast<HBITMAP>(SelectObject(mem, color));
    {
        gp::Graphics g(mem);
        g.SetInterpolationMode(gp::InterpolationModeHighQualityBicubic);
        g.SetPixelOffsetMode(gp::PixelOffsetModeHighQuality);
        g.Clear(gp::Color(0, 0, 0, 0));   // fully transparent base, then the picture
        g.DrawImage(src, gp::Rect(0, 0, side, side));
    }
    SelectObject(mem, oldBmp);
    DeleteDC(mem);
    ReleaseDC(nullptr, screen);

    // The AND mask is all zeroes: the colour plane's alpha channel carries the
    // transparency, which is what a modern shell composites.
    std::vector<WORD> mask(static_cast<size_t>(side) * side, 0);
    HBITMAP andMask = CreateBitmap(side, side, 1, 1, mask.data());
    if (!andMask) {
        DeleteObject(color);
        return nullptr;
    }
    ICONINFO ii{};
    ii.fIcon = TRUE;
    ii.hbmMask = andMask;
    ii.hbmColor = color;
    HICON out = CreateIconIndirect(&ii);
    DeleteObject(color);
    DeleteObject(andMask);
    return out;
}

} // namespace AppArt

} // namespace mo
