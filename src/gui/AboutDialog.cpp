#include "gui/AboutDialog.h"

#include <windowsx.h>

#include <string>

#include "core/BuildInfo.h"
#include "gui/AppArt.h"
#include "gui/Theme.h"
#include "gui/Widgets.h"

namespace mo {

namespace {

enum AboutIds { IDC_OK = 1 };

constexpr wchar_t kClassName[] = L"MediaOrganizerAboutDialog";

// The client area. Everything is centred in it; the picture is the 128x128 the
// About box is specified to show.
constexpr int kClientW = 500;
constexpr int kClientH = 340;
constexpr int kArtSide = 128;

struct Impl {
    HWND hwnd = nullptr, parent = nullptr;
    HICON bigIcon = nullptr, smallIcon = nullptr;
    std::vector<Button> buttons;
    POINT mouse{-1, -1};

    void onCreate() {
        Button ok;
        ok.id = IDC_OK;
        ok.label = L"OK";
        ok.primary = true;
        ok.rc = gp::Rect((kClientW - 96) / 2, 306, 96, 28);
        buttons.push_back(ok);
    }

    void dismiss() {
        DestroyWindow(hwnd);
    }

    void onLButtonDown(POINT p) {
        for (const auto& b : buttons) {
            if (!b.enabled || !b.contains(p)) continue;
            if (b.id == IDC_OK) {
                dismiss();
                return;      // the window is gone; do not repaint
            }
        }
    }

    void onMouseMove(POINT p) {
        bool wasHot = false, isHot = false;
        for (const auto& b : buttons) if (b.contains(mouse)) wasHot = true;
        mouse = p;
        for (const auto& b : buttons) if (b.contains(mouse)) isHot = true;
        if (wasHot != isHot) InvalidateRect(hwnd, nullptr, FALSE);
    }

    void onPaint() {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        // The same manual double buffer the main window uses. Drawing straight to
        // the window DC leaves the surface half-painted for a moment (a button
        // caught between its fill and its label), and these dialogs repaint on
        // every mouse-over, so the difference is visible.
        HDC mem = CreateCompatibleDC(hdc);
        HBITMAP bmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
        HBITMAP oldBmp = static_cast<HBITMAP>(SelectObject(mem, bmp));
        {
            gp::Graphics g(mem);
            g.SetTextRenderingHint(gp::TextRenderingHintClearTypeGridFit);
            gp::SolidBrush bkg(Theme::kBkg);
            g.FillRectangle(&bkg, 0, 0, rc.right, rc.bottom);

            // 1. The picture, scaled down from the embedded 512x512 PNG.
            const int artX = (kClientW - kArtSide) / 2;
            gp::Bitmap* art = AppArt::image();
            if (art) {
                g.SetInterpolationMode(gp::InterpolationModeHighQualityBicubic);
                g.DrawImage(art, gp::Rect(artX, 18, kArtSide, kArtSide));
            } else {
                // No readable artwork - say so with a frame rather than a blank.
                gp::Pen pen(Theme::kAccent, 2.0f);
                g.DrawRectangle(&pen, artX, 18, kArtSide, kArtSide);
            }

            gp::Font* bold = makeFont(g, 15.0f, true);
            gp::Font* ui = makeFont(g, 12.0f, false);

            // 2. Program name, then the version and when this build was compiled.
            drawText(g, gp::Rect(0, 158, kClientW, 28), L"Media Organizer", *bold,
                     Theme::kText, gp::StringAlignmentCenter);
            drawText(g, gp::Rect(0, 190, kClientW, 20),
                     std::wstring(L"version ") + BuildInfo::version(), *ui,
                     Theme::kText, gp::StringAlignmentCenter);
            drawText(g, gp::Rect(0, 212, kClientW, 20),
                     std::wstring(L"built ") + BuildInfo::buildDateTime(), *ui,
                     Theme::kTextDim, gp::StringAlignmentCenter);

            // 3. What the program does, in the space between the build line and
            //    the button.
            drawText(g, gp::Rect(40, 246, kClientW - 80, 46),
                     L"Scans a video library, works out what each file is, and files "
                     L"TV episodes and movies where they belong - planning first, and "
                     L"changing nothing on disk until you release the plan.",
                     *ui, Theme::kTextDim, gp::StringAlignmentCenter, false);

            for (const auto& b : buttons) b.draw(g, mouse);
        }
        BitBlt(hdc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
        SelectObject(mem, oldBmp);
        DeleteObject(bmp);
        DeleteDC(mem);
        EndPaint(hwnd, &ps);
    }
};

LRESULT CALLBACK DlgProc(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    Impl* self = reinterpret_cast<Impl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_CREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(l);
        self = reinterpret_cast<Impl*>(cs->lpCreateParams);
        self->hwnd = hwnd;
        self->parent = cs->hwndParent;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->onCreate();
        return 0;
    }
    if (!self) return DefWindowProcW(hwnd, msg, w, l);

