#include "gui/SettingsForm.h"

#include <algorithm>
#include <cwchar>
#include <cwctype>
#include <sstream>

namespace mo {

std::wstring trimBoth(const std::wstring& s) {
    size_t b = 0, e = s.size();
    while (b < e && std::iswspace(static_cast<wchar_t>(s[b]))) ++b;
    while (e > b && std::iswspace(static_cast<wchar_t>(s[e - 1]))) --e;
    return s.substr(b, e - b);
}

std::wstring formatNumber(double value, int decimals) {
    std::wostringstream os;
    os << std::fixed;
    os.precision(decimals > 0 ? decimals : 0);
    os << value;
    std::wstring s = os.str();
    if (decimals > 0) {
        while (!s.empty() && s.back() == L'0') s.pop_back();
        if (!s.empty() && s.back() == L'.') s.pop_back();
    }
    return s;
}

std::vector<int> rowButtonsFor(const SettingItem& item) {
    std::vector<int> kinds;
    if (!item.action.empty()) kinds.push_back(1);
    if (item.picker != SettingItem::kPickNone) kinds.push_back(0);
    if (item.kind == SettingItem::kInt || item.kind == SettingItem::kDouble) {
        kinds.push_back(3);
        kinds.push_back(2);
    }
    return kinds;
}

std::wstring rowButtonLabel(const SettingItem& item, int which) {
    switch (which) {
    case 0: return item.pickerLabel.empty() ? std::wstring(L"...") : item.pickerLabel;
    case 1: return item.actionLabel;
    case 2: return L"-";
    case 3: return L"+";
    default: return std::wstring();
    }
}

std::wstring joinList(const std::vector<std::wstring>& values) {
    std::wstring s;
    for (size_t i = 0; i < values.size(); ++i) {
        if (i) s += L"; ";
        s += values[i];
    }
    return s;
}

std::vector<std::wstring> splitList(const std::wstring& text) {
    std::vector<std::wstring> out;
    std::wstring cur;
    for (wchar_t ch : text) {
        if (ch == L';') {
            const std::wstring one = trimBoth(cur);
            if (!one.empty()) out.push_back(one);
            cur.clear();
        } else {
            cur += ch;
        }
    }
    const std::wstring last = trimBoth(cur);
    if (!last.empty()) out.push_back(last);
    return out;
}

int rowHeight(const SettingItem& item, int noteLines) {
    switch (item.kind) {
    case SettingItem::kHeading: return 30;
    // A note is drawn in the 11 px font, whose line box is 15 px tall; the extra
    // five keeps the last line off the row's bottom edge.
    case SettingItem::kNote:    return 15 * (noteLines > 1 ? noteLines : 1) + 5;
    case SettingItem::kCheck:   return 25;
    default:                    return 32;   // a field: the edit plus the gap
    }
}

int contentHeight(const std::vector<SettingItem>& items,
                  const std::vector<int>& noteLines) {
    int h = kPageTitleH;           // the dialog's own heading line, above the rows
    for (size_t i = 0; i < items.size(); ++i)
        h += rowHeight(items[i], i < noteLines.size() ? noteLines[i] : 1);
    return h + 6;
}

int settingsMaxScroll(int pageH, int bodyH) {
    const int rows = pageH - kPageTitleH;   // the heading line does not scroll
    return rows > bodyH ? rows - bodyH : 0;
}

SettingsThumb settingsThumb(int trackTop, int trackHeight, int bodyH, int pageH,
                            int scroll) {
    const int rows = pageH - kPageTitleH;
    if (trackHeight <= 0 || bodyH <= 0 || rows <= bodyH)
        return { trackTop, trackHeight };
    // The thumb's height is the body's share of the rows; it is never allowed to
    // vanish, and never allowed to grow past the track it is drawn in.
    const int height = std::min(
        trackHeight,
        std::max(kSettingsThumbMin, static_cast<int>(
            static_cast<long long>(trackHeight) * bodyH / rows)));
    const int maxTop = std::max(0, trackHeight - height);
    const int scrollable = std::max(1, rows - bodyH);
    const int at = std::min(scrollable, std::max(0, scroll));
    return { trackTop + static_cast<int>(static_cast<long long>(maxTop) * at /
                                         scrollable),
             height };
}

bool applyItemText(const SettingItem& item, const std::wstring& text, Config& cfg,
                   std::wstring& error) {
    if (item.setCustom) {
        item.setCustom(cfg, text);
        return true;
    }
    switch (item.kind) {
    case SettingItem::kInt: {
        if (!item.number) return true;
        const std::wstring t = trimBoth(text);
        wchar_t* end = nullptr;
        const double v = t.empty() ? 0.0 : std::wcstod(t.c_str(), &end);
        if (t.empty() || !end || *end != L'\0') {
            error = item.label + L" must be a whole number.";
            return false;
        }
        cfg.*(item.number) = static_cast<int>(std::clamp(v, item.lo, item.hi));
        return true;
    }
    case SettingItem::kDouble: {
        if (!item.real) return true;
        const std::wstring t = trimBoth(text);
        wchar_t* end = nullptr;
        const double v = t.empty() ? 0.0 : std::wcstod(t.c_str(), &end);
        if (t.empty() || !end || *end != L'\0') {
            error = item.label + L" must be a number.";
            return false;
        }
        cfg.*(item.real) = std::clamp(v, item.lo, item.hi);
        return true;
    }
    case SettingItem::kList:
        if (item.list) cfg.*(item.list) = splitList(text);
        return true;
    case SettingItem::kText:
    case SettingItem::kPath:
        if (item.text) cfg.*(item.text) = trimBoth(text);
        return true;
    default:
        return true;   // a heading, a note and a switch carry no field text
    }
}

std::wstring itemText(const SettingItem& item, const Config& cfg) {
    if (item.getCustom) return item.getCustom(cfg);
    switch (item.kind) {
    case SettingItem::kInt:
        return item.number ? std::to_wstring(cfg.*(item.number)) : std::wstring();
    case SettingItem::kDouble:
        return item.real ? formatNumber(cfg.*(item.real), item.decimals)
                         : std::wstring();
    case SettingItem::kList:
        return item.list ? joinList(cfg.*(item.list)) : std::wstring();
    case SettingItem::kText:
    case SettingItem::kPath:
        return item.text ? cfg.*(item.text) : std::wstring();
    default:
        return std::wstring();
    }
}

} // namespace mo
