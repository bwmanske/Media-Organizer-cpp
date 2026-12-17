#pragma once
// Help > About: the program's picture, its name, its version, when this build was
// compiled, one line on what it does, and an OK button.
//
// The picture is the embedded assets/app.png scaled to 128x128 (src/gui/AppArt.h)
// and the build time is this compile's own (src/core/BuildInfo.h), so what this
// dialog says about the build is true of the executable that is running.
#include <windows.h>

namespace mo {

class AboutDialog {
public:
    // Modal over `parent`; returns once it is dismissed.
    static void show(HWND parent, HINSTANCE instance);
};

} // namespace mo
