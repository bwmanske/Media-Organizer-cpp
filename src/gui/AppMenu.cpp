#include "gui/AppMenu.h"

namespace mo {

HMENU buildMenuBar() {
    HMENU bar = CreateMenu();
    if (!bar) return nullptr;

    // ---- File ----------------------------------------------------------------
    // Everything that configures the program lives under one submenu, because the
    // Settings tab it replaces had grown into one screen of everything. Each entry
    // opens one dialog and saves only its own settings.
    HMENU settings = CreatePopupMenu();
    AppendMenuW(settings, MF_STRING, IDM_SETTINGS_PATHS,      L"Library paths...");
    AppendMenuW(settings, MF_STRING, IDM_SETTINGS_CONNECTIONS, L"Connections...");
    AppendMenuW(settings, MF_STRING, IDM_SETTINGS_ENCODING,   L"Encoding...");
    AppendMenuW(settings, MF_STRING, IDM_SETTINGS_NAMES,      L"Name matching...");
    AppendMenuW(settings, MF_STRING, IDM_SETTINGS_LIMITS,     L"Job limits...");
    AppendMenuW(settings, MF_STRING, IDM_SETTINGS_QUARANTINE, L"Quarantine rules...");
    AppendMenuW(settings, MF_STRING, IDM_SETTINGS_PLEX,       L"Plex library...");
    AppendMenuW(settings, MF_STRING, IDM_SETTINGS_PROBE,      L"Probe and scanning...");

    HMENU file = CreatePopupMenu();
    AppendMenuW(file, MF_POPUP, reinterpret_cast<UINT_PTR>(settings), L"Settings");
    AppendMenuW(file, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(file, MF_STRING, IDM_EXIT, L"Exit");
    AppendMenuW(bar, MF_POPUP, reinterpret_cast<UINT_PTR>(file), L"&File");

    // ---- UseCase --------------------------------------------------------------
    // Immediate actions. The list is deliberately not invented here: it is the one
    // part of this menu still being decided, and a menu of guesses is worse than an
    // empty one that says so.
    HMENU useCase = CreatePopupMenu();
    AppendMenuW(useCase, MF_STRING | MF_GRAYED, IDM_USECASE_EMPTY,
                L"(no actions added yet)");
    AppendMenuW(bar, MF_POPUP, reinterpret_cast<UINT_PTR>(useCase), L"&UseCase");

    // ---- Help ------------------------------------------------------------------
    HMENU help = CreatePopupMenu();
    AppendMenuW(help, MF_STRING, IDM_ABOUT, L"About Media Organizer");
    AppendMenuW(bar, MF_POPUP, reinterpret_cast<UINT_PTR>(help), L"&Help");

    return bar;
}

} // namespace mo
