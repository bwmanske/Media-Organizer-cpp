#include "gui/SettingsDialog.h"

#include <windowsx.h>

#include <commctrl.h>   // SetWindowSubclass

#include <algorithm>
#include <cwchar>
#include <cwctype>
#include <sstream>

#include "gui/AppArt.h"
#include "gui/FolderPick.h"
#include "gui/Theme.h"
#include "gui/Widgets.h"

namespace mo {

namespace {

enum DlgIds {
    IDC_OK = 1,
    IDC_CANCEL,
    // One id per in-row button, in the order the rows were built, so a click can
    // be turned back into (row, which button) with two lookups.
    IDC_ROW_BUTTON = 100,
};

// Geometry. Fixed pixels, like the rest of the program: the window is
// DPI-virtualized (96-px space, pixel-unit fonts), so a dialog drawn in the same
// space lines up with the window behind it.
constexpr wchar_t kClassName[] = L"MediaOrganizerSettingsDialog";
constexpr int kClientW = 620;
constexpr int kMargin = 16;
constexpr int kRight = kClientW - kMargin;
constexpr int kLabelX = kMargin;
// The label column's width and where the fields start are measured per page
// (Impl::labelW, Impl::ctrlX) from the longest name on it, so a page with short
// names keeps wide fields and a page with long ones keeps its names whole.
// The heading line above the rows is kPageTitleH (gui/SettingsForm.h): the page's
// height includes it, and buildRows starts the rows below it.
constexpr int kEditH = 22;
constexpr int kFootH = 44;      // OK / Cancel
constexpr int kStatusH = 20;    // the line that says why OK was refused
constexpr int kBtnW = 96;
constexpr int kBtnH = 28;

// A folder field that cannot be used gets a badge: a small red box with white text
// beside the field, saying what is wrong in one or two words. The red is the one the
// footer's error line is drawn in, so a marked row and the sentence under it read as
// one message.
constexpr COLORREF kBadgeBkg = RGB(0xC4, 0x3B, 0x3B);
constexpr COLORREF kBadgeText = RGB(0xFF, 0xFF, 0xFF);
constexpr int kBadgePad = 8;    // inside the box, either side of the word
constexpr int kBadgeGap = 6;    // between the box and the field it describes

// Gdiplus::Rect has no hit test the drawn controls can use directly, and they all
// answer this question.
bool rectContains(const gp::Rect& rc, POINT p) {
    return p.x >= rc.X && p.x < rc.X + rc.Width && p.y >= rc.Y &&
           p.y < rc.Y + rc.Height;
}

// The font a note is drawn in: 11 px Segoe UI, which is what makeFont(g, 11.0f,
// false) makes. A GDI copy of it exists only to measure how wide the text is.
HFONT makeSmallFont() {
    return CreateFontW(-11, 0, 0, 0, FW_REGULAR, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                       OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                       DEFAULT_GUI_FONT, L"Segoe UI");
}

// The same for a row's label: 12 px Segoe UI, the font makeFont(g, 12.0f, false)
// draws it in.
HFONT makeUiFont() {
    return CreateFontW(-12, 0, 0, 0, FW_REGULAR, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                       OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                       DEFAULT_GUI_FONT, L"Segoe UI");
}

// The badge's font: 10 px bold Segoe UI - short enough that "No HandBrakeCLI" sits
// beside a field without squeezing it into a strip. A badge is a real child window,
// so this is both the font it is drawn in and the font its text is measured in.
HFONT makeBadgeFont() {
    return CreateFontW(-10, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                       OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                       DEFAULT_GUI_FONT, L"Segoe UI");
}

// How many lines a note's text takes when wrapped to `width`. Words are walked and
// each one measured in the font the note will be drawn in, because a note cut to
// one line loses the part that explains a setting - and a page's height has to be
// known before the window that draws it exists.
int measureNoteLines(HDC hdc, HFONT font, const std::wstring& text, int width) {
    HFONT previous = static_cast<HFONT>(SelectObject(hdc, font));
    SIZE space{};
    GetTextExtentPoint32W(hdc, L" ", 1, &space);
    int lines = 1, used = 0;
    size_t i = 0;
    while (i < text.size()) {
        while (i < text.size() && iswspace(text[i])) ++i;
        const size_t start = i;
        while (i < text.size() && !iswspace(text[i])) ++i;
        if (start == i) break;
        SIZE word{};
        GetTextExtentPoint32W(hdc, text.c_str() + start, static_cast<int>(i - start),
                              &word);
        const int add = used == 0 ? word.cx : word.cx + space.cx;
        if (used != 0 && used + add > width) {
            ++lines;
            used = word.cx;
        } else {
            used += add;
        }
    }
    SelectObject(hdc, previous);
    return lines;
}

// One entry per item: how tall its text's wrapping makes a note. Fields, headings
// and switches answer 1, which rowHeight ignores.
std::vector<int> noteLineCounts(const std::vector<SettingItem>& items, HDC hdc,
                                HFONT font) {
    std::vector<int> counts(items.size(), 1);
    for (size_t i = 0; i < items.size(); ++i)
        if (items[i].kind == SettingItem::kNote)
            counts[i] = measureNoteLines(hdc, font, items[i].label,
                                         kRight - kLabelX - 4);
    return counts;
}

// The widest label of the rows that have a label beside a field. A switch's text
// belongs to its box, and a heading or note runs the full width, so neither takes
// part: the question is only how wide the label column has to be for no row to be
// read as "Movie height p".
int widestFieldLabel(const std::vector<SettingItem>& items, HDC hdc, HFONT font) {
    HFONT previous = static_cast<HFONT>(SelectObject(hdc, font));
    int widest = 0;
    for (const auto& it : items) {
        if (it.kind != SettingItem::kText && it.kind != SettingItem::kPath &&
            it.kind != SettingItem::kList && it.kind != SettingItem::kInt &&
            it.kind != SettingItem::kDouble)
            continue;
        SIZE sz{};
        GetTextExtentPoint32W(hdc, it.label.c_str(), static_cast<int>(it.label.size()),
                              &sz);
        widest = std::max(widest, static_cast<int>(sz.cx));  // cx is a LONG
    }
    SelectObject(hdc, previous);
    return widest;
}

} // namespace

// -------------------------------------------------------------------- the window

namespace {

// One row, laid out: the y it starts at, and the rects its controls occupy in
// unscrolled page space (the layout pass subtracts the scroll).
struct RowView {
    int y = 0;
    int h = 0;
    gp::Rect label{0, 0, 0, 0};
    gp::Rect field{0, 0, 0, 0};      // the edit, or the checkbox
    std::vector<gp::Rect> buttons;   // picker / action / steppers, left to right
};

struct RowButton {
    int row = -1;
    int which = 0;   // 0 picker, 1 action, 2 stepper down, 3 stepper up
};

struct Impl {
    HWND hwnd = nullptr, parent = nullptr;
    HINSTANCE instance = nullptr;
    HFONT font = nullptr, badgeFont = nullptr;
    HBRUSH bkgBrush = nullptr, panelBrush = nullptr, badgeBrush = nullptr;
    std::wstring title;            // the caption: "Settings - Connections"
    std::wstring heading;          // the bold line over the rows: "Connections"
    std::vector<SettingItem> items;
    std::vector<HWND> edits;         // parallel to items; null where there is none
    std::vector<RowView> views;      // parallel to items
    // The folder rows, checked: `checks` is what each answer said, `badges` the red
    // box that says it out loud, and `badgeW` how wide that box is - which is what
    // the field's width is shortened by. All parallel to items.
    std::vector<FieldCheck> checks;
    std::vector<HWND> badges;
    std::vector<int> badgeW;
    std::vector<RowButton> rowButtons;
    std::vector<Button> buttons;     // OK, Cancel, and the in-row ones
    Config staged;
    SettingsDialog::Host host;
    bool writesSecrets = false;
    int scroll = 0, pageH = 0, viewH = 0;
    int labelW = 200, ctrlX = 222;   // measured from the page's own labels
    POINT mouse{-1, -1};
    std::wstring status;
    int statusLevel = 1;
    int markedRows = 0;      // the rows wearing a badge, which is what the footer counts
    bool accepted = false;
    bool closing = false;    // WM_DESTROY has been seen; nothing is asked of the fields

