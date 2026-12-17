#pragma once
// The main window's menu bar. Three top-level menus: File (the settings dialogs,
// which used to be the Settings tab, and Exit), UseCase (immediate actions - the
// list is still being decided, so it is empty for now) and Help (About).
//
// A real Win32 menu, not a drawn one: like the title bar and the edit boxes this
// program already uses, it is the system's own control, so its keyboard access
// (Alt+F, arrows, Esc) and its look are the ones people expect from Windows.
#include <windows.h>

namespace mo {

// Menu ids. They arrive through WM_COMMAND like the custom toolbar buttons do, so
// they start well above those (the button ids begin at 1).
enum MenuId {
    IDM_SETTINGS_PATHS = 3000,   // File > Settings > Library paths...
    IDM_SETTINGS_CONNECTIONS,    // File > Settings > Connections...
    IDM_SETTINGS_ENCODING,       // File > Settings > Encoding...
    IDM_SETTINGS_NAMES,          // File > Settings > Name matching...
    IDM_SETTINGS_LIMITS,         // File > Settings > Job limits...
    IDM_SETTINGS_QUARANTINE,     // File > Settings > Quarantine rules...
    IDM_SETTINGS_PLEX,           // File > Settings > Plex library...
    IDM_SETTINGS_PROBE,          // File > Settings > Probe and scanning...
    IDM_EXIT,                    // File > Exit
    IDM_USECASE_EMPTY,           // UseCase: the "nothing here yet" line
    IDM_ABOUT,                   // Help > About Media Organizer
};

// Builds the menu bar. The caller gives it to SetMenu; the window owns it from
// then on (the system destroys the old one on the next SetMenu, and the window
// destructor destroys this one with the window).
HMENU buildMenuBar();

} // namespace mo
