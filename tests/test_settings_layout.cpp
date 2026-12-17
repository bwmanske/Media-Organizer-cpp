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
using mo::AdvancedRows;
using mo::advColumnHeight;
using mo::advColumnsFor;
using mo::advSideBySide;
using mo::advHeightNeed;
using mo::advPitchFor;
using mo::settingsScrollMax;
using mo::clampSettingsScroll;
using mo::settingsThumb;
using mo::SettingsThumb;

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

    // --- the Advanced block, which has a height of its own ------------------
    // Thirty-odd switches, their group captions and the numbers stacked under
    // them: the block is taller than the form, and the log panel clips it exactly
    // like a form row, so its height is budgeted the same way.
    {
        AdvancedRows col;
        col.switches = 11;
        col.numbers = 6;
        CHECK(advColumnHeight(col, 20) ==
              mo::kAdvHeading + 6 * mo::kAdvNumberRow + mo::kAdvTailPad + 11 * 20);
        CHECK(advColumnHeight(col, 26) > advColumnHeight(col, mo::kAdvMinPitch));
        // A caption is a row of its own, above the switches it labels.
        AdvancedRows captioned = col;
        ++captioned.captions;
        CHECK(advColumnHeight(captioned, 20) == advColumnHeight(col, 20) + mo::kAdvCaptionRow);
    }

    // How many columns the width allows. 260 px is the real width of a column of
    // these labels; the numbers are what the window's client width comes to.
    {
        CHECK(advColumnsFor(8, 1368, 260) == 3);
        CHECK(advColumnsFor(8, 1184, 260) == 2);
        CHECK(advColumnsFor(8, 968, 260) == 1);
        CHECK(advColumnsFor(8, 600, 260) == 1);
        CHECK(advSideBySide(8, 1368, 260));
        CHECK(!advSideBySide(8, 700, 260));
    }

    // The shipped block in each of the three layouts: matching and general flags,
    // the quarantine and audio-language switches, and the Plex library switches,
    // with the ten numbers stacked under the column they belong to. One column
    // takes everything; two puts the Plex scanning switches with matching and the
    // copy rules with quarantine.
    const AdvancedRows three[3] = { { 12, 0, 6 }, { 11, 1, 4 }, { 10, 0, 2 } };
    const AdvancedRows two[3]   = { { 17, 1, 8 }, { 16, 2, 4 }, {} };
    const AdvancedRows one[3]   = { { 33, 2, 10 }, {}, {} };
    {
        // Room to spare: the wide pitch, and the tallest column still fits.
        CHECK(advPitchFor(800, three, 3, mo::kAdvWidePitch) == mo::kAdvWidePitch);
        // Exactly the room the block needs at the tightest readable pitch: that
        // pitch, no tighter.
        CHECK(advPitchFor(advHeightNeed(three, 3, mo::kAdvMinPitch), three, 3,
                          mo::kAdvWidePitch) == mo::kAdvMinPitch);
        // Less than that: still no tighter, because rows below the floor overlap.
        CHECK(advPitchFor(120, three, 3, mo::kAdvWidePitch) == mo::kAdvMinPitch);
        // Whatever pitch a room yields, it stays between the floor and the wide
        // pitch: never so tight that the labels touch, never looser than the layout
        // asks for.
        for (int availH = 260; availH <= 1200; availH += 13) {
            const int p = advPitchFor(availH, three, 3, mo::kAdvWidePitch);
            CHECK(p >= mo::kAdvMinPitch);
            CHECK(p <= mo::kAdvWidePitch);
        }
        // Fewer columns, more height: a narrow window pays for width the only other
        // way it can, which is why the log gives way and then the tab scrolls.
        CHECK(advHeightNeed(two, 2, mo::kAdvMinPitch) >
              advHeightNeed(three, 3, mo::kAdvMinPitch));
        CHECK(advHeightNeed(one, 1, mo::kAdvMinPitch) >
              advHeightNeed(two, 2, mo::kAdvMinPitch));
        // A single column of thirty-three switches: no window's log pane leaves that
        // much room, so at that width the Settings tab is always scrolled.
        CHECK(advHeightNeed(one, 1, mo::kAdvMinPitch) ==
              mo::kAdvHeading + 2 * mo::kAdvCaptionRow + 10 * mo::kAdvNumberRow +
                  mo::kAdvTailPad + 33 * mo::kAdvMinPitch);
    }

    // The log leaves the block room at the window the app opens at (1400x820:
    // client 1384x781, the form starting just under the status line): the whole
    // Advanced block sits above the log panel there, with nothing scrolled.
    {
        const int advNeed = advHeightNeed(three, 3, mo::kAdvMinPitch);
        const SettingsSplit s = settingsSplit(781, 60, 200, advNeed);
        CHECK(s.logHeight <= 200);
        const int logTopY = 781 - mo::Theme::kProgressHeight - s.logHeight;
        const int pitch = advPitchFor(logTopY - 8 - 60, three, 3, mo::kAdvWidePitch);
        CHECK(pitch >= mo::kAdvMinPitch);
        CHECK(60 + advHeightNeed(three, 3, pitch) <= logTopY - mo::kFormLogGap);
    }

    // --- scrolling what no layout can fit -----------------------------------
    {
        CHECK(settingsScrollMax(540, 580) == 40);  // 40 px below the fold
        CHECK(settingsScrollMax(540, 540) == 0);   // it fits
        CHECK(settingsScrollMax(540, 140) == 0);   // and then some
        CHECK(settingsScrollMax(0, 500) == 500);   // no band at all
        CHECK(clampSettingsScroll(-5, 40) == 0);
        CHECK(clampSettingsScroll(99, 40) == 40);
        CHECK(clampSettingsScroll(12, 40) == 12);

        const SettingsThumb atTop = settingsThumb(60, 540, 540, 940, 0);
        const SettingsThumb atEnd = settingsThumb(60, 540, 540, 940, 400);
        CHECK(atTop.top == 60);
        CHECK(atEnd.top > atTop.top);
        // The thumb is the visible part of the content, and it runs to the bottom
        // of the track exactly when the scroll does.
        CHECK(atEnd.top + atEnd.height == 600);
        CHECK(atEnd.height == atTop.height);
        CHECK(settingsThumb(60, 200, 200, 4000, 3800).height >= mo::kSettingsThumbMin);
        CHECK(settingsThumb(60, 540, 540, 540, 0).height == 540);  // nothing to scroll
        for (int scroll = 0; scroll <= 400; scroll += 7) {
            const SettingsThumb t = settingsThumb(60, 540, 540, 940, scroll);
            CHECK(t.top >= 60);
            CHECK(t.top + t.height <= 600);
        }
    }

    // The rule the tab is built on: the content is either inside the band, or it
    // can be scrolled until it is. Checked for the shipped block in all three
    // layouts, at every window height and log height.
    const AdvancedRows* layouts[3] = { one, two, three };
    for (int clientH = 560; clientH <= 1600; clientH += 41) {
        for (int wanted = mo::Theme::kMinLogHeight; wanted <= 900; wanted += 83) {
            for (int cols = 1; cols <= 3; ++cols) {
                const AdvancedRows* shipped = layouts[cols - 1];
                const int gridTop = 60;
                const int need = advHeightNeed(shipped, cols, mo::kAdvMinPitch);
                const SettingsSplit s = settingsSplit(clientH, gridTop, wanted, need);
                const int bandTop = gridTop;
                const int bandBottom =
                    clientH - mo::Theme::kProgressHeight - s.logHeight -
                    mo::Theme::kLogGripHeight - mo::kFormLogGap;
                const int pitch = advPitchFor(bandBottom - 8 - bandTop, shipped, cols,
                                              mo::kAdvWidePitch);
                const int contentH = advHeightNeed(shipped, cols, pitch);
                const int trackH = std::max(0, bandBottom - bandTop);
                const int maxScroll = settingsScrollMax(trackH, contentH);
                // Scrolled to the end, nothing is left below the band; and the
                // thumb's bottom reaches the track's bottom exactly there.
                CHECK(bandTop + contentH - maxScroll <= bandBottom);
                CHECK(settingsScrollMax(trackH, contentH - maxScroll) == 0);
                const SettingsThumb t =
                    settingsThumb(bandTop, trackH, trackH, contentH, maxScroll);
                CHECK(t.top >= bandTop);
                CHECK(t.top + t.height <= bandTop + trackH);
                if (maxScroll > 0 && trackH > mo::kSettingsThumbMin)
                    CHECK(t.top + t.height == bandTop + trackH);
            }
        }
    }

    // The log height the user set survives a visit to the Settings tab: the tab
    // shows less of it, it does not overwrite it.
    {
        const SettingsSplit wide = settingsSplit(1200, 112, 260);
        CHECK(wide.logHeight == 260);
    }
}