    // ---------------------------------------------------------------- setup
    void buildRows() {
        views.assign(items.size(), RowView{});
        rowButtons.clear();
        // Notes are measured before anything is placed: their wrapped height is
        // part of every row below them. The label column is measured in the same
        // pass, and for the same reason - the rows below depend on it.
        HDC hdc = GetDC(hwnd);
        HFONT smallFont = makeSmallFont();   // 'small' is a macro in the Windows headers (rpcndr.h)
        const std::vector<int> notes = noteLineCounts(items, hdc, smallFont);
        DeleteObject(smallFont);
        HFONT ui = makeUiFont();
        const int widest = widestFieldLabel(items, hdc, ui);
        DeleteObject(ui);
        ReleaseDC(hwnd, hdc);
        // Six pixels of slack for the difference between a GDI measurement and the
        // Gdiplus drawing of the same text, and a cap so one long name cannot push
        // the fields into a narrow strip.
        labelW = std::clamp(widest + 6, 150, 280);
        ctrlX = kLabelX + labelW + 16;
        // Below the heading line the dialog draws for the page. Starting at 8
        // instead would put the first row's label under that heading.
        int y = kPageTitleH;
        for (size_t i = 0; i < items.size(); ++i) {
            const SettingItem& it = items[i];
            RowView& v = views[i];
            v.y = y;
            v.h = rowHeight(it, notes[i]);
            const int cy = y + (v.h - kEditH) / 2;
            v.label = gp::Rect(kLabelX, y, labelW, v.h);
            // Buttons sit at the right of the row; the field takes what is left.
            int right = kRight;
            auto takeButton = [&](gp::Rect rc, int which) {
                v.buttons.push_back(rc);
                RowButton rb;
                rb.row = static_cast<int>(i);
                rb.which = which;
                rowButtons.push_back(rb);
                right = rc.X - 4;
            };
            // The row's buttons, right to left: its own command, its picker, and a
            // number's "+" then "-" - so the pair reads "- +" beside the field.
            for (int which : rowButtonsFor(it)) {
                gp::Rect rc = gp::Rect(right - 22, cy, 22, kEditH);
                if (which == 1)
                    rc = gp::Rect(right - 96, cy, 96, kEditH);
                else if (which == 0) {
                    const int w = it.pickerLabel.empty() ? 40 : 96;
                    rc = gp::Rect(right - w, cy, w, kEditH);
                }
                takeButton(rc, which);
            }
            const int fieldW = std::max(120, right - ctrlX);
            v.field = gp::Rect(ctrlX, cy,
                               it.kind == SettingItem::kCheck ? kRight - ctrlX : fieldW,
                               kEditH);
            y += v.h;
        }
        pageH = y + 6;
    }

