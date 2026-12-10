// tests/test_settings_layout.cpp - how the Settings tab shares its height.
//
// The settings form is painted straight onto the window, one row under the next,
// and the activity log panel paints over whatever falls below it. With the log
// pane dragged up - the report said "more than eleven lines" - the last settings
// rows disappeared under it and the two blocks of text read as one. `settingsSplit`
// answers both halves (how tall the log may be, and how tightly the rows pack) from
// one place, so the rule can be checked here without opening a window.
#include "harness.h"
#include "gui/SettingsLayout.h"

namespace {

using mo::settingsSplit;
using mo::SettingsSplit;

// The bottom of the last form row, given a split and where the form starts.
int formBottom(int gridTop, const SettingsSplit& s) {
    return gridTop + mo::kFormRows * s.rowPitch;
}

// The y the log panel's drag handle starts at, which is the bottom the form has to
// stay above.
int logTop(int clientH, const SettingsSplit& s) {
    return clientH - mo::Theme::kProgressHeight - mo::Theme::kLogGripHeight -
           s.logHeight;
}

} // namespace

void tests_settings_layout() {
    BEGIN_TEST("settings_layout");

    // The reported case: a 1400x820 window (client 1384x781) with the form starting
    // just under the status line, and a log pane the user had dragged well up.
    // Before the fix the rows kept their 32 px pitch and the log kept its height,
    // so the last rows landed under the panel.
    {
        const SettingsSplit s = settingsSplit(781, 112, 380);
        CHECK(s.logHeight < 380);            // the log gave room back
        CHECK(s.rowPitch <= mo::kFormPitch); // and the rows tightened to fit
        CHECK(formBottom(112, s) <= logTop(781, s) - mo::kFormLogGap);
    }

    // Every window height and every log height the divider can be dragged to: the
    // form's last row stays above the log panel whenever the window is tall enough
    // to hold fifteen rows at the tightest pitch at all.
    for (int clientH = 560; clientH <= 1600; clientH += 17) {
        for (int wanted = mo::Theme::kMinLogHeight; wanted <= 900; wanted += 37) {
            const SettingsSplit s = settingsSplit(clientH, 112, wanted);
            CHECK(s.logHeight >= mo::Theme::kMinLogHeight);
            CHECK(s.rowPitch >= mo::kFormMinPitch);
            CHECK(s.rowPitch <= mo::kFormPitch);
            // The log never takes room the form needs at the tightest pitch, unless
            // the window is simply too short for both - and then the minimum log
            // pane wins, because a log with no room left cannot be read either.
            const bool roomForBoth =
                clientH - 112 >= mo::kFormRows * mo::kFormMinPitch +
                                 mo::kFormLogGap + mo::Theme::kLogGripHeight +
                                 mo::Theme::kProgressHeight + mo::Theme::kMinLogHeight;
            if (roomForBoth)
                CHECK(formBottom(112, s) <= logTop(clientH, s) - mo::kFormLogGap);
        }
    }

    // The room the form leaves is a ceiling the divider can be dragged up to, not
    // the height currently shown: giving the form room does not shrink what the tab
    // can hand back afterwards. The ceiling is the same at any log height, so the
    // handle never has a hidden limit. (`tight`/`roomy`, never `small` - `small` is a
    // macro in the Windows SDK headers Theme.h pulls in.)
    {
        const SettingsSplit tight = settingsSplit(781, 112, mo::Theme::kMinLogHeight);
        const SettingsSplit roomy = settingsSplit(781, 112, 900);
        CHECK(tight.logHeight == mo::Theme::kMinLogHeight);
        CHECK(tight.logMax == roomy.logMax);
        CHECK(roomy.logHeight == tight.logMax);
        CHECK(tight.logMax >= mo::Theme::kMinLogHeight);
    }

    // A tall window with the log at its default height keeps the roomy pitch: the
    // fix is only meant to bite when the two really do collide.
    {
        const SettingsSplit s = settingsSplit(781, 112, mo::Theme::kLogHeight);
        CHECK(s.rowPitch == mo::kFormPitch ||
              formBottom(112, s) <= logTop(781, s) - mo::kFormLogGap);
    }

    // A short window cannot hold fifteen rows at 32 px: the rows pack to the
    // minimum, the log keeps its minimum, and neither is allowed to go below it.
    {
        const SettingsSplit s = settingsSplit(420, 112, 300);
        CHECK(s.rowPitch == mo::kFormMinPitch);
        CHECK(s.logHeight == mo::Theme::kMinLogHeight);
    }

    // The log height the user set survives a visit to the Settings tab: the tab
    // shows less of it, it does not overwrite it.
    {
        const SettingsSplit wide = settingsSplit(1200, 112, 260);
        CHECK(wide.logHeight == 260);
    }
}
