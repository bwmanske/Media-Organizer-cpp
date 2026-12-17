#pragma once
// DrivesDialog.h - modal editor for the "source drives" list.
//
// Opened by the "..." button beside a list row in a settings dialog - the source
// drive roots and the Plex library roots are the two it edits most. Shows one entry
// per line in a dark list box; the current entry can be edited (Enter or Update),
// added manually, added through the shell folder tree (SHBrowseForFolder),
// reordered with Move Up / Move Down, or removed. OK replaces the list.
#include <windows.h>

#include <string>
#include <vector>

namespace mo {

class DrivesDialog {
public:
    // Runs modally against `parent`. Returns true when the user pressed OK,
    // in which case `drives` is replaced by the edited list. `title` names the
    // list in the caption and in the "add from folder" prompt, because the same
    // editor now serves the source drives, the Plex drives and the split-encode
    // folders, and "Source Drives" is the wrong word for the other two.
    static bool edit(HWND parent, HINSTANCE instance, std::vector<std::wstring>& drives,
                     const wchar_t* title = L"Source Drives");
};

} // namespace mo