    void onCreate(CREATESTRUCTW* cs) {
        font = CreateFontW(-12, 0, 0, 0, FW_REGULAR, FALSE, FALSE, FALSE,
                           DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                           CLEARTYPE_QUALITY, DEFAULT_GUI_FONT, L"Segoe UI");
        bkgBrush = CreateSolidBrush(RGB(0x1E, 0x1E, 0x1E));
        panelBrush = CreateSolidBrush(RGB(0x25, 0x25, 0x26));
        badgeBrush = CreateSolidBrush(kBadgeBkg);

        buildRows();

        // One edit per field row, in page order, so Tab walks the page the way it
        // reads. Values come from the staged Config, which was loaded from disk.
        edits.assign(items.size(), nullptr);
        for (size_t i = 0; i < items.size(); ++i) {
            const SettingItem& it = items[i];
            if (it.kind == SettingItem::kHeading || it.kind == SettingItem::kNote ||
                it.kind == SettingItem::kCheck)
                continue;
            HWND e = CreateWindowExW(
                WS_EX_CLIENTEDGE, L"EDIT", L"",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                0, 0, 10, 10, hwnd, nullptr, cs->hInstance, nullptr);
            SendMessageW(e, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
            SetWindowTextW(e, itemText(it, staged).c_str());
            // The wheel has to scroll the page even when the pointer is over a
            // field, and Enter has to mean OK whatever has the caret.
            SetWindowSubclass(e, EditProc, 1, reinterpret_cast<DWORD_PTR>(this));
            edits[i] = e;
        }

        // One badge per folder row - created now and shown only while its row is
        // marked. It is a real child window for the same reason the fields are: the
        // box and the field it describes cannot share a pixel, and the field gives
        // that room up to it in positionControls.
        checks.assign(items.size(), FieldCheck{});
        badges.assign(items.size(), nullptr);
        badgeW.assign(items.size(), 0);
        badgeFont = makeBadgeFont();
        for (size_t i = 0; i < items.size(); ++i) {
            if (!items[i].check) continue;
            badges[i] = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | SS_CENTER,
                                        0, 0, 0, 0, hwnd, nullptr, cs->hInstance,
                                        nullptr);
            SendMessageW(badges[i], WM_SETFONT, reinterpret_cast<WPARAM>(badgeFont),
                         TRUE);
        }

        auto addBtn = [&](int id, const std::wstring& label, gp::Rect rc,
                          bool primary = false) {
            Button b;
            b.id = id;
            b.label = label;
            b.primary = primary;
            b.rc = rc;
            buttons.push_back(b);
        };
        // In-row buttons, in row order: the id says which row and which button.
        for (size_t r = 0; r < views.size(); ++r) {
            for (size_t b = 0; b < views[r].buttons.size(); ++b) {
                const int id = IDC_ROW_BUTTON
                             + static_cast<int>(r) * 4
                             + static_cast<int>(b);
                // Which button this is belongs to the row, not to its place in the
                // page's whole list of buttons: a page whose early rows carry pickers
                // would otherwise label a later row's stepper "...".
                const int idx = buttonIndex(static_cast<int>(r), static_cast<int>(b));
                if (idx < 0) continue;
                const int which = rowButtons[static_cast<size_t>(idx)].which;
                addBtn(id, rowButtonLabel(items[r], which), views[r].buttons[b]);
            }
        }
        addBtn(IDC_OK, L"OK", gp::Rect(kRight - 2 * kBtnW - 8, 0, kBtnW, kBtnH), true);
        addBtn(IDC_CANCEL, L"Cancel", gp::Rect(kRight - kBtnW, 0, kBtnW, kBtnH));

        // Which folder rows are already unusable, and where that leaves the fields -
        // this lays the children out as well as marking them.
        revalidate();
    }

