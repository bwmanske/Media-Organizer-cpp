#pragma once
// How the grid labels the columns a job's report carries, and how wide each one
// starts.
//
// A job names its columns the way a database and a CSV name them - `file_path`,
// `media_type`, `quarantine_reason` - because those names are stable, appear in
// the report files on disk, and are what `--cli` output and the specs quote. The
// grid is a different reader: the same header has to be legible at a glance in a
// window, and it sits beside the words the staged plan has always used (`file`,
// `to`, `why`). One spelling in both places would be wrong somewhere, so the job
// keeps its names and the grid translates them here. Header-only, like the rest
// of the widget arithmetic, so the mapping can be checked without opening a window
// (tests/test_grid_scroll.cpp).
#include <string>

namespace mo {

// The header the grid draws for a report column. Everything the jobs use either
// already reads as English or becomes English by un-snake-casing it, with the two
// exceptions that read better as one word than two.
inline std::wstring displayColumnName(const std::wstring& name) {
    if (name.empty()) return name;
    if (name == L"file_path") return L"file";
    std::wstring shown;
    shown.reserve(name.size());
    for (const wchar_t c : name) shown.push_back(c == L'_' ? L' ' : c);
    return shown;
}

// The width a column starts at, before the user drags it (which the tab
// remembers). Wide for the columns that hold a path or a sentence, narrow for the
// ones that hold a number, so a default table fits a normal window without the
// sideways scroll being needed for anything but the long paths.
inline int defaultColumnWidth(const std::wstring& title) {
    if (title == L"id") return 60;
    if (title == L"size") return 110;
    if (title == L"action" || title == L"media type" || title == L"status") return 120;
    // The columns that hold a whole path, and the one that holds a sentence.
    if (title == L"file" || title == L"why" || title == L"note") return 430;
    if (title == L"quarantine reason") return 460;
    if (title == L"to" || title == L"from" || title == L"path" || title == L"reason" ||
        title == L"keep" || title == L"quarantine" || title == L"files" ||
        title == L"have" || title == L"plex path" || title == L"new path")
        return 420;
    return 140;
}

} // namespace mo
