#pragma once
// The description of one settings page, and the arithmetic a page needs - with no
// window in it, so the same code the dialogs use can be tested head first (the way
// gui/GridScroll.h holds the grid's). gui/SettingsDialog.h is the window that
// draws it.
//
// The Settings tab used to hold every setting in the program on one screen and
// save them all through one "Save Settings" button. Each setting now belongs to
// one of the dialogs under File > Settings, and a dialog writes only its own keys:
// OK stores what its page shows, Cancel stores nothing.
//
// A page is a table of rows - the same shape for a path, a number, a switch or a
// heading - so the eight pages differ only in their rows, and laying out,
// validating and storing them is written once. A row names where its value lives
// through a Config member pointer, which keeps each row next to the key it is
// about and leaves no second list of field names to keep in step.
#include <functional>
#include <string>
#include <vector>

#include "core/Config.h"

namespace mo {

// A row's value asked of the disk, for the rows that name a folder. Both answers
// empty when the row is fine. `badge` is the one or two words the dialog draws in a
// red box with white text beside the field; `detail` is the whole sentence, with the
// path in it, which the badge's tooltip shows and the log repeats.
struct FieldCheck {
    std::wstring badge;
    std::wstring detail;

    bool bad() const { return !badge.empty(); }
};

struct SettingItem {
    enum Kind {
        kText,     // one line of text: a URL, a model name, a preset
        kPath,     // a folder or program, so a picker button belongs beside it
        kList,     // a list, typed as "a; b; c" and editable in the list editor
        kInt,      // a whole number, with the range Config.cpp clamps to
        kDouble,   // a decimal number
        kCheck,    // a switch
        kHeading,  // a caption over the rows that follow it
        kNote,     // one dim line that explains the rows under it
    };
    // What a path field's picker button opens.
    enum Picker { kPickNone = 0, kPickFolder, kPickFile, kPickList };

    Kind kind = kText;
    std::wstring label;   // what the user reads; a heading or note's text as well
    std::wstring note;    // small print under the control, optional

    // Exactly one of these names where the value lives, by the row's kind.
    std::wstring Config::* text = nullptr;
    std::vector<std::wstring> Config::* list = nullptr;
    int Config::* number = nullptr;
    double Config::* real = nullptr;
    bool Config::* flag = nullptr;

    // Numbers: the same limits Config.cpp clamps the key to, so what the dialog
    // accepts is what the loader keeps, and `step` is what the -/+ buttons move it
    // by. `decimals` is how many places a decimal field shows.
    double lo = 0.0, hi = 0.0, step = 1.0;
    int decimals = 0;

    Picker picker = kPickNone;
    std::wstring pickerTitle;
    std::wstring pickerLabel;   // button caption; empty means "..."

    // A command beside this row - "Test LLM" next to the connection it checks.
    // `action` is the name the host runs; the button reads `actionLabel`.
    std::wstring action;
    std::wstring actionLabel;

    // A row whose value is not one member: it is derived, or its change needs a
    // word said out loud. The data folder is the row that needs this - the field
    // shows the resolved path, and the default spelling is stored as empty so the
    // folder keeps following the home. These win over the pointers above.
    std::function<std::wstring(const Config&)> getCustom;
    std::function<void(Config&, const std::wstring&)> setCustom;