    // Where every child and drawn control sits, for the current scroll.
    void positionControls() {
        const int bodyBottom = clientH() - kFootH;
        for (size_t i = 0; i < items.size(); ++i) {
            if (!edits[i]) continue;
            const RowView& v = views[i];
            const int y = v.field.Y - scroll;
            // A real edit window cannot be clipped by the paint region, so one that
            // has been scrolled out of the body - behind the heading, or behind the
            // footer - is hidden instead. SW_SHOWNA, because showing it again must
            // not take the focus back from the field being typed in.
            if (y + kEditH <= kPageTitleH || y >= bodyBottom) {
                ShowWindow(edits[i], SW_HIDE);
                if (badges[i]) ShowWindow(badges[i], SW_HIDE);
                continue;
            }
            // A marked row hands the right-hand end of its field to its badge, so the
            // box never sits on top of what was typed.
            int w = v.field.Width;
            if (badgeW[i]) w -= badgeW[i] + kBadgeGap;
            ShowWindow(edits[i], SW_SHOWNA);
            SetWindowPos(edits[i], nullptr, v.field.X, y, w, kEditH,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            if (!badges[i]) continue;
            if (!badgeW[i]) {
                ShowWindow(badges[i], SW_HIDE);
                continue;
            }
            const gp::Rect rc = badgeRc(i);
            ShowWindow(badges[i], SW_SHOWNA);
            SetWindowPos(badges[i], nullptr, rc.X, rc.Y - scroll, rc.Width, rc.Height,
                         SWP_NOZORDER | SWP_NOACTIVATE);
        }
        for (auto& b : buttons) {
            const int id = b.id;
            if (id >= IDC_ROW_BUTTON) {
                const int row = (id - IDC_ROW_BUTTON) / 4;
                const int nth = (id - IDC_ROW_BUTTON) % 4;
                if (row < static_cast<int>(views.size()) &&
                    nth < static_cast<int>(views[row].buttons.size())) {
                    const gp::Rect& src = views[row].buttons[nth];
                    b.rc = gp::Rect(src.X, src.Y - scroll, src.Width, src.Height);
                }
                continue;
            }
            const int y = clientH() - kFootH;
            b.rc = gp::Rect(b.rc.X, y, b.rc.Width, b.rc.Height);
        }
    }

    int clientH() const {
        RECT rc{0, 0, 0, 0};
        if (hwnd) GetClientRect(hwnd, &rc);
        return rc.bottom;
    }

    int bodyH() const {
        return std::max(0, clientH() - kFootH - kPageTitleH);
    }

    int maxScroll() const { return settingsMaxScroll(pageH, bodyH()); }

    // ---------------------------------------------------------------- badges
    // Where a row's badge sits: hard against the row's leftmost button, or against
    // the end of its field when the row has none. Page coordinates, so the caller
    // subtracts the scroll from the y as it does for a field.
    gp::Rect badgeRc(size_t i) const {
        const RowView& v = views[i];
        const int right = v.buttons.empty() ? kRight : v.buttons.front().X - 4;
        return gp::Rect(right - badgeW[i], v.field.Y, badgeW[i], kEditH);
    }

    // A badge is as wide as its word, measured in the font it is drawn in, plus the
    // box's padding - which is also the room the field has to give up.
    void measureBadges() {
        for (size_t i = 0; i < items.size(); ++i) {
            badgeW[i] = 0;
            if (checks[i].badge.empty()) continue;
            HDC hdc = GetDC(hwnd);
            HFONT previous = static_cast<HFONT>(SelectObject(hdc, badgeFont));
            SIZE sz{};
            GetTextExtentPoint32W(hdc, checks[i].badge.c_str(),
                                  static_cast<int>(checks[i].badge.size()), &sz);
            SelectObject(hdc, previous);
            ReleaseDC(hwnd, hdc);
            badgeW[i] = static_cast<int>(sz.cx) + kBadgePad * 2;   // cx is a LONG
        }
    }

    // A sentence cut to what the footer's one line can hold. A folder's whole
    // sentence is longer than that line on purpose - it names the path and says what
    // to do about it - so drawing it whole is not possible; drawing it up to the last
    // word that fits, and marking the cut, is. The activity log keeps the whole
    // sentence when OK stores the page.
    std::wstring fitLine(const std::wstring& text, int maxWidth) const {
        HDC hdc = GetDC(hwnd);
        // Not named "small": rpcndr.h defines that word as a macro for `char`.
        HFONT smallFont = makeSmallFont();
        HFONT previous = static_cast<HFONT>(SelectObject(hdc, smallFont));
        SIZE sz{};
        GetTextExtentPoint32W(hdc, text.c_str(), static_cast<int>(text.size()), &sz);
        std::wstring out = text;
        if (static_cast<int>(sz.cx) > maxWidth) {
            out.clear();
            size_t at = 0;
            while (at < text.size()) {
                const size_t space = text.find(L' ', at);
                const size_t end = space == std::wstring::npos ? text.size() : space;
                const std::wstring word = text.substr(at, end - at);
                const std::wstring trial = out.empty() ? word : out + L" " + word;
                // Measured with three dots rather than one: wider, so the line that
                // is kept always fits the ellipsis it is drawn with.
                GetTextExtentPoint32W(hdc, (trial + L"...").c_str(),
                                      static_cast<int>(trial.size()) + 3, &sz);
                if (static_cast<int>(sz.cx) > maxWidth) break;
                out = trial;
                if (space == std::wstring::npos) break;
                at = space + 1;
            }
            out += L"…";
        }
        SelectObject(hdc, previous);
        DeleteObject(smallFont);
        ReleaseDC(hwnd, hdc);
        return out;
    }

    // Asks every folder row on the page whether the value on its screen can be used,
    // and marks the rows that cannot. Not asked on every keystroke: half a path typed
    // one character at a time is not yet a folder, and a share that is not answering
    // takes a moment to say so. It is asked when the dialog opens, when a field is
    // left, when a folder is picked or its list edited, and again before OK stores.
    void revalidate() {
        std::wstring first;
        int marked = 0;
        for (size_t i = 0; i < items.size(); ++i) {
            checks[i] = FieldCheck{};
            if (!items[i].check) continue;
            // The row's own text rather than the staged value: the badge describes
            // what is on the screen, and typing has not been staged yet.
            std::wstring ignored;
            applyItemText(items[i], editText(static_cast<int>(i)), staged, ignored);
            checks[i] = items[i].check(staged);
            if (badges[i]) SetWindowTextW(badges[i], checks[i].badge.c_str());
            if (!checks[i].bad()) continue;
            ++marked;
            if (first.empty()) first = checks[i].detail;
        }
        measureBadges();
        positionControls();
        // The footer says which row is marked and why; once the last mark goes, the
        // sentence goes with it.
        if (marked) {
            status = first;
            statusLevel = 3;
        } else if (markedRows) {
            status.clear();
            statusLevel = 1;
        }
        markedRows = marked;
        InvalidateRect(hwnd, nullptr, FALSE);
    }

    // Which row a field belongs to, for the notification that says it lost the caret.
    int rowOfEdit(HWND h) const {
        for (size_t i = 0; i < edits.size(); ++i)
            if (edits[i] == h) return static_cast<int>(i);
        return -1;
    }

    void setScroll(int to) {
        scroll = std::clamp(to, 0, maxScroll());
        positionControls();
        InvalidateRect(hwnd, nullptr, FALSE);
    }

    // ---------------------------------------------------------------- values
    void stageValues(std::wstring& errOut) {
        for (size_t i = 0; i < items.size(); ++i) {
            if (!edits[i]) continue;
            wchar_t buf[8192] = L"";
            GetWindowTextW(edits[i], buf, 8192);
            std::wstring err;
            if (!applyItemText(items[i], buf, staged, err)) {
                errOut = err;
                return;
            }
            // A number the dialog clamped should read as the value that was
            // stored, not as what was typed.
            if (items[i].kind == SettingItem::kInt ||
                items[i].kind == SettingItem::kDouble)
                SetWindowTextW(edits[i], itemText(items[i], staged).c_str());
        }
    }

    // Stores this page's settings. The staged Config was read from disk when the
    // dialog opened and only this page's rows were touched, so writing the whole
    // file again leaves every other setting as it was - which is what "each
    // dialog saves its own settings" means here.
    bool store() {
        std::wstring err;
        bool ok = host.save ? host.save(staged, err) : true;
        if (ok && writesSecrets && host.saveSecrets)
            ok = host.saveSecrets(staged, err);
        if (host.log)
            host.log(ok ? 1 : 3,
                     ok ? L"Settings saved." : L"Could not save settings: " + err);
        if (!ok) {
            status = L"Could not save: " + err;
            statusLevel = 3;
        }
        return ok;
    }

    // A row's button: the picker, the test, or a stepper.
    void onRowButton(int row, int which) {
        const SettingItem& it = items[row];
        std::wstring err;
        stageValues(err);   // keep the other fields' typing, whatever happens next
        if (which == 1) {
            // A test reads its settings from disk, so the page is stored first:
            // otherwise the button checks what was there before the edit, not what
            // is on the screen.
            if (!store()) return;
            if (host.runAction) host.runAction(it.action);
            return;
        }
        if (which == 0) {
            const HWND owner = hwnd;
            if (it.picker == SettingItem::kPickFolder) {
                const std::wstring picked =
                    pickFolder(owner, editText(row), it.pickerTitle.c_str());
                if (!picked.empty()) SetWindowTextW(edits[row], picked.c_str());
            } else if (it.picker == SettingItem::kPickFile) {
                const std::wstring picked =
                    pickFile(owner, editText(row), it.pickerTitle.c_str());
                if (!picked.empty()) SetWindowTextW(edits[row], picked.c_str());
            } else if (it.picker == SettingItem::kPickList && host.editList) {
                const std::vector<std::wstring> now = splitList(editText(row));
                const std::vector<std::wstring> next =
                    host.editList(now, it.pickerTitle);
                SetWindowTextW(edits[row], joinList(next).c_str());
            }
            // A folder just picked, or a list just edited, is the one moment the value
            // is known to be whole: ask about it now rather than after a click
            // somewhere else.
            revalidate();
            return;
        }
        // A stepper: move the number by the row's step, inside its own range.
        const double step = it.step != 0.0 ? it.step : 1.0;
        const double dir = which == 3 ? 1.0 : -1.0;
        double cur = 0.0;
        if (it.kind == SettingItem::kInt && it.number) cur = static_cast<double>(staged.*(it.number));
        if (it.kind == SettingItem::kDouble && it.real) cur = staged.*(it.real);
        if (it.kind == SettingItem::kInt && it.number) staged.*(it.number) =
            static_cast<int>(std::clamp(cur + dir * step, it.lo, it.hi));
        if (it.kind == SettingItem::kDouble && it.real)
            staged.*(it.real) = std::clamp(cur + dir * step, it.lo, it.hi);
        const std::wstring shown = itemText(it, staged);
        SetWindowTextW(edits[row], shown.c_str());
    }

    std::wstring editText(int row) {
        if (!edits[row]) return std::wstring();
        wchar_t buf[8192] = L"";
        GetWindowTextW(edits[row], buf, 8192);
        return buf;
    }

    static LRESULT CALLBACK EditProc(HWND h, UINT msg, WPARAM w, LPARAM l,
                                     UINT_PTR, DWORD_PTR ref) {
        auto* self = reinterpret_cast<Impl*>(ref);
        switch (msg) {
        case WM_MOUSEWHEEL:
            // The page scrolls, not the field: these are one-line edits.
            return SendMessageW(self->hwnd, msg, w, l);
        case WM_KEYDOWN:
            if (w == VK_RETURN) {
                SendMessageW(self->hwnd, WM_COMMAND, IDC_OK, 0);
                return 0;
            }
            break;
        default:
            break;
        }
        return DefSubclassProc(h, msg, w, l);
    }

    // ---------------------------------------------------------------- input
    void onLButtonDown(POINT p) {
        for (const auto& b : buttons) {
            if (!b.contains(p)) continue;
            if (b.id == IDC_OK) {
                std::wstring err;
                stageValues(err);
                if (!err.empty()) {
                    status = err;
                    statusLevel = 3;
                    InvalidateRect(hwnd, nullptr, FALSE);
                    return;
                }
                // Asked once more, so that a mark on the screen is a mark on what is
                // about to be stored. A folder that cannot be opened is still stored -
                // it may be a drive that is not plugged in this minute - but the log
                // says so as well as the row wearing red.
                revalidate();
                if (!store()) {
                    InvalidateRect(hwnd, nullptr, FALSE);
                    return;
                }
                if (markedRows && host.log)
                    host.log(2, L"Saved, with " + std::to_wstring(markedRows) +
                                L" folder setting(s) marked in red: " + status);
                accepted = true;
                DestroyWindow(hwnd);
                return;    // the window is gone; do not repaint
            }
            if (b.id == IDC_CANCEL) {
                DestroyWindow(hwnd);
                return;
            }
            if (b.id >= IDC_ROW_BUTTON) {
                const int n = b.id - IDC_ROW_BUTTON;
                const int row = n / 4, nth = n % 4;
                const int index = buttonIndex(row, nth);
                if (index >= 0)
                    onRowButton(row, rowButtons[static_cast<size_t>(index)].which);
                InvalidateRect(hwnd, nullptr, FALSE);
                return;
            }
        }
        for (size_t i = 0; i < items.size(); ++i) {
            if (items[i].kind != SettingItem::kCheck || !items[i].flag) continue;
            if (!rectContains(checkRc(static_cast<int>(i)), p)) continue;
            bool& on = staged.*(items[i].flag);
            on = !on;
            InvalidateRect(hwnd, nullptr, FALSE);
            return;
        }
    }

    // The row's checkbox, where it is drawn right now. The whole row is the
    // target, not the 16 px box, which is what makes a long list of switches easy
    // to click.
    gp::Rect checkRc(int i) const {
        const RowView& v = views[static_cast<size_t>(i)];
        return gp::Rect(v.field.X, v.field.Y - scroll, v.field.Width, v.h);
    }

    // In-row buttons are numbered by the order they were taken from the row, and
    // rowButtons was filled in that same order per row; find the entry for
    // (row, nth).
    int buttonIndex(int row, int nth) const {
        int seen = 0;
        for (size_t i = 0; i < rowButtons.size(); ++i) {
            if (rowButtons[i].row != row) continue;
            if (seen == nth) return static_cast<int>(i);
            ++seen;
        }
        return -1;
    }

    void onMouseMove(POINT p) {
        auto hotAt = [&](POINT q) {
            for (const auto& b : buttons)
                if (b.contains(q)) return true;
            for (size_t i = 0; i < items.size(); ++i)
                if (items[i].kind == SettingItem::kCheck &&
                    rectContains(checkRc(static_cast<int>(i)), q))
                    return true;
            return false;
        };
        const bool before = hotAt(mouse);
        mouse = p;
        if (before != hotAt(p)) InvalidateRect(hwnd, nullptr, FALSE);
    }

    void onWheel(int delta) {
        if (!maxScroll()) return;
        setScroll(scroll - (delta / WHEEL_DELTA) * kSettingsWheelStep);
    }

    // ---------------------------------------------------------------- painting
    void onPaint() {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        // Double buffered, like the main window and the About box: the dialog
        // repaints whenever the pointer moves over a control, and drawing to the
        // window DC directly would flicker at every one of those.
        HDC mem = CreateCompatibleDC(hdc);
        HBITMAP bmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
        HBITMAP oldBmp = static_cast<HBITMAP>(SelectObject(mem, bmp));
        {
            gp::Graphics g(mem);
            g.SetTextRenderingHint(gp::TextRenderingHintClearTypeGridFit);
            gp::SolidBrush bkg(Theme::kBkg);
            g.FillRectangle(&bkg, 0, 0, rc.right, rc.bottom);

            const gp::Font* f = makeFont(g, 12.0f, false);
            const gp::Font* fBold = makeFont(g, 12.0f, true);
            const gp::Font* fSmall = makeFont(g, 11.0f, false);

            // The body is clipped to the space between the heading and the buttons,
            // so a page longer than the window can neither draw over the heading
            // nor over OK and Cancel.
            const int bodyBottom = rc.bottom - kFootH;
            gp::Region before;
            g.GetClip(&before);

            drawText(g, gp::Rect(kMargin, 6, kClientW - 2 * kMargin, 22), heading,
                     *fBold, Theme::kText);

            g.SetClip(gp::Rect(0, kPageTitleH, rc.right, bodyBottom - kPageTitleH));
            for (size_t i = 0; i < items.size(); ++i)
                drawRow(g, items[i], views[i], *f, *fBold, *fSmall);
            for (const auto& b : buttons)
                if (b.id >= IDC_ROW_BUTTON) b.draw(g, mouse);

            if (maxScroll()) drawScroll(g, rc);
            g.SetClip(&before);

            // The footer: a rule, any message, and the two buttons.
            gp::Pen line(Theme::kBorder, 1.0f);
            g.DrawLine(&line, kMargin, bodyBottom, kRight, bodyBottom);
            if (!status.empty()) {
                const int w = kRight - kMargin - 210;
                drawText(g, gp::Rect(kMargin, bodyBottom + 6, w, kStatusH),
                         fitLine(status, w), *fSmall,
                         statusLevel >= 3 ? Theme::kDangerHover : Theme::kTextDim);
            }
            for (const auto& b : buttons)
                if (b.id < IDC_ROW_BUTTON) b.draw(g, mouse);
        }
        BitBlt(hdc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
        SelectObject(mem, oldBmp);
        DeleteObject(bmp);
        DeleteDC(mem);
        EndPaint(hwnd, &ps);
    }

    void drawRow(gp::Graphics& g, const SettingItem& it, const RowView& v,
                 const gp::Font& f, const gp::Font& fBold, const gp::Font& fSmall) {
        const int y = v.y - scroll;
        if (y + v.h < 0 || y > clientH()) return;
        switch (it.kind) {
        case SettingItem::kHeading: {
            drawText(g, gp::Rect(kLabelX, y, kRight - kLabelX, v.h - 6), it.label,
                     fBold, Theme::kText);
            gp::Pen pen(Theme::kBorder, 1.0f);
            g.DrawLine(&pen, kLabelX, y + v.h - 5, kRight, y + v.h - 5);
            break;
        }
        case SettingItem::kNote:
            drawText(g, gp::Rect(kLabelX, y, kRight - kLabelX, v.h), it.label,
                     fSmall, Theme::kTextDim);
            break;
        case SettingItem::kCheck: {
            CheckBox c;
            c.label = it.label;
            c.rc = gp::Rect(v.field.X, y, v.field.Width, v.h);
            c.state = it.flag ? &(staged.*(it.flag)) : nullptr;
            c.draw(g, mouse);
            break;
        }
        default:
            drawText(g, gp::Rect(kLabelX, y, labelW, v.h), it.label, f, Theme::kText);
            break;
        }
    }

    void drawScroll(gp::Graphics& g, const RECT& /*rc*/) {
        // The track runs the length of the body: below the heading, above the
        // buttons. The thumb's height is the share of the page that is showing.
        const int body = bodyH();
        const int track = kClientW - kSettingsBarWidth;
        gp::SolidBrush bg(Theme::kPanel);
        g.FillRectangle(&bg, track, kPageTitleH, kSettingsBarWidth, body);
        const SettingsThumb thumb = settingsThumb(kPageTitleH, body, body, pageH,
                                                  scroll);
        gp::SolidBrush brush(Theme::kGridline);
        g.FillRectangle(&brush, track + 1, thumb.top, kSettingsBarWidth - 2,
                        thumb.height);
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
    case WM_MOUSEWHEEL:
        self->onWheel(GET_WHEEL_DELTA_WPARAM(w));
        return 0;
    case WM_COMMAND:
        // A field losing the caret is finished with, so this is the moment to ask
        // whether what it holds names a folder that can be used.
        if (!self->closing && HIWORD(w) == EN_KILLFOCUS &&
            self->rowOfEdit(reinterpret_cast<HWND>(l)) >= 0)
            self->revalidate();
        break;
    case WM_KEYDOWN:
        if (w == VK_ESCAPE) {
            DestroyWindow(hwnd);
            return 0;
        }
        break;
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        self->closing = true;     // no more checking a field that is going away
        EnableWindow(self->parent, TRUE);
        SetFocus(self->parent);
        return 0;
    case WM_CTLCOLORSTATIC: {
        HDC dc = reinterpret_cast<HDC>(w);
        const HWND who = reinterpret_cast<HWND>(l);
        // A badge is a static too, and paints itself red with white words.
        for (HWND b : self->badges) {
            if (b != who) continue;
            SetTextColor(dc, kBadgeText);
            SetBkColor(dc, kBadgeBkg);
            return reinterpret_cast<LRESULT>(self->badgeBrush);
        }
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
    default:
        return DefWindowProcW(hwnd, msg, w, l);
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
    wc.hIcon = AppArt::icon(32);
    wc.hIconSm = AppArt::icon(16);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kClassName;
    registered = RegisterClassExW(&wc) != 0;
    return registered;
}

} // namespace

// static
void SettingsDialog::show(HWND parent, HINSTANCE instance, const std::wstring& caption,
                          const std::wstring& heading,
                          const std::vector<SettingItem>& items, const Host& host,
                          bool writesSecrets) {
    if (!ensureClassRegistered(instance)) return;

    Impl impl;
    impl.title = caption;
    impl.heading = heading;
    impl.items = items;
    impl.host = host;
    impl.writesSecrets = writesSecrets;
    if (host.load) impl.staged = host.load();

    // Tall enough for the page, capped at the work area: a page that does not fit
    // scrolls (see Impl::maxScroll), which is how a long page still reaches the
    // screen on a small monitor. The notes are measured with a temporary font and
    // the screen DC, because the page's height decides the window's.
    HFONT smallFont = makeSmallFont();
    HDC screen = GetDC(nullptr);
    const std::vector<int> notes = noteLineCounts(items, screen, smallFont);
    ReleaseDC(nullptr, screen);
    DeleteObject(smallFont);
    const int need = contentHeight(items, notes) + kFootH + kStatusH;
    int workH = 900;
    RECT wa{};
    if (SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0)) workH = wa.bottom - wa.top;
    const int clientH = std::min(need, workH - 60);

    RECT frame{0, 0, kClientW, clientH};
    AdjustWindowRect(&frame, WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN, FALSE);
    const int W = frame.right - frame.left, H = frame.bottom - frame.top;
    int x = CW_USEDEFAULT, y = CW_USEDEFAULT;
    RECT pr;
    if (GetWindowRect(parent, &pr)) {
        // static_cast<int>: the rect's members are LONG, and std::max (NOMINMAX is
        // defined) wants both sides of one comparison to be the same type.
        x = std::max(0, static_cast<int>(pr.left + ((pr.right - pr.left) - W) / 2));
        y = std::max(0, static_cast<int>(pr.top + ((pr.bottom - pr.top) - H) / 2));
    }

    impl.hwnd = CreateWindowExW(
        0, kClassName, caption.c_str(), WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN,
        x, y, W, H, parent, nullptr, instance, &impl);
    if (!impl.hwnd) return;

    EnableWindow(parent, FALSE);
    ShowWindow(impl.hwnd, SW_SHOW);
    SetForegroundWindow(impl.hwnd);
    // Focus the first field, so Tab and Enter work from the moment it opens.
    for (HWND e : impl.edits)
        if (e) { SetFocus(e); break; }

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
