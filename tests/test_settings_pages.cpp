// tests/test_settings_pages.cpp - the eight settings dialogs, without their windows.
//
// A page is a table of rows (gui/SettingsPages.cpp) and a row's text becomes a
// Config value through one small set of rules (gui/SettingsForm.cpp). Both are
// windows-free, so everything the dialogs do besides drawing - which key a page
// owns, what a field accepts, how a number is clamped, how tall a page has to be -
// is checked here. The window itself (gui/SettingsDialog.cpp) is exercised by hand.
//
// The Settings tab used to hold all of this in one screen, and its fields were a
// parallel list of labels and ids; a page naming its own Config member cannot
// drift that way, but it can lose a row or put one on two pages, and the tests
// below are aimed at exactly those two.
#include "harness.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <vector>

#include "core/Config.h"
#include "gui/SettingsForm.h"
#include "gui/SettingsPages.h"

using namespace mo;

namespace {

const wchar_t* const kPageNames[] = {
    L"paths", L"connections", L"encoding", L"names",
    L"limits", L"quarantine", L"plex",     L"probe",
};
constexpr size_t kPageCount = sizeof(kPageNames) / sizeof(kPageNames[0]);

std::vector<SettingItem> page(const wchar_t* which) {
    return settingsPage(which);
}

// Is this row one that a field can be typed into?
bool typed(const SettingItem& it) {
    return it.kind == SettingItem::kText || it.kind == SettingItem::kPath ||
           it.kind == SettingItem::kList || it.kind == SettingItem::kInt ||
           it.kind == SettingItem::kDouble;
}

// One row built in the test, so the rules can be checked without a page.
SettingItem intRow(const wchar_t* label, int Config::* member, double lo, double hi) {
    SettingItem it;
    it.kind = SettingItem::kInt;
    it.label = label;
    it.number = member;
    it.lo = lo;
    it.hi = hi;
    return it;
}

// ---------------------------------------------------------------- page tables

// Every page in the menu exists, has rows, and is named. An unknown page name must
// come back empty: MainWindow::openSettingsPage logs that instead of opening an
// empty window.
void testPagesExist() {
    BEGIN_TEST("settings pages exist");
    for (size_t i = 0; i < kPageCount; ++i) {
        const std::wstring which = kPageNames[i];
        const std::vector<SettingItem> items = settingsPage(which);
        CHECK(!items.empty());
        const std::wstring title = settingsPageTitle(which);
        CHECK(!title.empty());
        CHECK(title != which);           // the menu reads a name, not a lookup key
        CHECK(title != L"Settings");     // "Settings" means the name was unknown
        CHECK(pageWritesSecrets(which) == (which == L"connections"));
    }
    CHECK(settingsPage(L"nonsense").empty());
    CHECK_W(settingsPageTitle(L"nonsense"), L"Settings");
    CHECK(!pageWritesSecrets(L"nonsense"));

    // One page writes the key file: the keys live on exactly one page.
    int secretPages = 0;
    for (size_t i = 0; i < kPageCount; ++i)
        if (pageWritesSecrets(kPageNames[i])) ++secretPages;
    CHECK(secretPages == 1);
}

// A field row that names no Config member is a dead control: it shows a value from
// nowhere and throws away what is typed into it. A switch with no member is the
// same mistake.
void testRowsNameTheirValues() {
    BEGIN_TEST("settings rows name their values");
    for (size_t i = 0; i < kPageCount; ++i) {
        const std::vector<SettingItem> items = settingsPage(kPageNames[i]);
        for (const auto& it : items) {
            CHECK(!it.label.empty());
            const bool derived = it.getCustom && it.setCustom;
            switch (it.kind) {
            case SettingItem::kText:
            case SettingItem::kPath:
                CHECK(derived || it.text != nullptr);
                break;
            case SettingItem::kList:
                CHECK(derived || it.list != nullptr);
                break;
            case SettingItem::kInt:
                CHECK(derived || it.number != nullptr);
                CHECK(it.lo <= it.hi);
                break;
            case SettingItem::kDouble:
                CHECK(derived || it.real != nullptr);
                CHECK(it.lo <= it.hi);
                break;
            case SettingItem::kCheck:
                CHECK(it.flag != nullptr);
                break;
            case SettingItem::kHeading:
            case SettingItem::kNote:
                // Captions own nothing. A row that both explains itself and holds a
                // value uses `note` instead, so the caption rows stay plain.
                CHECK(it.text == nullptr);
                CHECK(it.number == nullptr);
                CHECK(it.flag == nullptr);
                break;
            }
            // A picker button that opens nothing would sit there doing nothing.
            if (it.picker != SettingItem::kPickNone) CHECK(!it.pickerTitle.empty());
        }
    }
}

// Which page owns which key is a decision, and the same key on two pages is a bug
// waiting to happen: whichever dialog is saved last wins, and the other one then
// shows a value that is about to be overwritten. Member pointers of one type
// compare, so each type is collected and looked through for duplicates.
void testNoKeyOnTwoPages() {
    BEGIN_TEST("no settings key belongs to two pages");
    std::vector<std::wstring Config::* > texts;
    std::vector<std::vector<std::wstring> Config::* > lists;
    std::vector<int Config::* > numbers;
    std::vector<double Config::* > reals;
    std::vector<bool Config::* > flags;
    size_t valueRows = 0;

    for (size_t i = 0; i < kPageCount; ++i) {
        for (const auto& it : settingsPage(kPageNames[i])) {
            if (it.text) texts.push_back(it.text);
            if (it.list) lists.push_back(it.list);
            if (it.number) numbers.push_back(it.number);
            if (it.real) reals.push_back(it.real);
            if (it.flag) flags.push_back(it.flag);
            if (typed(it) || it.kind == SettingItem::kCheck) ++valueRows;
        }
    }

    // A pointer-to-member has no ordering, so these are compared in pairs - with
    // eighty-odd rows in the whole set that is cheap, and it is the equality that
    // matters.
    auto duplicates = [](const auto& v) {
        for (size_t a = 0; a < v.size(); ++a)
            for (size_t b = a + 1; b < v.size(); ++b)
                if (v[a] == v[b]) return true;
        return false;
    };
    CHECK(!duplicates(texts));
    CHECK(!duplicates(lists));
    CHECK(!duplicates(numbers));
    CHECK(!duplicates(reals));
    CHECK(!duplicates(flags));

    // The floor: the pages together hold the settings the Settings tab held - the
    // paths and keys, the matching rules, what a job may move, the quarantine
    // rules, the Plex comparison and the probe allowance. Losing a row is how a
    // setting becomes unreachable, and this is the only place that would notice.
    CHECK(valueRows >= 70);
}

// A default that the dialog would clamp is a setting that changes when someone
// opens a dialog and presses OK without touching anything. Every number row's
// range has to contain the default Config.cpp gives that key.
void testDefaultsInsideTheirRanges() {
    BEGIN_TEST("settings defaults fit their ranges");
    const Config cfg;
    for (size_t i = 0; i < kPageCount; ++i) {
        for (const auto& it : settingsPage(kPageNames[i])) {
            if (it.kind == SettingItem::kInt && it.number) {
                const double v = static_cast<double>(cfg.*(it.number));
                CHECK(v >= it.lo && v <= it.hi);
            }
            if (it.kind == SettingItem::kDouble && it.real) {
                const double v = cfg.*(it.real);
                CHECK(v >= it.lo && v <= it.hi);
            }
        }
    }
}

// The Test buttons are rows with a command on them. The Connections dialog is the
// one that checks an endpoint, and the names it runs are the ones MainWindow
// knows.
void testConnectionTests() {
    BEGIN_TEST("connection pages carry their test buttons");
    const std::vector<SettingItem> items = page(L"connections");
    std::vector<std::wstring> actions;
    for (const auto& it : items) {
        if (it.action.empty()) continue;
        actions.push_back(it.action);
        CHECK(!it.actionLabel.empty());
    }
    CHECK(actions.size() == 3);
    auto has = [&](const wchar_t* name) {
        return std::find(actions.begin(), actions.end(), std::wstring(name)) !=
               actions.end();
    };
    CHECK(has(L"llm"));
    CHECK(has(L"tvdb"));
    CHECK(has(L"tmdb"));
    // No other page runs a job: a dialog is for settings.
    for (size_t i = 0; i < kPageCount; ++i) {
        if (std::wstring(kPageNames[i]) == L"connections") continue;
        for (const auto& it : settingsPage(kPageNames[i])) CHECK(it.action.empty());
    }
}

// --------------------------------------------------------------- field rules

void testNumberFields() {
    BEGIN_TEST("settings number fields");
    Config cfg;
    std::wstring err;

    const SettingItem len = intRow(L"Max name length", &Config::maxNameLength, 0, 255);
    cfg.maxNameLength = 111;
    CHECK(applyItemText(len, L"200", cfg, err));
    CHECK(cfg.maxNameLength == 200);

    // Out of range: clamped, the way Config.cpp clamps it on load, so the stored
    // value is the one the loader would keep.
    err.clear();
    CHECK(applyItemText(len, L"99999", cfg, err));
    CHECK(cfg.maxNameLength == 255);
    CHECK(applyItemText(len, L"-7", cfg, err));
    CHECK(cfg.maxNameLength == 0);
    CHECK(err.empty());

    // Not a number at all: refused, with the row named, and the old value left.
    err.clear();
    CHECK(!applyItemText(len, L"not a number", cfg, err));
    CHECK(err.find(L"Max name length") != std::wstring::npos);
    CHECK(cfg.maxNameLength == 0);   // the refused row was not written

    // Half a number is still not a number, and neither is nothing.
    CHECK(!applyItemText(len, L"12abc", cfg, err));
    CHECK(!applyItemText(len, L"", cfg, err));
    CHECK(!applyItemText(len, L"   ", cfg, err));

    // Spaces around a real number are typing, not part of the value.
    err.clear();
    CHECK(applyItemText(len, L"  42  ", cfg, err));
    CHECK(cfg.maxNameLength == 42);

    // Decimal fields take what a decimal looks like, and show it back the same way.
    SettingItem seam;
    seam.kind = SettingItem::kDouble;
    seam.label = L"Black seam (s)";
    seam.real = &Config::splitBlackSeconds;
    seam.lo = 0.05;
    seam.hi = 10.0;
    seam.decimals = 4;
    err.clear();
    CHECK(applyItemText(seam, L"0.6", cfg, err));
    CHECK(cfg.splitBlackSeconds > 0.599 && cfg.splitBlackSeconds < 0.601);
    CHECK(!applyItemText(seam, L"seam", cfg, err));
    CHECK(err.find(L"Black seam (s)") != std::wstring::npos);
    CHECK(applyItemText(seam, L"500", cfg, err));      // clamped to the top
    CHECK(cfg.splitBlackSeconds == 10.0);
    CHECK_W(itemText(seam, cfg), L"10");
    cfg.splitBlackSeconds = 0.6;
    CHECK_W(itemText(seam, cfg), L"0.6");
}

void testTextListAndChecks() {
    BEGIN_TEST("settings text, list and check fields");
    Config cfg;
    std::wstring err;

    SettingItem path;
    path.kind = SettingItem::kPath;
    path.label = L"TV destination";
    path.text = &Config::tvDestinationRoot;
    CHECK(applyItemText(path, L"  H:\\MO_Video\\TV  ", cfg, err));
    CHECK_W(cfg.tvDestinationRoot, L"H:\\MO_Video\\TV");
    CHECK_W(itemText(path, cfg), L"H:\\MO_Video\\TV");

    // A list is typed "a; b; c". Stray separators and stray spaces do not make
    // empty entries, which would otherwise become empty drives in the plan.
    SettingItem list;
    list.kind = SettingItem::kList;
    list.label = L"Source drives";
    list.list = &Config::sourceDrives;
    CHECK(applyItemText(list, L"C:\\Video;;  D:\\Video ;", cfg, err));
    CHECK(cfg.sourceDrives.size() == 2);
    CHECK_W(cfg.sourceDrives[0], L"C:\\Video");
    CHECK_W(cfg.sourceDrives[1], L"D:\\Video");
    CHECK_W(itemText(list, cfg), L"C:\\Video; D:\\Video");
    CHECK(applyItemText(list, L"", cfg, err));
    CHECK(cfg.sourceDrives.empty());

    // A switch carries no text: what is typed in its place is ignored, not stored.
    SettingItem check;
    check.kind = SettingItem::kCheck;
    check.label = L"Dry run";
    check.flag = &Config::dryRun;
    const bool before = cfg.dryRun;
    err.clear();
    CHECK(applyItemText(check, L"nonsense", cfg, err));
    CHECK(cfg.dryRun == before);
    CHECK(err.empty());

    // The two spellings of a list agree with each other.
    CHECK_W(joinList({L"H:\\a", L"H:\\b"}), L"H:\\a; H:\\b");
    CHECK(splitList(L"").empty());
    CHECK(splitList(L"  ;  ;  ").empty());
    const std::vector<std::wstring> three = splitList(L"a;b ; c");
    CHECK(three.size() == 3);
    CHECK_W(three[2], L"c");
    CHECK_W(joinList(splitList(L"a; b; c")), L"a; b; c");

    CHECK_W(trimBoth(L" \t x \\ y \n"), L"x \\ y");
}

// A row whose value is derived - the data folder shows a resolved path and stores
// the default as empty - answers through its own two functions, and those win.
void testCustomRow() {
    BEGIN_TEST("settings row with its own getter and setter");
    Config cfg;
    std::wstring err;

    SettingItem it;
    it.kind = SettingItem::kPath;
    it.label = L"Data folder";
    it.text = &Config::dataDir;               // ignored: the custom pair wins
    it.getCustom = [](const Config& c) { return c.dataDir.empty() ? L"<home>" : c.dataDir; };
    it.setCustom = [](Config& c, const std::wstring& t) {
        c.dataDir = (t == L"<home>") ? std::wstring() : t;
    };

    CHECK_W(itemText(it, cfg), L"<home>");
    CHECK(applyItemText(it, L"X:\\data", cfg, err));
    CHECK_W(cfg.dataDir, L"X:\\data");
    CHECK(applyItemText(it, L"<home>", cfg, err));
    CHECK(cfg.dataDir.empty());
}

// ------------------------------------------------------------------- heights

void testHeights() {
    BEGIN_TEST("settings page heights");
    SettingItem field;  field.kind = SettingItem::kText;
    SettingItem check;  check.kind = SettingItem::kCheck;
    SettingItem head;   head.kind = SettingItem::kHeading;
    SettingItem note;   note.kind = SettingItem::kNote;

    CHECK(rowHeight(field) == 32);
    CHECK(rowHeight(check) == 25);
    CHECK(rowHeight(head) == 30);
    CHECK(rowHeight(note, 1) == 20);
    CHECK(rowHeight(note, 2) == 35);
    CHECK(rowHeight(note, 3) > rowHeight(note, 2));   // a note is never cut short

    const std::vector<SettingItem> items = {head, field, note, check};
    const int one = contentHeight(items, {1, 1, 1, 1});
    const int two = contentHeight(items, {1, 1, 2, 1});
    CHECK(two == one + 15);
    // The page always leaves room for the heading line the dialog draws above the
    // rows: contentHeight is where the window's own height comes from, so the
    // first row can never be drawn under that heading.
    CHECK(one >= kPageTitleH + rowHeight(head) + rowHeight(field) +
                   rowHeight(note, 1) + rowHeight(check));

    // Every real page has a height the dialog can size itself by, and a page with
    // a long note is taller than the same page with that note on one line.
    for (size_t i = 0; i < kPageCount; ++i) {
        const std::vector<SettingItem> items2 = settingsPage(kPageNames[i]);
        std::vector<int> lines(items2.size(), 1);
        const int h = contentHeight(items2, lines);
        CHECK(h > kPageTitleH);
        bool anyNote = false;
        for (size_t k = 0; k < items2.size(); ++k)
            if (items2[k].kind == SettingItem::kNote) { lines[k] = 3; anyNote = true; }
        if (anyNote) CHECK(contentHeight(items2, lines) > h);
    }
}

// ------------------------------------------------------------------ scrolling
//
// A dialog is as tall as its page, until the screen says otherwise. These are the
// numbers behind that: what hangs below the body, where the thumb sits, and that
// the last row of a long page can always be scrolled into view. The dialog draws
// this; the arithmetic is here so a setting cannot quietly become unreachable on
// a short screen.

void testScrolling() {
    BEGIN_TEST("settings page scrolling");

    // A page that fits: nothing to scroll, and the thumb is the whole track.
    CHECK(settingsMaxScroll(400, 400) == 0);
    CHECK(settingsMaxScroll(400, 500) == 0);
    SettingsThumb fit = settingsThumb(30, 400, 400, 400, 0);
    CHECK(fit.top == 30 && fit.height == 400);

    // A 600-px page of rows in a 200-px body scrolls by the difference. pageH
    // counts the heading band, which never moves.
    const int pageH = 600;
    const int body = 200;
    const int maxScroll = settingsMaxScroll(pageH, body);
    CHECK(maxScroll == pageH - kPageTitleH - body);
    CHECK(maxScroll > 0);

    // The last row is reachable: scrolling all the way leaves exactly the body's
    // worth of rows above the bottom, and nothing more.
    CHECK(pageH - maxScroll == kPageTitleH + body);

    // The thumb stays in its track at every scroll position, keeps its minimum
    // height, and its bottom reaches the track's bottom at full scroll.
    const int trackTop = kPageTitleH, trackH = body;
    int lastTop = -1;
    for (int scroll = 0; scroll <= maxScroll; scroll += 7) {
        const SettingsThumb t = settingsThumb(trackTop, trackH, body, pageH, scroll);
        CHECK(t.top >= trackTop);
        CHECK(t.height >= kSettingsThumbMin);
        CHECK(t.height <= trackH);
        CHECK(t.top + t.height <= trackTop + trackH);
        CHECK(t.top >= lastTop);              // scrolling never moves it back up
        lastTop = t.top;
    }
    const SettingsThumb end = settingsThumb(trackTop, trackH, body, pageH, maxScroll);
    CHECK(end.top + end.height == trackTop + trackH);

    // A value outside the range is treated as the end of the track rather than
    // sent off past it - the dialog clamps too, but the thumb should not need it.
    const SettingsThumb low = settingsThumb(trackTop, trackH, body, pageH, -50);
    CHECK(low.top == trackTop);
    const SettingsThumb high = settingsThumb(trackTop, trackH, body, pageH,
                                             maxScroll + 500);
    CHECK(high.top == end.top);

    // A page far taller than its body, and a body barely a body: no division by
    // zero, no thumb that disappears or outgrows the track.
    const SettingsThumb tiny = settingsThumb(0, 20, 20, 5000, 4000);
    CHECK(tiny.top >= 0 && tiny.top + tiny.height <= 20);
    CHECK(settingsThumb(0, 0, 200, 600, 100).height == 0);
    CHECK(settingsThumb(0, 100, 0, 600, 100).height == 100);

    // Every real page, on every plausible body height: still reachable at full
    // scroll, and the thumb still inside its track at both ends.
    for (size_t i = 0; i < kPageCount; ++i) {
        const std::vector<SettingItem> items2 = settingsPage(kPageNames[i]);
        std::vector<int> lines(items2.size(), 1);
        const int h = contentHeight(items2, lines);
        for (int view = 120; view <= 1200; view += 40) {
            const int smax = settingsMaxScroll(h, view);
            CHECK(smax == std::max(0, h - kPageTitleH - view));
            if (!smax) continue;
            const SettingsThumb a = settingsThumb(kPageTitleH, view, view, h, 0);
            const SettingsThumb b = settingsThumb(kPageTitleH, view, view, h, smax);
            CHECK(a.top == kPageTitleH);
            CHECK(b.top + b.height == kPageTitleH + view);
            CHECK(b.height >= kSettingsThumbMin);
        }
    }

    // One wheel notch is a little more than a row, so a short page still moves
    // when the wheel is used, and the step is small enough that it cannot skip
    // the middle of a page.
    CHECK(kSettingsWheelStep > rowHeight(SettingItem{}));
    CHECK(kSettingsWheelStep < contentHeight({SettingItem{}}, {1}) * 4);
}

// ------------------------------------------------------------- a row's buttons
//
// A row may carry a command ("Test TVDB"), a picker ("...") or the "-" and "+" of a
// number. Which of those it carries, and what each is captioned, is decided once in
// gui/SettingsForm.cpp; the dialog only lays the buttons out and handles the click.
// Getting that mapping wrong is what once put two "..." buttons beside a number.

void testRowButtons() {
    BEGIN_TEST("settings row buttons");
    SettingItem num;
    num.kind = SettingItem::kInt;
    num.label = L"Max parts";
    num.number = &Config::splitMaxParts;
    const std::vector<int> numKinds = rowButtonsFor(num);
    CHECK(numKinds.size() == 2);
    CHECK(rowButtonLabel(num, 2) == L"-");
    CHECK(rowButtonLabel(num, 3) == L"+");

    SettingItem folder;
    folder.kind = SettingItem::kPath;
    folder.label = L"Split-encode output";
    folder.picker = SettingItem::kPickFolder;
    folder.pickerTitle = L"Pick a folder";
    CHECK(rowButtonsFor(folder).size() == 1);
    CHECK(rowButtonLabel(folder, 0) == L"...");
    folder.pickerLabel = L"Browse";
    CHECK(rowButtonLabel(folder, 0) == L"Browse");

    SettingItem action;
    action.kind = SettingItem::kText;
    action.action = L"tvdb";
    action.actionLabel = L"Test TVDB";
    CHECK(rowButtonsFor(action).size() == 1);
    CHECK(rowButtonLabel(action, 1) == L"Test TVDB");

    // A plain row carries nothing, and an unknown button kind says nothing rather
    // than drawing a blank square.
    SettingItem plain;
    plain.kind = SettingItem::kText;
    CHECK(rowButtonsFor(plain).empty());
    CHECK(rowButtonLabel(plain, 9).empty());

    // Every page: no row asks for more buttons than the dialog's ids can hold, and
    // no button is captioned empty - an unlabelled square is a control with no name.
    for (size_t i = 0; i < kPageCount; ++i) {
        for (const auto& it : settingsPage(kPageNames[i])) {
            const std::vector<int> kinds = rowButtonsFor(it);
            CHECK(kinds.size() <= 4);
            for (int which : kinds) CHECK(!rowButtonLabel(it, which).empty());
            // A number's pair, and nothing else, is a stepper: "-" and "+" only
            // appear on a row whose field holds a number.
            const bool stepper = it.kind == SettingItem::kInt ||
                                 it.kind == SettingItem::kDouble;
            CHECK(stepper == (std::find(kinds.begin(), kinds.end(), 2) != kinds.end()));
            // A row that both picks and tests has both, and they are distinct.
            if (kinds.size() == 2) CHECK(kinds[0] != kinds[1]);
        }
    }
}

void testNumberFormatting() {
    BEGIN_TEST("settings number formatting");
    CHECK_W(formatNumber(0.6, 4), L"0.6");          // not "0.600000"
    CHECK_W(formatNumber(10.0, 4), L"10");          // and not "10.0"
    CHECK_W(formatNumber(2400.0, 0), L"2400");
    CHECK_W(formatNumber(1.25, 2), L"1.25");
    CHECK_W(formatNumber(0.0, 2), L"0");
    CHECK_W(formatNumber(1931.0, 0), L"1931");
}

// ------------------------------------------------------------- folder badges
//
// A folder row's red badge is drawn from an answer about the disk, so the answer is
// worth having here: which values are usable, and which rows are asked at all.

void testFolderBadges() {
    BEGIN_TEST("settings folder rows badge a folder that cannot be used");
    namespace fs = std::filesystem;
    const fs::path dir = scratchDir(L"mo_settings_folders_");
    std::error_code ec;
    fs::create_directories(dir / L"there", ec);
    { std::ofstream out(dir / L"afile.txt"); out << "x"; }

    // Unset is a legal setting, and an existing folder is a folder - with or without
    // its trailing separator, and a volume root keeps hers.
    CHECK(checkFolderPath(L"").badge.empty());
    CHECK(checkFolderPath((dir / L"there").wstring()).badge.empty());
    CHECK(checkFolderPath((dir / L"there").wstring() + L"\\").badge.empty());
    CHECK(checkFolderPath(L"C:\\").badge.empty());

    // A leaf folder that has not been made under a folder that has is not a wrong
    // setting: a job files into it and creates it on the way.
    CHECK(checkFolderPath((dir / L"there" / L"made later" / L"deeper").wstring())
              .badge.empty());

    // What is wrong: the name of a file, and a path whose drive, share or volume
    // cannot be opened, which is the one thing no job can create. The UNC host here
    // is made up, so it answers "no" and stays that way.
    CHECK_W(checkFolderPath((dir / L"afile.txt").wstring()).badge, L"Not a folder");
    const FieldCheck gone =
        checkFolderPath(L"\\\\not-here-0-21\\share\\TV");
    CHECK_W(gone.badge, L"Unreachable");
    CHECK(gone.detail.find(L"not-here-0-21") != std::wstring::npos);
    // A folder under a file cannot be made either, and says which part is in the way.
    const FieldCheck underFile =
        checkFolderPath((dir / L"afile.txt" / L"sub").wstring());
    CHECK_W(underFile.badge, L"Not a folder");
    CHECK(underFile.detail.find(L"afile.txt") != std::wstring::npos);

    // A list row counts its unusable entries, and names them: one red box, and the
    // sentence says which of the drives is gone.
    // A list is only as bad as its unusable entries: a folder that exists, the same
    // folder with its separator, and a folder a job would make, are all fine.
    CHECK(checkFolderList({}).badge.empty());
    CHECK(checkFolderList({(dir / L"there").wstring(),
                           (dir / L"there").wstring() + L"\\",
                           (dir / L"there" / L"made later").wstring()}).badge.empty());
    const FieldCheck oneBad =
        checkFolderList({L"\\\\not-here-0-21\\share", (dir / L"there").wstring()});
    CHECK_W(oneBad.badge, L"1 bad folder");
    CHECK(oneBad.detail.find(L"not-here-0-21") != std::wstring::npos);
    CHECK_W(checkFolderList({L"\\\\not-here-0-21\\a", L"\\\\not-here-0-21\\b"}).badge,
            L"2 bad folders");
}

// Which rows are asked at all: every one that names a folder, and no other.
void testWhichRowsAreChecked() {
    BEGIN_TEST("settings rows that name a folder carry a check");
    int checked = 0;
    for (const auto& it : page(L"paths")) if (it.check) ++checked;
    CHECK(checked == 6);       // two drive lists, three destinations, the data folder

    checked = 0;
    const SettingItem* encoder = nullptr;
    // The page is kept in a variable rather than left a temporary: a range-for over
    // page(...) destroys it where the loop ends, and a pointer taken from it would
    // then point at memory that has gone.
    const std::vector<SettingItem> encPage = page(L"encoding");
    for (const auto& it : encPage) {
        if (it.check) ++checked;
        if (it.text == &Config::splitHandBrakeDir) encoder = &it;
    }
    CHECK(checked == 3);       // the encoder's folder, the split roots, their output
    CHECK(encoder != nullptr);
    if (!encoder) return;
    CHECK_W(encoder->label, L"HandBrakeCLI folder");
    CHECK(encoder->picker == SettingItem::kPickFolder);

    // Asked the way the dialog asks it: a folder that is not there, a folder that is
    // there but holds no HandBrakeCLI.exe, and the empty row that means "search".
    Config cfg;
    cfg.splitHandBrakeDir = L"\\\\not-here-0-21\\HandBrake";
    CHECK_W(encoder->check(cfg).badge, L"Missing");
    cfg.splitHandBrakeDir = std::filesystem::temp_directory_path().wstring();
    CHECK_W(encoder->check(cfg).badge, L"No HandBrakeCLI");
    cfg.splitHandBrakeDir.clear();
    CHECK(encoder->check(cfg).badge.empty());

    // A page with no folder in it asks nothing, and a folder page's preset and number
    // rows are not asked either.
    for (const wchar_t* name : {L"connections", L"names", L"limits", L"plex",
                                L"probe"})
        for (const auto& it : page(name))
            CHECK(!it.check);
    for (const auto& it : encPage)
        if (it.text == &Config::splitPreset || it.text == &Config::splitMoviePreset)
            CHECK(!it.check);
    for (const auto& it : page(L"quarantine"))
        if (it.list == &Config::languageNoDialogueTitles) CHECK(!it.check);
}

} // namespace

// Declared in tests/harness.h, called from tests/test_main.cpp.
void tests_settings_pages() {
    testPagesExist();
    testRowsNameTheirValues();
    testNoKeyOnTwoPages();
    testDefaultsInsideTheirRanges();
    testConnectionTests();
    testNumberFields();
    testTextListAndChecks();
    testCustomRow();
    testHeights();
    testScrolling();
    testRowButtons();
    testNumberFormatting();
    testFolderBadges();
    testWhichRowsAreChecked();
}
