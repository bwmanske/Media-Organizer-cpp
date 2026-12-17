#pragma once
// The shell's folder and file pickers, shared by the main window's "..." buttons
// and by the settings dialogs. Both return an empty string when the user cancels,
// so the caller's "did it change?" test is one comparison.
//
// CoInitializeEx is done here because the pickers need a apartment and this
// program has no COM initialisation of its own; if the caller already started COM
// the call fails harmlessly and the matching CoUninitialize is skipped.
#include <windows.h>

#include <string>

namespace mo {

// A folder, chosen from the shell's tree. `current` preselects it.
std::wstring pickFolder(HWND owner, const std::wstring& current, const wchar_t* title);

// One program or file. `filter` is the usual "name\0pattern\0" pair; the default
// is what the HandBrakeCLI picker uses.
std::wstring pickFile(HWND owner, const std::wstring& current, const wchar_t* title,
                      const wchar_t* filter =
                          L"Programs (*.exe)\0*.exe\0All files (*.*)\0*.*\0");

} // namespace mo
