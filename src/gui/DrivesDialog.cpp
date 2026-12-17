#include "gui/DrivesDialog.h"

#include <windowsx.h>

#include <commctrl.h> // SetWindowSubclass
#include <shlobj.h>   // SHBrowseForFolder

#include <algorithm>
#include <cwctype>

#include "gui/Theme.h"
#include "gui/Widgets.h"

namespace mo {

namespace {

enum DlgIds {
    IDC_LIST = 100, IDC_EDIT,
    IDC_UPDATE, IDC_ADD, IDC_BROWSE, IDC_UP, IDC_DOWN, IDC_REMOVE,
    IDC_OK, IDC_CANCEL,
};

constexpr wchar_t kClassName[] = L"MediaOrganizerDrivesDialog";

std::wstring trimmed(const std::wstring& s) {
    size_t b = 0, e = s.size();
    while (b < e && std::iswspace(static_cast<wchar_t>(s[b]))) ++b;
    while (e > b && std::iswspace(static_cast<wchar_t>(s[e - 1]))) --e;
    return s.substr(b, e - b);
}

bool samePath(const std::wstring& a, const std::wstring& b) {
    return _wcsicmp(a.c_str(), b.c_str()) == 0;
}

int CALLBACK BrowseCallbackProc(HWND hwnd, UINT msg, LPARAM lp, LPARAM data) {
    (void)lp;
    if (msg == BFFM_INITIALIZED)
        SendMessageW(hwnd, BFFM_SETSELECTIONW, TRUE, data);
    return 0;
}

struct Impl {
    HWND hwnd = nullptr, parent = nullptr, list = nullptr, edit = nullptr;
    HFONT font = nullptr;
    HBRUSH bkgBrush = nullptr, panelBrush = nullptr, selBrush = nullptr;
    std::vector<std::wstring> items;
    // What this list is called, for the caption and the prompts: the same editor
    // answers for the source drives, the Plex drives and the split-encode folders.
    std::wstring title = L"Source Drives";
    std::vector<Button> buttons;
    int sel = -1;
    bool accepted = false;
    POINT mouse{-1, -1};

    // ---------------------------------------------------------------- helpers
    std::wstring editText() const {
        wchar_t buf[4096] = L"";
        GetWindowTextW(edit, buf, 4096);
        return buf;
    }

    bool isDuplicate(const std::wstring& v, int exceptIdx) const {
        for (size_t i = 0; i < items.size(); ++i)
            if (static_cast<int>(i) != exceptIdx && samePath(items[i], v)) return true;
        return false;
    }

    void updateButtonStates() {
        for (auto& b : buttons) {
            switch (b.id) {
            case IDC_UPDATE: case IDC_REMOVE:
                b.enabled = sel >= 0; break;
            case IDC_UP:
                b.enabled = sel > 0; break;
            case IDC_DOWN:
                b.enabled = sel >= 0 && sel + 1 < static_cast<int>(items.size()); break;
            default: break;
            }
        }
    }

    void rebuild() {
        SendMessageW(list, LB_RESETCONTENT, 0, 0);
        for (const auto& it : items)
            SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(it.c_str()));
        if (sel >= 0) {
            SendMessageW(list, LB_SETCURSEL, static_cast<WPARAM>(sel), 0);
            SendMessageW(list, LB_SETTOPINDEX, static_cast<WPARAM>(sel), 0);
        }
        updateButtonStates();
    }

    void addEntry(std::wstring v) {
        v = trimmed(v);
        if (v.empty() || isDuplicate(v, -1)) return;
        items.push_back(v);
        sel = static_cast<int>(items.size()) - 1;
        rebuild();
    }

    void commitEdit() {
        if (sel < 0) return;
        const std::wstring v = trimmed(editText());
        if (v.empty() || isDuplicate(v, sel)) return;
        items[sel] = v;
        rebuild();
    }