    // A row whose value names a folder that has to be there to be used. Its answer
    // is what the dialog's red badge is drawn from, so the row is marked before a
    // job stops on it. Empty for a row with nothing on disk to check - a preset
    // name, a URL, a number.
    std::function<FieldCheck(const Config&)> check;
};

// The bold line the dialog draws above its rows - the page's name. It belongs to
// the page's height, so a page's total always includes it and its first row always
// starts below it.
constexpr int kPageTitleH = 30;

// How tall one row is, and how tall a whole page is. The dialog's scroll clamp
// uses these, which is what keeps a long page's last row reachable on a short
// screen. `noteLines` matters only for a note: its text is wrapped to the
// dialog's width, so a note that needs two lines takes two lines' height - and
// the dialog measured that wrapping with the font it draws in, which is the only
// place a text width can be known.
int rowHeight(const SettingItem& item, int noteLines = 1);
int contentHeight(const std::vector<SettingItem>& items,
                  const std::vector<int>& noteLines);

// --------------------------------------------------- a page taller than its window
//
// A page is as tall as its rows, and the dialog is as tall as the page - until the
// screen says otherwise. When it does, the dialog keeps its full height and the
// page scrolls through the body: the band between the heading line, which stays
// put, and the buttons at the bottom. The arithmetic is here rather than in the
// window for the same reason gui/GridScroll.h exists - a scroll clamp and a thumb
// are pure numbers, and a row that cannot be reached is a setting that cannot be
// changed.

constexpr int kSettingsWheelStep = 40;   // how far one wheel notch scrolls
constexpr int kSettingsBarWidth = 8;     // the strip down the right edge
constexpr int kSettingsThumbMin = 30;    // a thumb small enough to grab anyway

// How far the page may scroll: the rows that hang below the body. `pageH` is
// contentHeight's answer, heading band included; `bodyH` is the band the rows
// scroll through, which excludes that heading.
int settingsMaxScroll(int pageH, int bodyH);

// Where the thumb sits in its track: the same share of the track the body is of
// the rows, and no smaller than kSettingsThumbMin. `trackTop` is where the track
// begins, which is below the heading. A page that fits answers the whole track.
struct SettingsThumb {
    int top;
    int height;
};
SettingsThumb settingsThumb(int trackTop, int trackHeight, int bodyH, int pageH,
                            int scroll);

// Reads one field's text into the Config the way OK does: a number that is not a
// number is refused with the row's label in the message; a number outside the
// row's range is clamped into it, the same clamp Config.cpp applies, so the value
// the dialog stores is the value the loader keeps. False leaves that row alone.
bool applyItemText(const SettingItem& item, const std::wstring& text, Config& cfg,
                   std::wstring& error);

// The other direction: the value as its field shows it.
std::wstring itemText(const SettingItem& item, const Config& cfg);

// ------------------------------------------------ a folder row and its red badge
//
// A folder value is usable when it names a folder - or a folder that is simply not
// made yet, because a job that files into "H:\TV\New Show" creates that leaf itself,
// and a missing leaf is not a wrong setting. What is not usable is a name that can
// never be a folder: one that turns out to be a file, or one whose drive, share or
// volume cannot be opened, so nothing under it could be made either.
FieldCheck checkFolderPath(const std::wstring& path);

// The same question asked of every entry of a list row: one badge that counts the
// unusable entries, and a detail that names each of them, because "one of these
// four drives is gone" is only half the news.
FieldCheck checkFolderList(const std::vector<std::wstring>& values);

// A row's buttons, in the order the dialog takes them from its right edge inwards:
// 1 the row's own command ("Test TVDB"), 0 its picker ("..."), then the '+' and
// '-' of a number. A row's own buttons are decided by what it holds - a field with
// no picker gets none - and the dialog walks this list rather than deciding for
// itself, because the caption of a button and the click on it have to agree about
// which one it is.
std::vector<int> rowButtonsFor(const SettingItem& item);

// The caption of one of those buttons.
std::wstring rowButtonLabel(const SettingItem& item, int which);

// A list's "a; b; c" spelling, both ways. Trailing separators and blank entries
// are dropped, so an accidental "C:;;D:" is one list of two, not three.
std::wstring joinList(const std::vector<std::wstring>& values);
std::vector<std::wstring> splitList(const std::wstring& text);

// Space at both ends, gone - the form trims every field it reads, because a
// path typed with a stray space at the end is the same path.
std::wstring trimBoth(const std::wstring& s);

// A number as its field shows it: `decimals` places, and the trailing zeros and
// the point dropped, so the black-seam field reads "0.6" and not "0.600000".
std::wstring formatNumber(double value, int decimals);

} // namespace mo
