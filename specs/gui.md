# GUI Requirements

Toolkit-independent. The Windows build satisfies these with Win32 +
GDI+; any toolkit (Qt, wxWidgets, SwiftUI, web) can satisfy them.

## Structure

- Single window, with a menu bar over the tab strip: **File**, **UseCase**,
  **Help**. File holds the **Settings** submenu - one entry per settings dialog,
  named in *Menus, not a settings screen* below - then a separator and **Exit**;
  Help holds **About Media Organizer**. UseCase is for anything the user wants to
  happen straight away, and is currently one greyed "(no actions added yet)"
  entry, because an empty menu that says so is better than a menu of guesses.
  The menu is a real Win32 menu, so its mnemonics (Alt+F), its keyboard
  navigation and its placement come from the window manager, and its commands
  arrive as ordinary `WM_COMMAND` messages, like the toolbar's.
- Tab strip with exactly these tabs, in order:
  **Dashboard, Inventory, Cleanup, Duplicates, TV, Movies, Review,
  Apply, Quarantine, Plex, Split Files.**
- Tab body areas:
  - *Grid*: the active tab's plan table (sticky header, column
    scrolling, selectable rows). Each tab keeps its last plan; switching
    tabs is instant and re-renders it. Dashboard shows the inventory
    summary table instead (media_type / status / count + TOTAL).
    The header is a control: clicking a column header sorts the table by that
    column, and clicking the same header again reverses the order; the sorted
    header is marked (accent colour plus an up/down caret). Sorting compares
    naturally - digit runs read as numbers, case folded, `\` and `/` folded - so
    `Season 2` precedes `Season 10`. The sort belongs to the tab, and on a plan
    tab the map from grid row to staged change follows the sort so a check box
    always withdraws the change under the row it sits on.
    The border between two headers drags that column's width (grab target
    highlighted under the mouse, resize cursor): a column keeps a sensible
    minimum and may be dragged as wide as 2,400 px - wider than the window, if
    that is what a path needs; double-clicking a border fits the column to its
    content, to the same ceiling. Widths are remembered per tab and column.
    Columns that do not fit the grid are **scrolled sideways, never squeezed to
    fit**: while they do not fit, a 10 px thumb track appears along the grid's
    bottom edge, the check column stays pinned at the left, and the data columns
    slide under the vertical track - whose room is always reserved, so the column
    layout does not shift when a job adds enough rows to need that bar. *Pinned*
    means the check column owns its own 24 px: the header titles, the cell text
    and the strike-through on a withdrawn row are all cut at its right edge, so a
    scrolled column slides **under** the strip rather than across it, the boxes are
    drawn last so nothing can bury them, and a rule line down the strip's edge
    marks it as a column of its own - otherwise the strip reads as a margin and
    the first column looks misaligned. Drag the thumb, click the track beside it
    to page most of a width that way, or use the
    wheel: a tilt, or **Shift** + wheel over the grid, moves the view 80 px a
    notch. Dragging a column border past the right edge of the view takes the view
    with it - a bounded 10 px per mouse message, and on a timer while the pointer
    waits at the edge, since a parked pointer sends none - which is how a column
    becomes wider than the window in the first place. While the bar is shown the
    rows give up its 10 px of height.
    More rows than fit the same grid get the **same bar turned through a right
    angle**: a 10 px track down the grid's right edge, in a thumb whose height is
    the fraction of the file that is on screen (never less than 24 px, so a
    5,000-row plan still has something to grab). Drag the thumb, or click the
    track above or below it to page **three quarters of the visible rows** that
    way - some rows stay in sight, which is what makes a page click findable
    rather than a jump. The wheel over the grid scrolls the rows a notch at a
    time. Over the thumb the cursor turns into the vertical arrow, because the
    track lies on top of the grid and a click in it has to be the bar's, not the
    row drawn underneath: a track click that reaches the row hit test both moves
    nothing and selects (or withdraws) a row nobody chose. Thumb and track are hit
    tested half-open, so the pixel between them belongs to exactly one of them.
    Both bars' arithmetic - thumb length, thumb position, the first row under a
    thumb, a page step, the floor and ceiling on a dragged column, and whether a
    scrolled column is worth drawing beside the pinned strip at all - lives in
    `gui/GridScroll.h` so the draw pass, the drag and the page click cannot each
    hold their own copy, and so it is testable without a window.
    One row is not sorted with the rest: the Dashboard's **TOTAL** row stays last
    under any sort of any column, since it is the sum of the rows above it.
    The sort, the widths and the log height are window state and are written to
    `config.json` (`grid_views` keyed by tab name, `log_height`) as they change.
    On the four review tabs (**Cleanup, Duplicates, TV, Movies**) and
    **Quarantine** the grid lists the staged plan instead of the job's last
    report: one row per proposed change, one check box per row meaning *withdrawn*
    (a durable exclusion). A withdrawn
    row is drawn struck through and only listed while **Show excluded** is on, so
    the grid holds exactly what a release would do. Above the grid those tabs show
    a **summary band**: a counts line ("Planned changes: N waiting, SIZE, M failed,
    K excluded", prefixed by a dry-run notice when releases are impossible), one
    chip per kind of change with its count and size, and a horizontal bar of the
    waiting bytes split by destination root - the configured TV / Movies /
    Quarantine root the change lands in, so the size moving into each destination
    is visible at a glance.
    Which columns those staged rows carry depends on whether the job's report and
    its staged plan describe the same thing (0.19):
    - **Cleanup** and **Quarantine** list the same files in both halves of the job,
      so both halves are one table: **id / file / size / media type / action /
      quarantine reason / to**. The names come from one place,
      `core/ReportColumns.h`, and the grid spells them with `gui/ColumnTitles.h`
      (a header reads `quarantine reason`, not `quarantine_reason`; `file_path`
      reads `file`), which is what keeps the header row from changing the moment
      the button is pressed. The CSV and JSON reports keep the snake_case names the
      specs and saved reports quote.
      `quarantine reason` is one sentence per row - the rule that fired and what it
      saw, e.g. `Wrong audio language: the audio is tagged [jpn], which is not in
      the preferred-language list` or `Junk file: temp/partial/backup extension
      (.tmp)` - never a second column repeating it. `to` names the folder the
      mover will use (`<quarantine root>\<TV|Movies|UNKNOWN>\<reason folder>`),
      taken from the staged row's `media_type` and `reason`; a plan staged before
      0.19 has neither, and falls back to the quarantine root. A row that was
      released and failed, or withdrawn, keeps that outcome in the same cell in
      brackets, where a person reads why the row is dimmed.
    - **Duplicates, TV and Movies** genuinely have two tables - a report row
      describes a duplicate group or a series, a staged row describes one file
      change - so the staged rows stay **action / file / to / why**, the report
      keeps its own columns, and the band says which one is on screen:
      *"The grid is the staged plan, one row per change; that job's report was one
      row per duplicate group, not per file."* The header change is announced
      rather than left to be noticed.
  - A **dry run stages no plan** - it reports what it would do and changes nothing -
    so on those tabs the grid then keeps the **report the run produced** (its own
    columns, the same rows as the CSV/JSON in `data\reports`) instead of going blank,
    and the band says which of the two is on screen: *"Report from a dry run: this is
    what the job would have done, and nothing is staged to release."*, followed by the
    job's own outcome, the number of rows listed below and what one of those rows
    stands for, and the switch that turns them into rows that can be released.
    Showing a report also clears the band's counts and the grid-row-to-staged-action
    map: they describe the staged table, and keeping their old values left the band
    counting a plan that had been cleared while the grid listed a report.
    The mode the finished job ran in travels with its
    result, so the wording describes that run and not wherever **Dry run** sits now.
    A run that ended in an error is described as one (*"The last run stopped with an
    error: it staged nothing."* and the failure itself below it) rather than being
    given dry-run advice; if it decided rows before failing, those are still listed.
  - *Toolbar*: the action buttons for the active tab plus a **Cancel**
    button that is only enabled during a job. All job buttons are
    disabled while a job runs. The review tabs add **Release Selected**
    and **Exclude Selected** for the row under the cursor; the Dashboard adds
    **Apply All**, which releases everything waiting in every plan. The three are
    disabled while **Dry run** is on (except **Exclude Selected**, which changes
    only the plan), and **Show excluded** next to **Dry run** controls whether
    withdrawn rows are listed.
  - *Persistent bottom bar*: scrollable log view (level-colored, newest
    at the bottom edge of the panel, one line per entry, clipped to the panel's
    width) and a progress bar (indeterminate when the
    job gives no percentage) plus a status line (counts, current mode,
    current tab). The bar prints its own state in its centre: `18.27%  -  12345 of
    67588 complete`, the percentage always to two decimals, from the counts each job
    reports (`JobContext::report(done, total, label)`). A job that counts several
    phases has each phase named in front of its own counts (`Looking up series on
    TVDB  -  10.20%  -  311 of 3048 complete`), the name being dropped rather than
    the numbers if the bar is too narrow. A job with no total yet - a tree crawl
    before it has counted the tree - fills nothing: it shows advancing translucent
    stripes and its label (`Counting files under Q:\Video\On Deck`).
    A job that finishes closes the bar at 100%; a cancelled or failed job keeps the
    counts it stopped at. The divider between the grid and the log is a drag handle
    (vertical resize cursor, highlighted while grabbed): dragging it sets the log
    pane's height, clamped between a minimum and what the window can spare, and
    double-clicking it restores the default. The height is kept in `config.json`.
    Scrolling the log with the wheel looks back through older lines and stops at the
    oldest one that can be shown, so the bottom of the panel is never blank; a new
    line jumps it back to the bottom.
- A global **Dry run** checkbox in the toolbar area, persisted to
  `config.json` immediately on change.
- Inventory tab, toolbar: **Scan Inventory** with its **Re-scan existing rows**
  checkbox, and **Remove Rows for Missing Sources** - the rows the inventory holds
  for a root the source list no longer names. It is a job like any other, so dry
  run reports it (grid, log and a CSV/JSON list) and only an apply run deletes, and
  it needs the **Forget rows for missing sources** switch under **File > Settings >
  Job limits** to do even that. What it removes is rows, never files, and the log
  names each root with its row count.
- **Split Files** tab, toolbar: **Detect Split Files** and **Encode Episodes**, each with
  its **Show each episode** / **Show encode run** checkbox. The tab reports the files that
  hold two or three episodes in one file (`S01E29E30`), the cut points found inside each
  of them, and the one output file planned per episode; the detect pass reads the media
  but writes nothing, so it is safe to run as often as the library changes. The encode
  pass is the one that writes files - new ones, in the output folder, never touching the
  source - and it follows the same review-then-apply rule as every other job, so a dry
  run reports how many episodes and how many minutes of media it would encode and touches
  nothing. It is a report tab, not a review tab: nothing here is released row by row. The
  staged plan is kept in the program's own tables (`split_sources`, `split_chunks`), so
  opening the tab after a restart still shows what is waiting, and the grid has three
  views of that one plan: one row per source file (series, season, the episodes it holds,
  the source, its duration, the cut points, the part lengths, the output folder, the
  status, the notes), one row per planned episode file (episode, part, title, start,
  stop, length, output file, status, notes, source file), and - after an encode run - the
  run itself (episode, part, source, start, stop, length, output file, **status**,
  **encode**, notes). **Show encode run** is only drawn once a run has reported something
  to show. A cut plan that had to be estimated is listed with a status of `flag` and the
  reason in its notes, not hidden; the notes say which of the file's own black seams, the
  softer fade pass or the runtime proportions each number came from. The same care runs
  through the encode statuses: `done` was encoded **and** measured against the plan,
  `failed` says what the encoder did, `skipped` is an estimated cut left for a decision,
  `cancelled` was stopped or never reached, and the notes name the chunk's own log file
  where the encoder's output is kept.
- Menus, not a settings screen: the Settings tab is gone, and what it held is split
  into eight dialogs under **File > Settings** - **Library paths...**,
  **Connections...**, **Encoding...**, **Name matching...**, **Job limits...**,
  **Quarantine rules...**, **Plex library...** and **Probe and scanning...**. Each
  dialog holds one subject, is as tall as its own rows need, and writes only the
  keys it shows: **OK** stores that page and nothing else, **Cancel** stores
  nothing, so there is no program-wide **Save Settings** left to forget or to press
  too late. The title names the page (`Settings - Encoding`) and the body repeats it
  as a heading.
- A dialog's rows are a table, not a layout. Each row says what it is - text, path,
  list, number, switch, heading, note - and names its setting through a `Config`
  member pointer, so a page reads as a list of settings and the measuring, laying
  out, validating and storing are written once. The label column is measured from
  that page's own labels, within a floor and a ceiling, so a label is never cut and
  a page of short labels does not leave a field stranded. A number row carries
  **-** and **+** buttons that step by that row's own step and stop at its own floor
  and ceiling; a value outside the range is clamped, and a value that is not a
  number is refused with the row named while the dialog stays open. Only a number
  row gets a stepper, so no button ever appears beside a field it cannot change.
- What each dialog holds:
  - **Library paths**: the source drive roots and the Plex library roots - each
    with a **...** button opening the same modal list editor: one entry per line,
    edit the selected line (**Update** or Enter), add a typed entry, add one
    through the shell folder tree, reorder (**Move Up** / **Move Down**), remove,
    case-insensitive duplicate entries refused; **OK** rewrites the field in the
    dialog's `;` spelling and nothing is stored until the dialog's **OK**. Then the
    TV, Movies and quarantine destination folders, each with its `...` folder
    picker, the data folder, and the two path and name length limits. The data
    folder shows where the program actually writes, and stays empty while that is
    the default under the home folder; the note under it says the database and job
    logs are reopened at the next start and nothing is copied for the user.
  - **Connections**: the language model's base URL, model and API key, then the
    TVDB key and PIN, then the TMDB key, each group under its own heading, and
    beside each key a **Test LLM**, **Test TVDB** or **Test TMDB** button. A test
    runs as a job, so it cannot freeze the window and Cancel applies to it, and it
    reports what the service answered rather than whether a key is merely filled
    in: TVDB attempts its login, TMDB asks for the genre list it caches anyway
    (`TMDB answered: 19 movie genre(s)`). The dialog saves before testing, so the
    job's own re-read of the config sees the key just typed. The four keys go to
    `config_local.json` only, never to `config.json`, and a key set in the
    environment still wins, which the note at the foot of the page says.
  - **Encoding**: the encoder and everything the Split Files job needs - 
    **HandBrakeCLI folder**, whose **...** opens a folder picker - a folder
    rather than the exe because the file inside it is always named
    `HandBrakeCLI.exe`, so the folder is the part worth typing and the part that can
    be checked here. The encoder is not always the one under `Program Files` (there
    is a portable build and an older 1.9.2 in use here), and typing a 90-character
    path by hand is how a batch comes to a stop twelve episodes in; **TV Encode
    preset** and **Movie Encode preset**, each the name of one of the user's own
    HandBrake GUI presets - the movie one held for a pass that will tell a movie
    part from an episode part, and read by nothing yet; the
    split-encode folders, with the same list editor as the drive lists, since it
    is a folder list rather than a source drive - those files stay put and episode
    files are copied out of them; and the split-encode output folder, empty
    meaning a "<folder> - Output" sibling of each source. Below that, the seam
    search's numbers, the encode timeout and retry passes, and the switches that
    decide whether a file is split at all. One of those numbers is a fraction of a
    second - the shortest black run that counts as a cut seam - so that field, and
    only that one, takes a decimal.
  - **Name matching**: how a file name becomes a series, a season and an episode -
    split *Show - Episode* titles, folder name as series, the series folder level
    count, raw title first, the duplicates key, season folders, movie folders,
    loose season folder names, and the retry for unmatched TV rows.
  - **Job limits**: what an organizing run may do on its own - remove empty source
    dirs, organize partial seasons, canonical share paths, **Review plan before
    applying**, **Forget rows for missing sources** - and the cap on how much of a
    share the quarantine job may move, 0 being no cap. Dry run and the review tabs
    belong to the main window and are not repeated here.
  - **Quarantine rules**: the five rules that find a file unwatchable, then the
    audio language rule under its own heading - wrong audio language, preferred
    subtitles counting, untagged audio, untagged subtitles, folded matroska
    spellings, the exemption for titles with nothing to say - with the silent-era
    year and the semicolon list of exempt titles.
  - **Plex library**: what a scan records for Plex rows, what the comparison may do
    and whether the other jobs may touch those rows, then the rules that decide
    which copy of a title is better, and the two target heights. It opens with a
    line pointing at the Plex drives, which live under **Library paths**.
  - **Probe and scanning**: the allowance one ffprobe call gets - the minimum, the
    MB/s a local disk and a share answer at, the margin and the spin-up - with the
    formula spelled out under the fields, since it is the number that decides
    whether an unreadable file is left alone or called broken.
- A page longer than the screen is scrolled rather than squeezed: the wheel over the
  dialog, a drag of the thumb in the narrow track at its right edge, or a click on
  that track all move the rows, the thumb's height being the fraction of the page in
  sight. The dialog opens at the height its rows need, capped by the work area, and
  only draws the track when the rows do not fit. That arithmetic - the maximum
  scroll, the thumb's length and position - lives in `gui/SettingsForm.h` beside the
  row and note measurement, so the draw pass, the wheel and the drag cannot each hold
  their own copy, and it is testable without a window. Every dialog, like the main
  window, is drawn double-buffered, so scrolling and resizing do not flicker.
- A settings dialog is a separate window with its own message loop, and the main
  window is disabled while it is open, so no job can be started from behind it. Its
  edit boxes are ordinary window controls that follow the dark theme through the
  same colour messages as everything else.
- A row whose value names a folder - a destination, the data folder, a drive
  list, the encoder's folder - is asked whether that folder can be used, and a row
  that cannot is marked with a red badge in one or two white words at the end of its
  field, which takes the room for itself so the badge never covers what was typed:
  `Missing` for a folder the encoder row named that is not there, `Unreachable` when
  neither the path nor the drive or share under it can be opened, `Not a folder` when
  the name is a file, `No HandBrakeCLI` for an encoder folder holding no such file,
  and `N bad folders` for a list with that many unusable entries. A leaf folder that
  has simply not been made is not marked, because a job filing into it makes it. The
  rows are asked when the dialog opens, when a field is left, and when a folder is
  picked or a list edited - not on every keystroke, because a share that is not
  answering takes a moment to say so - and the first marked row's whole sentence is
  written under the fields and repeated in the activity log when OK stores the page.
  OK stores the value anyway: a drive that is not plugged in this minute is still a
  real setting, and the badge is the warning rather than a refusal.
- Help > **About Media Organizer** is its own window: the program's artwork as a
  128 px square, drawn from the PNG embedded in the executable - the same picture as
  the title bar and taskbar icon - then the program's name, the version, the moment
  this build was compiled, a short account of what the program does, and **OK**. The
  build date and time is regenerated on every compile, including one that only
  changes the artwork, so it identifies the executable in front of the user rather
  than the version number it happens to share with an older one.

## Behavior

- Jobs run off the UI thread; log lines, progress, and completion are
  marshaled to the UI asynchronously (message queue / signals).
- Starting a job clears its tab's grid; completion repopulates it and
  re-enables buttons; Cancel completes the current file then stops. One job is
  different because its unit of work is a running tool rather than a file: an encode
  is waited for in two-second pieces, so Cancel stops the encoder instead of waiting
  out a five-minute encode, and the chunk is reported `cancelled` with its part file
  left for the next run to verify.
- Header interaction is separate from row interaction: a point within a few
  pixels of a header border grabs the width, anywhere else in the header sorts,
  and only the body takes row selection / check-box clicks. A double-click
  therefore fits the column when it lands on a border and copies the row's path
  when it lands on a row.
- Every job run appends to the GUI log the same lines the CLI prints,
  and each run writes a log file regardless of the GUI session.
- Closing the window while a job runs requests cancel, waits briefly
  for the worker, then exits.
- Minimum sensible window size keeps menu bar + tab strip + toolbar + grid + log
  visible: 980×600 logical pixels, of which the tab strip needs 946 px for its
  eleven tabs. A settings dialog makes no demand on the main window at all - it is
  a window of its own, sized to its own page.

## Look

Dark theme: near-black background, flat panel headers, blue accent for
primary actions, red for destructive (quarantine/delete/apply), muted
gridlines, dimmed disabled controls. Non-blocking font rendering with
ellipsis trimming for long cells.