    void moveSel(int delta) {
        if (sel < 0) return;
        const int t = sel + delta;
        if (t < 0 || t >= static_cast<int>(items.size())) return;
        std::swap(items[sel], items[t]);
        sel = t;
        rebuild();
    }

    void removeSel() {
        if (sel < 0) return;
        items.erase(items.begin() + sel);
        if (sel >= static_cast<int>(items.size())) sel = static_cast<int>(items.size()) - 1;
        rebuild();
        SetWindowTextW(edit, sel >= 0 ? items[sel].c_str() : L"");
    }

    // Adds a directory chosen through the shell folder tree control.
    void browse() {
        const std::wstring initial =
            sel >= 0 ? items[sel] : (items.empty() ? std::wstring() : items.back());
        BROWSEINFOW bi{};
        bi.hwndOwner = hwnd;
        const std::wstring prompt = L"Pick a folder to add to " + title + L":";
        bi.lpszTitle = prompt.c_str();
        bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE | BIF_EDITBOX;
        bi.lpfn = BrowseCallbackProc;
        bi.lParam = reinterpret_cast<LPARAM>(initial.c_str());
        const PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
        if (!pidl) return;
        wchar_t path[4096] = L"";
        const BOOL ok = SHGetPathFromIDListW(pidl, path);
        CoTaskMemFree(pidl);
        if (!ok) return;
        addEntry(path);
    }

