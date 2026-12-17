# GUI Requirements

Toolkit-independent. The Windows build satisfies these with Win32 +
GDI+; any toolkit (Qt, wxWidgets, SwiftUI, web) can satisfy them.

## Structure

- Single window. Tab strip with exactly these tabs, in order:
  **Dashboard, Inventory, Cleanup, Duplicates, TV, Movies, Review,
  Apply, Quarantine, Plex, Split Files, Settings.**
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
    layout does not shift when a job adds enough rows to need that bar. Drag the
    thumb, click the track beside it to page most of a width that way, or use the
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
    thumb, a page step, the floor and ceiling on a dragged column - lives in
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
    On the **Settings** tab the form comes first: the pane draws only as much of that
    height as is left under the last settings row, and the rows pack together - never
    tighter than the readable floor - before the pane's own minimum is reached. The
    height the user set is not rewritten: the tabs that have room draw all of it. On
    that tab the divider stops at the room the form leaves, so the handle never sets a
    height the tab in front of it cannot show.
    What still does not fit below the pane on that tab is **scrolled**: the wheel over
    the tab, a drag of the thumb in the narrow track at the tab's right edge, or a click
    on that track all move the Advanced block, its edit boxes are moved with it and the
    ones that leave the visible band are hidden, and the scroll resets on entering the
    tab. The block is painted only inside that band, so it can never cover the tab strip
    or the log.
    Scrolling the log with the wheel looks back through older lines and stops at the
    oldest one that can be shown, so the bottom of the panel is never blank; a new
    line jumps it back to the bottom.
- A global **Dry run** checkbox in the toolbar area, persisted to
  `config.json` immediately on change.
- Inventory tab, toolbar: **Scan Inventory** with its **Re-scan existing rows**
  checkbox, and **Remove Rows for Missing Sources** - the rows the inventory holds
  for a root the source list no longer names. It is a job like any other, so dry
  run reports it (grid, log and a CSV/JSON list) and only an apply run deletes, and
  it needs the **Forget rows for missing sources** switch under Settings > Advanced
  to do even that. What it removes is rows, never files, and the log names each
  root with its row count.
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
- Settings tab: the encoder gets two fields of its own, **HandBrakeCLI path** and
  **Encode preset**, because both are set once and then forgotten. The path field has a
  **...** button that opens an exe picker (starting at whatever the field already holds,
  and logging the choice with a reminder to press **Save Settings**) rather than a folder
  picker: the encoder is not always the one that sits under `Program Files` - there is a
  portable build and an older 1.9.2 in use here - and typing a 90-character path by hand
  is how a batch comes to a stop twelve episodes in.
  The form is 19 rows and the Advanced block carries 17 numbers, both of which now reach
  the scrolling path on a short window.
- Settings tab: form for the non-secret config keys (paths, flags,
  weights, templates, extension/junk lists) with Save. One field, **Data folder
  (database, logs)**, shows where the inventory, logs, reports and queues go; the
  status line and the **Open Data Folder** button name the same folder, and a
  change there is logged as taking effect at the next start (the database and job
  logs are opened at startup). The four key fields (LLM, TVDB key, TVDB PIN, TMDB)
  are written only to `config_local.json` - never to `config.json` - and are
  filled from whatever the environment or that file already provides.
- Settings tab, toolbar: **Test LLM**, **Test TVDB** and **Test TMDB** beside **Save
  Settings**. Each runs as a job, so it cannot freeze the window and Cancel applies to
  it, and each reports what the service answered rather than whether a key is merely
  filled in: TVDB attempts its login, TMDB asks for the genre list it caches anyway
  (`TMDB answered: 19 movie genre(s)`).
- Settings tab, **Advanced** block: every behaviour switch is a checkbox
  there, grouped in up to three captioned columns - *Matching & general* (split
  titles, folder series, raw title first, duplicates key, season
  folders, loose season folder names, retry unmatched TV rows, remove
  empty source dirs, organize
  partial seasons, canonical share paths, review plan before applying, forget
   rows for missing sources), *Quarantine rules* (unusable files, unrecognized formats, unparseable
  names, low-confidence parses, re-probe before moving, then the audio
  language rule under its own sub-caption: wrong audio language,
  preferred subs count, no audio language tag, untagged subs = none,
  fold language aliases, no-dialogue exempt), *Split-file encodes* (multi-episode
  files go to the tab, find cuts in the media, TVDB lengths guide the cuts,
  estimated cuts allowed - under their own sub-caption) and *Plex library* (curated
  marking, hashing curated files, refresh probe detail, re-probe while
  comparing, whether the jobs may move curated rows, then the copy rules
  under their own sub-caption: preferred encode, target size, preferred
  audio, preferred subtitle set, anime lookup). With only two columns the
  Plex switches split across them under their own captions; with one they
  stack. The columns also hold
  their numeric fields (series folder levels and the five probe numbers in
  one column, max share moved %, silent year and the five split-file numbers -
  black seam s, black pixels %, scan window s, scan max s, max parts - in the
  next, movie and TV
  target heights in the Plex column), and the no-dialogue title
  list is a semicolon field
  in the left-hand form. The columns sit beside the path/key fields in
  a wide window and stack under them in a narrow one. The block ends above
  the log view if the row pitch can make it fit; where it cannot, the pitch
  shrinks to its floor and the rest of the block is scrolled (see the log
  pane above), so the smallest window still reaches every switch and number.
  One number is a fraction of a second - the shortest black run that counts as a
  cut seam - so that field, and only that one, takes a decimal.
- The "Source drives", "Plex drives" and "Split-encode folders" fields each have a
  pencil edit
  button opening the same modal
  list editor: one entry per line, edit the selected line (Update or
  Enter), add typed entries, add via the shell folder-tree picker,
  reorder (Move Up / Move Down), remove; case-insensitive duplicate
  entries are rejected. OK rewrites the `;`-joined field; the edit is
  only persisted when the user presses Save. "Plex drives" sits above
  "Source drives" in the form, and below it the "Data folder (database,
  logs)" field has a `...` button opening the shell folder-tree picker -
  likewise only the field changes, and Save plus a restart is what moves
  the working files. The last four rows of the form are the Split Files job's:
  "Split-encode folders (;)", the folders that tab crawls, with the same pencil
  list editor as the two drive lists - it is a folder list, not a source drive,
  since its files stay where they are and episode files are copied out of them -
  "Split encode output folder", where the episode files those sources produce
  go, with the same `...` folder picker as the data folder; empty means beside the
  source, in a "<split folder> - Output" sibling - then "HandBrakeCLI path", whose
  `...` button picks an exe rather than a folder, and "Encode preset", the name of a
  preset in the user's own HandBrake GUI list. All four belong to one job rather
  than to the library, which is why they close the form rather than joining the
  paths at its top.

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
- Minimum sensible window size keeps toolbar + grid + log visible and the
  Settings fields, their numeric fields and the Plex column unclipped; the
  tail of the Advanced block scrolls into view instead of being clipped
  (≈ 1000×740 logical pixels).

## Look

Dark theme: near-black background, flat panel headers, blue accent for
primary actions, red for destructive (quarantine/delete/apply), muted
gridlines, dimmed disabled controls. Non-blocking font rendering with
ellipsis trimming for long cells.
