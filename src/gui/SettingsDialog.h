#pragma once
// The settings dialog window: a title, the rows of one page (gui/SettingsForm.h),
// and OK/Cancel. Opened from File > Settings.
//
// Dark-themed the way the main window is: the labels, switches and buttons are
// drawn by this window, and only the one-line fields are real edit controls, so
// Tab, caret and IME work the way people expect of a Windows text box.
//
// The dialog owns no settings of its own. It reads a Config when it opens and
// writes that Config back through the host's save function on OK - which is why
// every page's keys are stored by one code path, and why a page that holds keys
// (Connections) also writes the secrets file.
#include <windows.h>

#include <functional>
#include <vector>

#include "gui/SettingsForm.h"

namespace mo {

class SettingsDialog {
public:
    // Everything a page needs from the main window: to read and write the
    // configuration, to log what happened, to start a test job, and to open the
    // folder-list editor.
    struct Host {
        std::function<Config()> load;
        // Both take the whole Config. A page's OK calls save, and saveSecrets too
        // when the page holds keys (as the Settings tab did before).
        std::function<bool(const Config&, std::wstring& err)> save;
        std::function<bool(const Config&, std::wstring& err)> saveSecrets;
        std::function<void(int level, const std::wstring& text)> log;
        std::function<void(const std::wstring& name)> runAction;
        std::function<std::vector<std::wstring>(const std::vector<std::wstring>&,
                                                const std::wstring& title)> editList;
    };

    // Modal over `parent`. `caption` is the window's title-bar text; `heading` is
    // the bold line above the rows, which says the same thing without the
    // "Settings - " prefix the caption carries. `writesSecrets` says whether OK
    // also stores the key file, the only difference between the two kinds of page.
    static void show(HWND parent, HINSTANCE instance, const std::wstring& caption,
                     const std::wstring& heading,
                     const std::vector<SettingItem>& items, const Host& host,
                     bool writesSecrets);
};

} // namespace mo