    switch (msg) {
    case WM_PAINT:
        self->onPaint();
        return 0;
    case WM_LBUTTONDOWN:
        self->onLButtonDown(POINT{GET_X_LPARAM(l), GET_Y_LPARAM(l)});
        return 0;
    case WM_MOUSEMOVE:
        self->onMouseMove(POINT{GET_X_LPARAM(l), GET_Y_LPARAM(l)});
        return 0;
    case WM_KEYDOWN:
        // The dialog has no real default button - its OK is custom-drawn - so the
        // keys that dismiss a dialog are handled here.
        if (w == VK_RETURN || w == VK_ESCAPE) {
            self->dismiss();
            return 0;
        }
        break;
    case WM_CLOSE:
        self->dismiss();
        return 0;
    case WM_DESTROY:
        EnableWindow(self->parent, TRUE);
        SetFocus(self->parent);
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, w, l);
}

bool ensureClassRegistered(HINSTANCE instance) {
    static bool registered = false;
    if (registered) return true;
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = DlgProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kClassName;
    registered = RegisterClassExW(&wc) != 0;
    return registered;
}

} // namespace

// static
void AboutDialog::show(HWND parent, HINSTANCE instance) {
    if (!ensureClassRegistered(instance)) return;

    Impl impl;
    RECT frame{0, 0, kClientW, kClientH};
    AdjustWindowRect(&frame, WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN, FALSE);
    const int W = frame.right - frame.left, H = frame.bottom - frame.top;
    int x = CW_USEDEFAULT, y = CW_USEDEFAULT;
    RECT pr;
    if (GetWindowRect(parent, &pr)) {
        x = pr.left + ((pr.right - pr.left) - W) / 2;
        y = pr.top + ((pr.bottom - pr.top) - H) / 2;
    }

    impl.hwnd = CreateWindowExW(
        0, kClassName, L"About Media Organizer",
        WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN, x, y, W, H,
        parent, nullptr, instance, &impl);
    if (!impl.hwnd) return;

    // The same embedded picture as the dialog's own icon. The window does not
    // destroy icons it is given, so the handles stay here and are freed after the
    // modal loop, once the window is gone.
    impl.bigIcon = AppArt::icon(32);
    impl.smallIcon = AppArt::icon(16);
    if (impl.bigIcon) SendMessageW(impl.hwnd, WM_SETICON, ICON_BIG,
                                  reinterpret_cast<LPARAM>(impl.bigIcon));
    if (impl.smallIcon) SendMessageW(impl.hwnd, WM_SETICON, ICON_SMALL,
                                     reinterpret_cast<LPARAM>(impl.smallIcon));

    EnableWindow(parent, FALSE);
    ShowWindow(impl.hwnd, SW_SHOW);
    SetForegroundWindow(impl.hwnd);
    SetFocus(impl.hwnd);

    MSG msg;
    while (IsWindow(impl.hwnd) && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(impl.hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    EnableWindow(parent, TRUE);
}

} // namespace mo