    // ---------------------------------------------------------------- creation
    void onCreate(CREATESTRUCTW* cs) {
        font = CreateFontW(-12, 0, 0, 0, FW_REGULAR, FALSE, FALSE, FALSE,
                           DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                           CLEARTYPE_QUALITY, DEFAULT_GUI_FONT, L"Segoe UI");
        bkgBrush = CreateSolidBrush(RGB(0x1E, 0x1E, 0x1E));
        panelBrush = CreateSolidBrush(RGB(0x25, 0x25, 0x26));
        selBrush = CreateSolidBrush(RGB(0x2D, 0x4E, 0x78));

        list = CreateWindowExW(
            WS_EX_CLIENTEDGE, L"LISTBOX", L"",
            WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_TABSTOP |
                LBS_NOTIFY | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS | LBS_NOINTEGRALHEIGHT,
            12, 32, 442, 356, hwnd, reinterpret_cast<HMENU>(IDC_LIST),
            cs->hInstance, nullptr);
        edit = CreateWindowExW(
            WS_EX_CLIENTEDGE, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
            12, 414, 442, 26, hwnd, reinterpret_cast<HMENU>(IDC_EDIT),
            cs->hInstance, nullptr);
        SendMessageW(list, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        SendMessageW(edit, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        SetWindowSubclass(edit, EditProc, 1, reinterpret_cast<DWORD_PTR>(this));

        auto btn = [&](int id, const wchar_t* label, int x, int y, int w,
                       bool primary = false, bool danger = false) {
            Button b;
            b.id = id;
            b.label = label;
            b.primary = primary;
            b.danger = danger;
            b.rc = gp::Rect(x, y, w, 28);
            buttons.push_back(b);
        };
        const int bx = 466, bw = 186;
        btn(IDC_UPDATE, L"Update Entry", bx, 32, bw);
        btn(IDC_ADD, L"Add New Entry", bx, 66, bw);
        btn(IDC_BROWSE, L"Add From Folder...", bx, 100, bw, true);
        btn(IDC_UP, L"Move Up", bx, 134, bw);
        btn(IDC_DOWN, L"Move Down", bx, 168, bw);
        btn(IDC_REMOVE, L"Remove Entry", bx, 202, bw, false, true);
        btn(IDC_OK, L"OK", bx, 414, 90, true);
        btn(IDC_CANCEL, L"Cancel", bx + 96, 414, 90);

        rebuild();
    }

    static LRESULT CALLBACK EditProc(HWND h, UINT msg, WPARAM w, LPARAM l,
                                     UINT_PTR, DWORD_PTR ref) {
        auto* self = reinterpret_cast<Impl*>(ref);
        switch (msg) {
        case WM_GETDLGCODE:
            // Keep Enter inside the edit so it can commit the line.
            return DLGC_WANTALLKEYS | DefSubclassProc(h, msg, w, l);
        case WM_KEYDOWN:
            if (w == VK_RETURN) {
                self->commitEdit();
                return 0;
            }
            break;
        case WM_CHAR:
            if (w == L'\r') return 0;
            break;
        default:
            break;
        }
        return DefSubclassProc(h, msg, w, l);
    }

    // ----------------------------------------------------------------- input
    void onLButtonDown(POINT p) {
        for (const auto& b : buttons) {
            if (!b.enabled || !b.contains(p)) continue;
            switch (b.id) {
            case IDC_UPDATE: commitEdit(); break;
            case IDC_ADD: addEntry(editText()); break;
            case IDC_BROWSE: browse(); break;
            case IDC_UP: moveSel(-1); break;
            case IDC_DOWN: moveSel(+1); break;
            case IDC_REMOVE: removeSel(); break;
            case IDC_OK:
                accepted = true;
                DestroyWindow(hwnd);
                return; // window is gone; do not repaint
            case IDC_CANCEL:
                DestroyWindow(hwnd);
                return;
            default: break;
            }
            InvalidateRect(hwnd, nullptr, FALSE);
            return;
        }
    }

    void onMouseMove(POINT p) {
        int prevHover = -1, newHover = -1;
        for (const auto& b : buttons)
            if (b.contains(mouse)) prevHover = b.id;
        mouse = p;
        for (const auto& b : buttons)
            if (b.contains(mouse)) newHover = b.id;
        if (prevHover != newHover) InvalidateRect(hwnd, nullptr, FALSE);
    }

    LRESULT onCommand(WPARAM w) {
        const int id = LOWORD(w), code = HIWORD(w);
        if (id == IDC_LIST && code == LBN_SELCHANGE) {
            sel = static_cast<int>(SendMessageW(list, LB_GETCURSEL, 0, 0));
            if (sel >= 0) SetWindowTextW(edit, items[sel].c_str());
            updateButtonStates();
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (id == IDC_LIST && code == LBN_DBLCLK) {
            SetFocus(edit);
            SendMessageW(edit, EM_SETSEL, 0, static_cast<LPARAM>(-1));
            return 0;
        }
        return DefWindowProcW(hwnd, WM_COMMAND, w, 0);
    }

    // ---------------------------------------------------------------- painting
    void onDrawItem(const DRAWITEMSTRUCT* di) {
        if (di->CtlID != IDC_LIST || di->itemID == -1) return;
        const bool selected = (di->itemState & ODS_SELECTED) != 0;
        FillRect(di->hDC, &di->rcItem, selected ? selBrush : bkgBrush);
        SetTextColor(di->hDC, RGB(0xDC, 0xDC, 0xDC));
        SetBkMode(di->hDC, TRANSPARENT);
        SelectObject(di->hDC, font);
        wchar_t text[4096] = L"";
        SendMessageW(list, LB_GETTEXT, di->itemID, reinterpret_cast<LPARAM>(text));
        RECT r = di->rcItem;
        r.left += 6;
        DrawTextW(di->hDC, text, -1, &r, DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }

    void onPaint() {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        // Double buffered, like every other window here: the buttons' hover state
        // repaints the whole client on each mouse-over.
        HDC mem = CreateCompatibleDC(hdc);
        HBITMAP bmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
        HBITMAP oldBmp = static_cast<HBITMAP>(SelectObject(mem, bmp));
        {
            gp::Graphics g(mem);
            g.SetTextRenderingHint(gp::TextRenderingHintClearTypeGridFit);
            gp::SolidBrush bkg(Theme::kBkg);
            g.FillRectangle(&bkg, 0, 0, rc.right, rc.bottom);
            const gp::Font* f = makeFont(g, 12.0f, false);
            const std::wstring header =
                title + L" - one entry per line. Select a line to edit it.";
            drawText(g, gp::Rect(12, 8, 640, 20), header, *f, Theme::kTextDim);
            drawText(g, gp::Rect(12, 392, 442, 18),
                     L"Current entry (Enter applies it to the selected line):",
                     *f, Theme::kTextDim);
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
        self->onCreate(cs);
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
    case WM_COMMAND:
        return self->onCommand(w);
    case WM_DRAWITEM:
        self->onDrawItem(reinterpret_cast<DRAWITEMSTRUCT*>(l));
        return TRUE;
    case WM_MEASUREITEM:
        reinterpret_cast<MEASUREITEMSTRUCT*>(l)->itemHeight = 22;
        return TRUE;
    case WM_CTLCOLORSTATIC: {
        HDC dc = reinterpret_cast<HDC>(w);
        SetTextColor(dc, RGB(0xDC, 0xDC, 0xDC));
        SetBkColor(dc, RGB(0x1E, 0x1E, 0x1E));
        return reinterpret_cast<LRESULT>(self->bkgBrush);
    }
    case WM_CTLCOLOREDIT: {
        HDC dc = reinterpret_cast<HDC>(w);
        SetTextColor(dc, RGB(0xDC, 0xDC, 0xDC));
        SetBkColor(dc, RGB(0x25, 0x25, 0x26));
        return reinterpret_cast<LRESULT>(self->panelBrush);
    }
    case WM_CTLCOLORLISTBOX: {
        HDC dc = reinterpret_cast<HDC>(w);
        SetBkColor(dc, RGB(0x1E, 0x1E, 0x1E));
        return reinterpret_cast<LRESULT>(self->bkgBrush);
    }
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        EnableWindow(self->parent, TRUE);
        SetFocus(self->parent);
        return 0;
    default:
        return DefWindowProcW(hwnd, msg, w, l);
    }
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
bool DrivesDialog::edit(HWND parent, HINSTANCE instance,
                        std::vector<std::wstring>& drives, const wchar_t* title) {
    if (!ensureClassRegistered(instance)) return false;

    Impl impl;
    impl.items = drives;
    impl.title = title;

    // SHBrowseForFolder needs COM; tolerate an existing apartment.
    const HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool ownCom = SUCCEEDED(hr);

    // Fixed-size dialog (no resize border), centered over the parent.
    RECT frame{0, 0, 664, 454};
    AdjustWindowRect(&frame, WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN, FALSE);
    const int W = frame.right - frame.left, H = frame.bottom - frame.top;
    int x = CW_USEDEFAULT, y = CW_USEDEFAULT;
    RECT pr;
    if (GetWindowRect(parent, &pr)) {
        x = pr.left + ((pr.right - pr.left) - W) / 2;
        y = pr.top + ((pr.bottom - pr.top) - H) / 2;
        x = std::max(0, x);
        y = std::max(0, y);
    }
    const std::wstring caption = std::wstring(L"Edit ") + title;
    impl.hwnd = CreateWindowExW(
        0, kClassName, caption.c_str(),
        WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN, x, y, W, H,
        parent, nullptr, instance, &impl);
    if (!impl.hwnd) {
        if (ownCom) CoUninitialize();
        return false;
    }

    EnableWindow(parent, FALSE);
    ShowWindow(impl.hwnd, SW_SHOW);
    SetForegroundWindow(impl.hwnd);
    SetFocus(impl.list);

    MSG msg;
    while (IsWindow(impl.hwnd) && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(impl.hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    EnableWindow(parent, TRUE);
    if (ownCom) CoUninitialize();

    if (!impl.accepted) return false;
    drives = std::move(impl.items);
    return true;
}

} // namespace mo

