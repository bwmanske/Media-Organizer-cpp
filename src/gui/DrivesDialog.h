#pragma once
// DrivesDialog.h - modal editor for the "source drives" list.
//
// Opened from the Settings tab's pencil button. Shows one entry per line
// in a dark list box; the current entry can be edited (Enter or Update),
// added manually, added through the shell folder tree (SHBrowseForFolder),
// reordered with Move Up / Move Down, or removed. OK replaces the list.
#include <windows.h>

#include <string>
#include <vector>

namespace mo {

class DrivesDialog {
public:
    // Runs modally against `parent`. Returns true when the user pressed OK,
    // in which case `drives` is replaced by the edited list.
    static bool edit(HWND parent, HINSTANCE instance, std::vector<std::wstring>& drives);
};

} // namespace mo
