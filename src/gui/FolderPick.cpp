#include "gui/FolderPick.h"

#include <shlobj.h>   // SHBrowseForFolder
#include <commdlg.h>  // GetOpenFileName

#include <cstring>

namespace mo {

namespace {

// Keeps the tree's selection on the folder that is already set, so opening the
// picker on a configured path shows that path rather than the desktop root.
int CALLBACK SelectCurrentCallback(HWND hwnd, UINT msg, LPARAM, LPARAM data) {
    if (msg == BFFM_INITIALIZED && data)
        SendMessageW(hwnd, BFFM_SETSELECTIONW, TRUE, data);
    return 0;
}

} // namespace

std::wstring pickFolder(HWND owner, const std::wstring& current, const wchar_t* title) {
    const HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool ownCom = SUCCEEDED(hr);

    BROWSEINFOW bi{};
    bi.hwndOwner = owner;
    bi.lpszTitle = title;
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE | BIF_EDITBOX;
    bi.lpfn = SelectCurrentCallback;
    bi.lParam = reinterpret_cast<LPARAM>(current.c_str());
    std::wstring picked;
    if (const PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi)) {
        wchar_t path[4096] = L"";
        if (SHGetPathFromIDListW(pidl, path)) picked = path;
        CoTaskMemFree(pidl);
    }
    if (ownCom) CoUninitialize();
    return picked;
}

std::wstring pickFile(HWND owner, const std::wstring& current, const wchar_t* title,
                      const wchar_t* filter) {
    wchar_t file[8192] = L"";
    if (!current.empty()) wcscpy_s(file, current.c_str());

    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = filter;
    ofn.lpstrFile = file;
    ofn.nMaxFile = 8192;
    ofn.lpstrTitle = title;
    ofn.lpstrDefExt = L"exe";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY |
                OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&ofn)) return std::wstring();   // cancelled
    return file;
}

} // namespace mo
