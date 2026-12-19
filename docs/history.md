# Version History

## 0.21.1 - 2026-12-19 (the check column keeps its own space when the grid is scrolled)

The sideways scroll of 0.19 gave the grid a bottom bar and said the check column
stayed pinned. It was pinned for the mouse - the hit tests already refused to treat
the left 24 px as a column, so ticking a box worked at any scroll - but it was not
pinned for the **draw pass**. Cells were painted from their column's scrolled left
edge with nothing cutting them off, and the boxes were drawn *before* the cells. So
as soon as the bar moved right, the last characters of a wide column were written
across the boxes, and on a long plan they buried the box they landed on. On the plan
tabs the strike-through of a withdrawn row started at the same unclipped left edge,
so its line ran through the gutter too. The wider a `file` or `path` column was
dragged - which is the whole point of the sideways bar - the sooner it happened.

**The strip now owns its own 24 px.** The grid draws in three passes, and the clip is
what makes the column pinned:

1. each row's background, the full width of the grid, so the zebra stripes and the
   selected row carry on under the strip rather than starting after it;
2. the scrolled half - header titles, the sort caret, the resize borders, the cell
   text and the strike line - clipped to `gridPinRight(rc.X, checkWidth())` at the
   left and to the columns' right edge at the right, so a column that has slid out of
   view is cut at the strip and keeps going behind it;
3. the check boxes, in the strip, **last**: whatever else a future mistake draws, a
   box stays visible and clickable.

A rule line is drawn down the strip's edge, header to foot. Without it the 24 px
reads as a left margin and the first data column looks misaligned rather than as a
column that does not move.

- The three questions the draw pass asks are functions in `gui/GridScroll.h` -
  `gridPinRight`, `gridScrollAreaWidth` and `gridColumnShows` - so the same rule the
  header, the cells and the hit tests use is checked in `tests/test_grid_scroll.cpp`
  without opening a window: the strip plus the columns' area plus the vertical
  track's 10 px divide the grid's width at every width, and a sweep of scrolls says
  which columns are worth drawing - a column ending exactly on the strip is not, one
  crossing it by a pixel is.
- **Verified live**, on a scan of six short clips whose `path` column was dragged to
  900 px in a 980 px window: unscrolled, scrolled a notch, and scrolled to the end,
  the boxes and the divider stay in their own space and the paths are cut at the line
  (`TV` of `media type` shows as `V`); on the **TV** tab, two changes withdrawn by
  clicking their boxes while the view was scrolled left both dimmed and struck
  through, with the strike starting at the line instead of in the gutter.

## 0.21.0 - 2026-12-18 (the encoder is a folder, and a folder setting says whether it can be used)

Two things the settings dialogs made visible once they existed. The Encoding dialog
asked for a path **to the encoder file** under a label that said only "path", while
everything the program does with that value - the job, the search, the failure
message - cares only about the folder it sits in. And every folder setting accepted
any text at all: a drive that had gone, a folder typed as a file, a share spelled
wrong, all of them silent until a job failed on them an hour later.

**HandBrakeCLI folder, not HandBrakeCLI path.** The file the encoder is always named
`HandBrakeCLI.exe`, so the only part worth typing is where it lives.

| setting | what it holds |
|---|---|
| `split_handbrake_dir` | the folder holding `HandBrakeCLI.exe`. Empty means find it: `PATH`, then `Program Files\HandBrake`, then `Program Files (x86)\HandBrake`. A named folder is the whole answer - the job never settles for a build it was not given |

- The row is labelled **HandBrakeCLI folder** and its `...` opens a **folder** picker.
  The note under it says so in one line: a named folder is the folder
  `HandBrakeCLI.exe` lives in, not the file.
- **An old value is read once and rewritten.** Through 0.20.0 the key was
  `split_handbrake_path` and named the exe. A value that ends in `.exe` is loaded as
  the folder around it; a value that already named a folder is taken as it stands. The
  first **OK** writes `split_handbrake_path` out of the file and `split_handbrake_dir`
  into it. Verified live: a config holding the old key as
  `C:\Program Files\HandBrake\HandBrakeCLI.exe` opened as `C:\Program Files\HandBrake`
  with nothing marked, and the next **OK** left only the new key behind.
- **One question, asked by both halves.** `checkEncoderFolder(folder)` in
  `src/core/SplitEncode.h` answers the exe, the badge word and the whole sentence. The
  Encoding dialog draws its badge from it, and the encode job logs the sentence it
  returned, so the red box on the row and the line in the log cannot disagree about
  what is wrong - the same reason 0.18.1 made a build you named the whole lookup.

**Folders that cannot be used are marked in red.** Every settings row whose value is a
folder is asked whether that folder can be used, and a row that cannot wears a small
red box with white words at the end of its field.

| badge | what it is saying |
|---|---|
| `Missing` | the folder the encoder row named cannot be opened (encoder row only) |
| `Unreachable` | this path cannot be opened, and neither can the drive or share it is on |
| `Not a folder` | the name is a file - or it runs through one, which is named in the sentence |
| `No HandBrakeCLI` | the encoder folder is a folder, and there is no `HandBrakeCLI.exe` in it |
| `1 bad folder`, `2 bad folders` | a list row with that many unusable entries; the footer names them |

- **Which rows are asked**: the six on **Library paths** (the source and Plex drive
  lists, the TV, Movies and quarantine destinations, and the data folder as the program
  actually resolved it) and the three on **Encoding** (the encoder's folder, the split
  roots, their output). Nothing else is asked: a preset name, a number, and the list of
  exempt titles are not folders, and the five other dialogs hold no folder at all.
- **A folder that has simply not been made is not a wrong setting.** `X:\TV\New Show`
  under a share that answers is fine, because the job filing into it makes it; a leaf
  is only marked when nothing in the chain above it answers. That is the difference
  between a plan not run yet and a drive that is gone.
- **Asked when a field is left, not on every keystroke.** A share that is not there
  takes seconds to say so - the first probe of a dead UNC host here cost 7 s - and half
  a path typed one character at a time is not yet a folder. So the rows are asked when
  the dialog opens, when a field loses the caret, when a folder is picked or a list is
  edited, and once more before **OK** stores.
- **The sentence, twice.** The first marked row's whole sentence appears under the
  fields, cut at the last word that fits the footer with an ellipsis to mark the cut,
  and **OK** writes it to the activity log: `Saved, with 2 folder setting(s) marked in
  red: "\\not-here-0-21\share\Movies" cannot be opened, and neither can the drive or
  share it is on.` **OK** still stores the value - a drive that is not plugged in this
  minute is a real setting - so the badge is a warning rather than a refusal.
- **How they are drawn.** A badge is its own small `STATIC` child in the dialog's red
  (`#C43B3B`) with white bold text, sitting between the field and its `...` button; the
  field is shortened by the badge's own measured width, so a badge never covers what
  was typed. That is also why a scripted click beside a field has to re-read the
  field's rect: a row that gained a badge lost room on its right.

**Also in this release**, both since 0.20.0:

- **The About box reads to the second.** The build stamp is now `built 2026-12-18
  1:04:12 AM` rather than a minute-resolution string: two builds a minute apart used to
  claim to be the same executable, which is the one thing a build stamp is for.
- **The Encoding dialog holds two presets.** **TV Encode preset** (`split_preset`,
  `BHP-720p`) and **Movie Encode preset** (`split_movie_preset`, `BHP-1080p`), both
  names in your own HandBrake GUI preset list, both edited, stored and read back. Every
  chunk still encodes with the TV one until the encode pass can tell a movie part from
  an episode part; the note under the fields says so.

**Tests: 6,322 → 6,420 checks.** New in `tests/test_settings_pages.cpp`: what each
folder answer means (`checkFolderPath`, `checkFolderList` - unset, an existing folder
either way with its trailing separator, a volume root, a leaf not made yet, a file, a
folder under a file, a dead UNC host, and a list of one and two bad entries), and which
rows carry a check at all (six, three, and none anywhere else). `test_split_encode.cpp`'s
encoder case now asks `checkEncoderFolder` the three bad cases and the empty row, and
still asserts that a named folder is the whole lookup. `test_config.cpp` reads the old
`split_handbrake_path` spelling and round-trips `split_handbrake_dir`. Verified against
the built window on a throwaway home, recorded in `docs/tests.md`: badges for a gone
share and a file, a badge going away when the row was fixed and the caret moved, the
encoder row's `No HandBrakeCLI` box and its footer sentence, **Cancel** leaving
`config.json` byte-for-byte unchanged, and **OK** writing the new key alone.

No engine rule, default or plan moved. The only decision that changed is where the
encoder is looked for when the field names a folder - the same decision as before, now
stated as a folder instead of a file - and the settings dialogs answer a question they
used to leave to the job.

## 0.20.0 - 2026-12-17 (the settings move out of the window and into a menu)

The Settings tab had grown into one screen holding every setting in the program, a
**Save Settings** button that wrote all of them at once, and an **Advanced** block
whose columns had to be re-flowed whenever the window changed width. It is gone. In
its place: a real Win32 menu bar - **File**, **UseCase**, **Help** - with the
settings split into eight dialogs under **File > Settings**, each writing only its
own keys. The tabs and what they do are untouched: they still report, still stage a
plan, still write their CSV and JSON, and **Dry run** is still a checkbox on the
toolbar rather than a setting buried in a dialog.

| dialog | what it holds |
|---|---|
| **Library paths** | the source drive roots, the Plex drives, the TV / Movies / quarantine destination folders, the data folder, and the two path and name length limits |
| **Connections** | the LLM base URL, model and key; the TVDB key and PIN; the TMDB key; and **Test LLM**, **Test TVDB**, **Test TMDB** beside the key each one tests |
| **Encoding** | HandBrakeCLI and the preset, the split-encode folders and their output folder, the seam search's numbers, the encode timeout and retry passes, and the switches that decide whether a file is split at all |
| **Name matching** | the rules that turn a file name into a series, a season and an episode |
| **Job limits** | review plan before applying, forget rows for missing sources, canonical share paths, remove empty source dirs, organize partial seasons, and the cap on how much of a share quarantine may move |
| **Quarantine rules** | the five rules that find a file unwatchable, and the audio language rule with its silent year and exempt titles |
| **Plex library** | what a scan records for Plex rows, what the comparison may do, the rules that say which copy is better, and the two target heights |
| **Probe and scanning** | the five numbers the probe allowance is built from |

What changed in behaviour, not only in layout:

- **A dialog writes its own page.** **OK** stores the keys it shows, **Cancel**
  stores nothing, and there is no program-wide save left to press too late. The four
  API keys still go to `config_local.json` and never to `config.json`.
- **A page is a table, not a layout.** `src/gui/SettingsPages.cpp` holds the eight
  tables of rows, each naming its setting through a `Config` member pointer;
  `src/gui/SettingsForm.h` holds the row measurement, the field get and put, a row's
  buttons and the scroll arithmetic. Both are compiled into `mo_core`, so they are
  testable without a window (`tests/test_settings_pages.cpp`).
- **Numbers step, and they cannot leave their range.** Every number row carries `-`
  and `+` that step by that row's own step between its own limits; a typed value is
  clamped the way `Config.cpp` clamps a config file, and a value that is not a
  number is refused with the row named while the dialog stays open.
- **Labels are measured, not guessed.** Each page's label column is measured with a
  GDI copy of its own label font and clamped to 150-280 px. `Movie height p` was
  clipped at the narrow end of the old fixed column; three labels were also reworded
  to say what they mean (`Movie height (px)`, `TV height (px)`,
  `Silent before (year)`). Note rows are measured too, so a note that wraps to four
  lines gets four lines and the dialog is tall enough for them.
- **The window got smaller.** The minimum fell from 1000×740 to 980×600: the wider
  number existed only so the Settings tab could show its fields, all fifteen of their
  numbers and the Plex column at once. Eleven tabs need 946 px of client, and a
  settings dialog puts no demand on the window behind it.
- **About, with a build stamp.** Help → **About Media Organizer** draws the program's
  artwork as a 128 px square - `assets/app.png`, the same PNG embedded in the
  executable and used for the title bar and taskbar icon - then the program's name,
  the version, the moment this build was compiled, a short account of what the
  program does, and OK. The stamp is regenerated on every build; a rebuild whose only
  change was re-embedding the artwork moved the stamp, which is the proof that it
  identifies the executable in front of you rather than the version string it shares
  with an older one.
- **The UseCase menu is there but empty**, one greyed "(no actions added yet)"
  entry, because the menu is for immediate actions and which ones belong there is
  still being decided.
- **Log messages name the dialog that owns a switch.** "Every quarantine rule is
  switched off" now points at **File > Settings > Quarantine rules**, and the
  review-plan, prune-rows, split-encode-folder, Plex-drive and probe-allowance
  messages and comments were retargeted the same way.

**One bug the re-plumbing exposed.** The dialog builds a page's rows and then creates
their buttons, and the captions were looked up by the nth button on the page rather
than by the row's own list. On the Encoding dialog - whose early rows carry pickers -
every number row therefore drew **two `...` buttons instead of `-` and `+`**. The
decision now lives in `rowButtonsFor` / `rowButtonLabel` next to the row definition,
where it can be tested: the suite asserts that a stepper appears only on a number
row, that every button on every page has a caption, and that a row that both picks
and tests gets two distinct buttons. Verified live: three `+` clicks took
**Black seam (s)** from 0.6 to 0.75, and forty `-` clicks stopped exactly at that
row's 0.05 floor instead of going under it.

Verified against the built window, on a scratch `MEDIAORGANIZER_HOME`: each of the
eight dialogs opened, sized to its own page and closed; **Cancel** left
`config.json` byte-for-byte unchanged while OK wrote only its own keys, with the
four keys landing in `config_local.json`; a typed `99999` in **Max name length**
came back stored as 255; **Test TMDB** and **Test TVDB** ran as jobs from the
Connections dialog and wrote their log files; the drives editor opened from a
dialog's list row, and cancelling the **dialog** afterwards still left
`config.json` untouched; a folder list typed straight into a dialog's row came back
in `config.json` as exactly those entries after **OK**; and the window was taken to
its new 980×600 floor - and refused to go below it - with the menu bar, all eleven
tabs, the toolbar, the grid, the divider, the log and the status line all still on
screen.

No engine rule, default or config key moved, so the same config still produces the
same plan; the config block is still called `"advanced"`. The suite went from
14,346 checks to 6,322 because the Settings tab's own layout suite - its sweeps over
window heights, log heights, scroll offsets and Advanced-block column arrangements -
went with the tab; `tests/test_settings_pages.cpp` now covers the pages, the fields,
the measured heights and the dialogs' scroll arithmetic instead.

## 0.19.1 - 2026-12-17 (a short file gets cut, and 313 more names say where they go)

Two things the 0.18 write-up had left on the record as known gaps, done in one
release. Neither changes a decision the engine already made correctly: 14,289
checks went to 14,346 with no existing expectation edited.

**Split Files: the short file that could not be planned.** A five-minute source with
one black gap used to come back `error: content span too short to split`. It was
never a bad file: the intro search looks at the first 260 s of the file and the
credits search at the last 250 s, so on anything under about eight minutes **one gap
answers both**, and the content span measured from that gap back to itself is
negative. The two edges are now chosen together, each kept only if it leaves 160 s
(2 × the edge padding) of content for the parts:

| what the file has | what the plan says now |
|---|---|
| one black gap at 148-152 in 300 s | `0.00,150.00,300.00`, flagged, note *"one black is both the first and the last: cut there"* |
| an intro black at 20-26 plus that gap | `26.00,150.00,300.00`, flagged, note *"credits edge dropped: too close to the intro black"* |
| an intro black and a credits black 800 s apart | unchanged, both edges, no notes, status `ok` |
| 40 s of anything | still an error, and the message says why: *"content span too short to split: 40.0 s of content, 160 s needed for the edge padding at each end"* |

One gap is treated as one seam rather than two edges, and every fallback leaves a
note, so the row is `flag` (needs a look) and never a silent guess. Verified with
generated media, not just with the pure function: two 300 s ffmpeg samples in a
scratch home, run through the real `split` job, giving the two sets of numbers above.

**Parsing: the spellings the rules walked past.** The evaluation's offline probe over
this library's 1,557 unreadable names was re-run as the measuring stick: **126 names
resolved before, 439 now** - 404 TV and 35 movies - with **0 of the 126 changing or
regressing**.

| the name | what is read now |
|---|---|
| `Slow Start Episode 01 [BDRip 1080p HEVC FLAC]` | episode 1: `Episode` no longer needs a `Season` word beside it (and the `[BDRip` that a cut at `1080p` leaves behind is dropped with the release tags) |
| `Fairy Tail 100 Years Quest - 017 - Strength To Live`, `Lucky Star - 07 - Image` | a number between two dashes is the episode, and the episode title survives in the title field |
| `CASTLE TOWN DANDELION - 09 (BD 1080P HI10 FLAC) [B6B9A1EF]` | episode 9: trailing bracket groups may be space-separated, which matters because this library's download manager appends ` [8F3C21D0]` to thousands of names |
| `Assault Lily Bouquet 01` in `Assault Lily Bouquet (2020) S01 E12` | a trailing bare number is the episode inside a season directory (85 such names) |
| `Tom And Jerry 02.mkv` in `Tom And Jerry (1940) S1940 1080p BluRay…` | a folder's four-digit season, the same spelling the file-name rule has read since 0.15; `parseSeasonDirName` matches it too, so the TV job reuses `Tom And Jerry (1950) S1950 E14` instead of building a second folder beside it |
| `Legacy Video\Encode HD 3\The Lost Boys.mkv` | a **movie** (35 of them), so the Movies job asks TMDB for the title and takes the year from the answer instead of the row sitting in review as *Unparseable filename* |

Two guard rails matter more than the rules themselves. A folder called `Video`
decides nothing - the first version counted it, and 134 anime episodes came out
`MOVIE`; the list is only words that mean movies (`Movies`, `Film`, `Home Video`,
`Legacy Video`, `Encode HD`, `Encode HD 3`, `Encode HD Queue`), and those names also
stopped being offered as *series* names (`Encode HD 3` was a series candidate). And a
season folder is what licenses a bare trailing number, so `Movies\Apollo 13.mkv` is
still a film rather than episode 13 of a show called Apollo. A new
Settings → Advanced switch, **Movie folders mean movies**
(`advanced.parse_movie_folders`, default on, checkbox and `config.example.json`
comment added), turns the type-from-folder rule off and reproduces the 0.18 rows
exactly - checked through the program as well as the rules, by scanning two generated
files in a scratch home with the LLM fallback off: on, `Encode HD 3\The Lost Boys.mkv`
scans as `MOVIE, source=RULE`; off, the same file scans as `UNKNOWN, source=NONE` and
goes to the review queue. The other five changes are spelling recognition, and each
one only fills what the name left empty.

What is still unresolved is mostly information the library does not hold: of the
1,118 left, **668** had an episode number read but no season in the name or either
folder above it (`The Apothecary Diaries - Episode 25 - Maomao` loose in `Anime
Series (unsorted)`) - the review queue finishes those by hand, because inventing
season 1 files a wrong folder per file. Multi-episode names (`S01E13E14`) stay
unresolved in the parse on purpose: the Split Files job reads both numbers off them.

## 0.19.0 - 2026-12-17 (the grid says the same thing before and after the button)

Four complaints about the Quarantine tab's grid turned out to be three different
bugs and one missing explanation. The header row changed when the button was
pressed - `action / file / to / why` while a plan was waiting, then
`id / file_path / size / media_type / reason / action / quarantine_reason / to`
after a run - which reads like the tab lost its table. Two of those columns said
the same thing twice (`reason` and `quarantine_reason`), and the sentence in them
was a category name, not an explanation: `Probe failed` does not tell you which
probe, or what it saw. And the vertical scroll bar did nothing when you clicked in
the space above or below its thumb, because that click was never a scroll-bar
click at all: it fell through to the row hit test and selected, or withdrew, the
row that happened to be drawn under it.

| Complaint | what it was | what it is now |
|---|---|---|
| the header row changed | the report table and the staged-plan table were built from two different lists of names | Cleanup and Quarantine show **one table**, `id / file / size / media type / action / quarantine reason / to`, before and after the button |
| two columns, one fact | the report wrote `reason` (the category) beside `quarantine_reason` (the same category) | one cell: `<rule>: <what the rule saw>` |
| `quarantine_reason` was cryptic | the cell held the category label (`Probe failed`, `Unresolved`) | the rule and its evidence, e.g. `Low-confidence parse: the name was read as "Big Bang" on a guess of 42%` |
| the scrollbar "not working" | the track's area was over the grid, and a click there reached `rowAt()` | the track is hit-tested before the rows: click pages three quarters of a screen, drag moves the thumb, nothing is selected |

- **One name list per table.** `core/ReportColumns.h` is where the quarantine and
  junk tables' seven column names live, so the job's report and the GUI's staged
  plan cannot drift. The CSV and JSON files on disk keep the snake_case names the
  specs quote; the grid spells them as words through `gui/ColumnTitles.h`
  (`file_path` → `file`, everything else un-snake-cased), which also owns the
  default widths - the sentence column 460 px, the number columns not.
  Translation is idempotent, which is what lets a report header and a staged
  header be compared at all.
- **The finding is per rule, and it is stored.** `QuarantineCandidate` gained
  `finding`, and every rule writes a sentence with its evidence in it: the
  extension for the unrecognized-format rule, the parsed title and the confidence
  percent for the low-confidence one, the audio and subtitle tags for the language
  one, which probe failed and how for the unusable one - refreshed after the
  re-probe when the second probe is what changed the verdict. The junk crawl uses
  the same table with `Junk file: ` plus the classifier's own text, and now does
  one database lookup per hit instead of a separate media-type guess
  (`mediaTypeFor` is gone). `plan_actions` carries `media_type` and `finding`
  (added by the usual `ALTER TABLE` step, empty on an older plan), so the staged
  plan can show the row the report showed instead of half of it, and its `to`
  column spells out the folder the mover will pick -
  `…\Quarantine\TV\Wrong language` rather than the quarantine root alone.
- **The rows' bar is arithmetic now, not three copies of a guess.** The thumb's
  height, its position, the first row under a grabbed thumb and the page step are
  `gui/GridScroll.h`'s, so the draw pass, the drag and the page click agree. A
  thumb is proportional to the rows on screen, floored at 24 px so a 5,000-row
  plan is still grabbable, and a page click moves 3/4 of the visible rows so some
  rows stay in sight. Thumb and track are hit-tested half-open - the pixel between
  them belongs to exactly one of them - the vertical thumb gets the up/down cursor
  the sideways one has always had, and the drag that used to be written inline in
  `MainWindow` is one call to the widget.
- **The other tabs were checked, and two of them really do have two tables.**
  Duplicates, TV and Movies report *per group* and *per series*, and stage *per
  file change*, so both tables stay and the summary band now says which is on
  screen: *"The grid shows the report, not a staged plan: 1 row(s), one row per
  duplicate group, not per file."* / *"The grid is the staged plan, one row per
  change; that job's report was one row per duplicate group, not per file."*
  Showing a report also clears the band's staged counts and the grid-row-to-action
  map, which used to survive into a report view and keep claiming changes were
  waiting after the plan had been cleared.

Verified in a scratch home (120 junk files staged, 9 unreadable videos, then one
real duplicate pair and a parsed series): the junk and quarantine report CSVs come
out with the same seven headers and no `reason` column; the Cleanup tab's staged
grid and its report grid show the same header row and the same thumb position; one
click in the track below the thumb moved the view from `notes001` to `notes016`
with nothing selected and nothing withdrawn, and dragging the thumb to the bottom
of the track landed on the last page; the Duplicates tab shows the report table
labelled as one row per duplicate group and, after an apply run, the staged table
labelled as one row per change. **14,289 checks, 0 failures.**

## 0.18.1 - 2026-12-17 (a build you named is the build you get)

Putting the HandBrake CLI into `Program Files\HandBrake` (the follow-up to 0.18) exposed a
behaviour that had been wrong since the encode pass was written, and could only show once
a *second* encoder existed on the machine: `encoderPath` treated **HandBrakeCLI path** as
a hint rather than a decision. A configured path that did not exist fell through to the
`PATH` and `Program Files` lookups, so a batch whose setting pointed at a moved, renamed
or deleted exe encoded quite happily - with a different HandBrake than the one the
settings screen was showing, and with nothing to show for it but a different encoder name
in the per-chunk logs. Two unit checks began failing on this same machine state for the
same reason: they had assumed no HandBrake lived under `Program Files`.

- **A configured path is the whole lookup.** With **HandBrakeCLI path** set
  (`split_handbrake_path`), that is the answer: the file itself when it exists, otherwise
  *not found* - no `PATH`, no `Program Files`, no substitute build. An empty field keeps
  the search as it was: `PATH`, then `Program Files\HandBrake`, then
  `Program Files (x86)\HandBrake`.
- **The message says which case it is.** An empty field is the old advice (install it, put
  it on `PATH`, or point the field at it); a set field quotes the path that was not found
  and says plainly that the job will not encode with a different build than the one asked
  for. Either way it is one message, nothing encoded, nothing touched.
- **`tests/test_split_encode.cpp`:** that test went from 3 checks to 6 - a configured path
  that exists must be returned verbatim (the regression: it used to be replaced by the
  installed one), and a configured path that does not exist answers empty whether the
  missing file sits in a folder that exists or in `Program Files` itself. Bare names in
  the field still count as another thing to search for, and still stop there.
  **14,009 checks, 0 failures**, four more than 0.18 (three of them new, the fourth being
  the empty-field check, which only runs on a machine that has an encoder to find).

Verified against three real encoders, not just the fakes, in a scratch home with four
synthetic pairs staged one at a time:

| **HandBrakeCLI path** | what ran | result |
|---|---|---|
| empty | `C:\Program Files\HandBrake\HandBrakeCLI.exe`, named in all six chunk logs of a 6-episode batch (22 s) | six files published, none left as `.part.mp4` |
| `…\Split-File Encodes\tools\HandBrakeCLI-1.9.2.exe` | that 1.9.2 build, per the chunk log | `done` - 128.000 s and 131.000 s against planned 128.000 and 131.000, where 1.11.2 publishes 128.011 s and 131.019 s for the same cuts: both inside the tolerance, which is why the check is a band and not equality |
| `C:\Program Files\HandBrake\HandBrakeCLI-NOPE.exe`, while the real 1.11.2 sits in that same folder | nothing | `FAILED: HandBrakeCLI.exe was not found at the configured path "…"`, 0 outputs, 0 part files, chunk rows untouched |

The earlier 0.18 verification of the bad-path case had looked correct only because
`Program Files` had no HandBrake CLI in it yet.

## 0.18.0 - 2026-12-17 (the plan becomes files: HandBrakeCLI cuts the episodes out)

0.17 could find the seams and stage a plan; nothing yet turned that plan into one file
per episode. This release adds the encode pass, using the same engine the audited Python
pipeline used - HandBrakeCLI, driven by a preset from the user's own HandBrake GUI - and
it is the first pass in the program that writes media into a library. Everything about
its shape comes from the 1,669 outputs that pipeline produced, and from the two failures
that shaped it.

- **`src/core/SplitEncode.{h,cpp}`, the twelfth job** (`split_encode`, CLI verb
  `split-encode`, the **Encode Episodes** button on the Split Files tab). It reads the
  staged plan back out of `split_chunks` - which is why a batch that was interrupted, or
  a program that was restarted, resumes where it stopped - and encodes one output per
  chunk row that is not already `done`.
- **The exact command, because the forgiving one is wrong.**
  `HandBrakeCLI.exe -i <src> -o <out>\<name>.part.mp4 --start-at seconds:<start>
  --stop-at seconds:<stop-start> --preset-import-gui --preset "<preset>"`. A bare number
  in those two range arguments is accepted by the parser, **silently ignored**, and the
  whole file is encoded; and `--stop-at` is a *duration counted from* `--start-at`, not
  an end position, so passing the end cuts the part short by the length of the intro.
  Verified on HandBrakeCLI 1.9.2 and 1.11.2, and pinned in the tests.
- **Nothing is trusted until it is measured.** The encoder writes `<name>.part.mp4`;
  `ffprobe` reads that file's duration; the planned name is reached only by renaming a
  part whose length is within `max(6 s, 3%)` of what was asked for. A part that fails is
  deleted, so the next pass is never handed a file that looks like a partial output.
  That check is what catches the silent range-argument bug and anything else an encoder
  gets up to. An output this program did *not* just write is held tighter: ≥ 20 MB and
  within **3 s**, or it is not believed.
- **Long share paths get a drive letter, because the tool has a 260-character limit.**
  HandBrakeCLI reports "unrecognized file type / 0 valid titles" for a 300-character
  path that `ffprobe` reads without complaint. A path too long for it is rewritten
  through a mapped drive: the machine's existing mappings are reused
  (`remoteRootAsUnc`), otherwise the *deepest* root - the folder holding the file, then
  the share - is mapped with `WNetAddConnection2W` (`subst` will not do it: it refuses a
  UNC target), skipping the letters Q-T the shell hands out invisibly, and everything the
  run mapped is unmapped when it finishes. A path that cannot be shortened is reported
  with its length in the note, since that is the one thing the user can act on.
- **A batch runs for hours on a network share, so it assumes things will break.** Each
  chunk has its own log file under `<data>\logs\split_encode\<episode>-part<n>.log`,
  starting with the command line that was run; the batch makes `advanced.split_encode_passes`
  passes over its failures (3 by default) with a 15 s pause and a share check between
  them; a missing output folder waits up to 900 s for the share to answer; and the rename
  into place tries eight times, because the encoder's own process, antivirus and the
  media server all like to hold a just-written file.
- **Cancel means stop, not "finish first".** `RunTool` grew a `cancelled` predicate
  polled on a two-second pulse (`src/core/RunTool.{h,cpp}`), so pressing Cancel during a
  five-minute encode ends the child instead of waiting it out. A chunk interrupted that
  way is reported `cancelled`, not `failed` - its part file is kept for the next run's
  salvage check, which verifies it and publishes it rather than re-encoding ten minutes -
  and chunks that were never reached are counted separately.
- **Estimated cuts stay a decision, not an encode.** A chunk whose source was flagged
  (the seam was proportional, not measured) is reported as `skipped` and left waiting
  until **Encode estimated cuts** is switched on: burning half an hour of encoding on a
  seam that may be several seconds into an episode is the wrong order.
- **Settings:** **HandBrakeCLI path** (empty = find it on `PATH` or in
  `Program Files\HandBrake`, with a `...` file picker for the portable build) and
  **Encode preset** (a name in the user's own GUI preset list, read through
  `--preset-import-gui`, default `BHP-720p`) - `split_handbrake_path` and `split_preset`;
  plus the *Split-file encodes* Advanced group's new switch
  (`advanced.split_encode_flagged`) and its two numbers
  (`split_encode_timeout_seconds` 7200, `split_encode_passes` 3). The Settings form is now
  19 rows and the Advanced block 17 numbers; both were checked for clipping and for
  scrolling at 1500×980 and 1000×740.
- **The tab's third view** is the run report itself - episode, part, source, start, stop,
  length, output, **status**, **encode** (seconds the encoder took), **notes** - with
  **Show encode run** appearing after a pass has reported. The pass also writes the plan
  tables back: `done` rows carry their measured length, their encode time and their log
  path, so **Show each episode** says what happened to every planned file long after the
  run, and a re-run costs nothing.
- **Verified with a real encoder, not only with fakes.** A five-minute sample with an
  intro black, a seam black and a credits black plans as `24.50,152.50,283.50` (status
  `ok`); HandBrakeCLI with the GUI's `BHP-720p` preset publishes
  `Sample Show.S01E01.mp4` at **128.011 s** and `.S01E02.mp4` at **131.019 s** against
  planned 128.000 and 131.000. Running the pass again reports *nothing to encode: all 4
  planned episode file(s) are already done*; a bad encoder path stops the whole job with
  one message and touches nothing; the dry run writes a report and encodes nothing.
  That pass was then repeated with the encoder in its usual place - the CLI build of the
  same HandBrake 1.11.2 as the GUI, installed at `C:\Program Files\HandBrake\` - and with
  **HandBrakeCLI path** left empty: the job found it there and encoded the same two
  episodes to the same measured lengths, so a machine with HandBrake installed normally
  needs no setting at all.
  **14,005 checks, 0 failures**, 120 more than 0.17, the new `tests/test_split_encode.cpp`
  covering the command's exact spelling, the tolerances, all eight verdicts, the
  already-on-disk test, the map/rewrite arithmetic, a batch against a stand-in encoder
  (publish, resume, flagged-skip, a failure rescued by the second pass, a cancelled
  batch), and the part-file salvage and deletion cases.
- One limitation found while doing it and left alone on purpose: on a file shorter than
  about five minutes the intro and tail soft scans can both latch onto the one black
  gap, collapsing the content span, and the row is reported as
  *content span too short to split*. That is an error row, never a wrong cut, and real
  single-episode-length files have intro and credit blacks near the ends.

## 0.17.0 - 2026-12-17 (a file that holds two episodes is recognized, and cut into two files)

The library holds releases that are not one episode per file:
`SuperKitties.S01E29E30.Cat.Tree.Caper.-.Showstopper.1080p.DSNP.WEB-DL.DDP5.1.H.264-LAZY.mkv`
is one file with two episodes in it - intro, episode 29, a bumper, episode 30, credit
bumpers - and the release label spells both episode numbers. Filed by the TV job such a
file parses as its *first* episode: it is renamed as one episode, and the second episode
inside it is invisible to the library, the counts and the lookup. So the C++ port now
carries the whole pipeline that handles them, ported from the Python project that was
built and audited against this library's 907 split files (final audit `good=1669`,
`wrong=0`, `missing=0`).

- **`src/core/SplitFiles.{h,cpp}`, the eleventh job.** Its name parser reads the season,
  the first and last episode and the release's title region out of the file name, cutting
  everything from the first resolution token (`1080p`) onwards away first, recovering the
  series from the folder when the file name has none, and keeping a year that sits inside
  the prefix (`Aquaman.1967`) out of the TVDB query. `S01E29E30`, `S01E01-E02`,
  `S01E01.E02` and `S01E01 - E02` all read as two episodes; a second number with no `E`
  in front of it does not (across 800 real split files that spelling never appeared).
- **TheTVDB beats the release label.** `TvdbClient::allEpisodes` reads the paginated
  episode list, the one known to be complete and the only one carrying every runtime, and
  `matchSplitEpisodes` looks for each episode's TVDB title inside the release's own title
  region - exact folded substrings first, then a sliding-window LCS score accepted at
  0.85, placements not allowed to overlap. When as many episodes match as the name
  claims, those are the episodes: `S05E14E15` becomes TVDB's E15 and E16, with a note
  saying it was renumbered. Otherwise the label's numbering stands and the names come
  from TVDB by number, or from splitting the release title at ` - `, ` & ` or `AND`.
- **The cut points come from the file.** ffmpeg's `blackdetect` over a head, middle and
  tail window (`scale=160:-2,fps=12,blackdetect=d=0.6:pix_th=0.10`, `-copyts` so the three
  windows report one timeline), a whole-file scan for anything under 15 minutes, intervals
  merged across a gap of 2 s. Content starts at the end of the first intro black, ends at
  the start of the **last** black in the tail window - the last, so a credit bumper cannot
  cut the final episode short - and the seams between are the midpoints of the merged
  blacks, assigned in episode order to the runtime-proportion targets and rejected if the
  best fit lands more than 30% of the span away from one. A softer second pass
  (`d=1.0`, `pix_th=0.25`) rescans the head, the tail and a window around each target for
  a fade that never reaches true black; failing that, the split is proportional and the
  row is **flagged, never skipped**.
- **TVDB runtimes are ratios, never absolute cut times.** For kids series TVDB lists the
  length of a whole block - a "12 minute" entry may cover two segments - so a cut time
  built straight from it lands in the middle of an episode. The lengths aim the search and
  sanity-check the result; they do not decide it.
- **The plan is staged, and resumable.** `split_sources` (one row per source file, its
  bounds and lengths as text, its status and its notes) and `split_chunks` (one row per
  planned output file, with `start`/`stop`/`length` and, later, what the output actually
  measured). `replaceSplitChunks` rewrites a source's chunk list but keeps rows already
  `done`, matched first by part number and then by output path, so re-running after an
  interrupted batch costs nothing; a planned output already on disk (≥ 20 MB and `ffprobe`
  within 3 s of the planned length) is recorded as `done` on the spot. This release
  **writes no media** - the encodes themselves are 0.18.
- **The new Split Files tab**, between Plex and Settings, is a report tab with two views
  of that one plan: one row per source file, or one row per planned episode file with
  **Show each episode**. It reads the program's own tables, so opening it after a restart
  still shows what is waiting. The column lists and the cell text live in `SplitFiles.h`
  (`splitSourceColumns`/`splitChunkColumns`/`splitSourceCells`/`splitChunkCells`), so the
  grid, the CSV/JSON report and the database cannot drift apart.
- **The TV job leaves these files alone** (`advanced.split_recognize_multi`, on):
  `jobOrganizeTv` skips a row whose own name spells two episodes, counts them in the log
  line and says in the summary that the Split Files tab handles them.
- **Settings:** a new form field, **Split-encode folders (;)**, with the same pencil-button
  list editor as the two drive lists, and **Split encode output folder** with a `...`
  picker; `split_roots` and `split_output_root` in `config.json`. Those roots are crawled
  only by this job - a split folder is not a source drive, since its files stay where they
  are and episode files are copied *out of* them. Under **Advanced**, a *Split-file encodes*
  group (multi-episode files go to the tab, find cuts in the media, TVDB lengths guide the
  cuts, estimated cuts allowed) and five numbers (black seam s, black pixels %, scan window
  s, scan max s, max parts). The black-seam length is the form's one decimal field.
- **`src/core/RunTool.{h,cpp}`**: the general external-tool runner the detector uses -
  merged stdout+stderr drained on a helper thread, a timeout that kills the child and
  returns what was read, and `findTool` so a missing ffmpeg is reported as a missing tool
  rather than as a file with no black frames in it. `ffprobe` deliberately keeps its own
  runner with its size-based allowance.
- **Verified against the audited pipeline, not just against itself.** Dry runs over three
  real folders - broadcast encodes with real seams, three-episode Woody Woodpecker
  releases, streaming masters with none - give 29 source files whose cut points reproduce
  the reference `work/cutpoints.csv` **to the hundredth of a second, every one of them**,
  and the two the reference flags are flagged here for the same reason
  (`end_to_eof`/`even_split_fallback` and `soft_fade_detect`): `31.58,461.54,882.38,1332.42`
  and `43.17,449.12,856.17,1262.00` are the same numbers on both sides. One real bug that
  comparison caught: `runtimeRatios` normalized `1.0` per part instead of each part's own
  runtime, so a two-part file's seam target landed 60 s into the intro and every file in
  the folder fell back to an estimated cut. **13,885 checks, 0 failures**, including
  `tests/test_split_files.cpp`: the name forms, the blackdetect parse and merge, the scan
  windows, seven `planCutBounds` cases with worked numbers (real seams, no intro, a bumper
  in the tail, three episodes, no blacks at all, estimated cuts switched off, a soft fade
  found only by the looser pass, a soft seam outside the content span refused, a badly
  shaped pool rejected), the ratio arithmetic, the title spelling and splitting, TVDB
  renumbering against a fallback list, output-path uniqueness, the table shapes and the
  database round trip that keeps a `done` chunk through a re-plan.

## 0.16.0 - 2026-12-17 (the grid scrolls sideways, so a column can be wider than the window)

The header bar has resized columns since 0.9.0, but a column could never be wider than
the grid: `Grid::fitToAvailableWidth` scaled the whole list down to whatever the window
happened to have, so a `file_path` column that wanted 1,200 px got the room left over,
and widths saved in a wide window came back shrunk in a narrow one. Both limits are
gone, replaced by the ordinary answer - the columns keep the widths they were given and
the view slides.

- **A sideways scroll bar along the bottom edge of the grid**, 10 px, drawn only while
  the columns are wider than it: its thumb drags, a click on the track beside it pages
  three quarters of a width that way, and the wheel reaches it two ways - a tilt
  (`WM_MOUSEHWHEEL`) or **Shift** + wheel - 80 px a notch. The check column stays pinned
  at the left, so a row can still be ticked while the rest of it is off to the side, and
  the vertical track's 10 px is always taken out of the column area: a layout that
  jumped sideways whenever a plan grew long enough to need that bar would be unreadable.
  While the sideways bar is shown, the rows give up its 10 px of height.
- **Dragging a column border past the right edge of the view takes the view with it** -
  which is how a column becomes wider than a window, since the pointer cannot. The view
  moves at most 10 px per mouse message, and because a pointer parked at the edge sends
  no further messages, a 120 ms timer (`kColumnEdgeTimer`) keeps feeding that same step
  while the dragged border sits outside the view. The width is recomputed from
  `scrollX - dragStartScroll` at every step instead of accumulated, so a border dragged
  out and back to the point it was grabbed leaves the column exactly as wide as it
  started.
- **The ceiling is now 2,400 px** (`kGridMaxColumnWidth`, floor 44) instead of the room
  the grid has - so **double-clicking a border to fit it to its content** can finally
  size a `file_path` column to the longest path it holds.
- **Every drag takes the mouse** - `SetCapture` at each of the four arms (log divider,
  column border, vertical thumb, sideways thumb), released once the drag flags are down,
  with `WM_CAPTURECHANGED` ending whatever drag is live - so a resize that runs off the
  window keeps going and always finishes.
- `fitToAvailableWidth` is deleted rather than put behind a switch: the widths the user
  set are the widths that are drawn, and an Advanced toggle for it would only ask the
  user to guess which of two layouts a saved config means. The scroll arithmetic
  (column area, whether the bar is needed, the body height it costs, the scroll range,
  the thumb's width and place, how far a dragged border has left the view) lives in the
  header-only `src/gui/GridScroll.h` - the same pattern as `SettingsLayout.h`, because
  `mo_tests` links `mo_core` and cannot reach `src/gui/Widgets.cpp` - and the header
  band, the row band and the thumb band are each clipped to the grid, so a column that
  has slid past an edge cannot paint over the window beside it.
- Verified on the live window, 1,084 px of client width: dragging the Dashboard's
  `status` border to the edge of the window and holding there 3 s grew it to 1,017 px
  (164 as it started, 619 of pointer travel, 234 of view scrolled), the thumb came out
  486 px of a 1,068 px track for the resulting 2,323 px of columns, its left edge
  tracked the scroll to the pixel through thumb drags and both wheel routes, and the
  check column stayed pinned through all of it. **13,740 checks, 0 failures.**

## 0.15.0 - 2026-12-16 (two ways a season and episode get written, and what a retired share leaves behind)

Two things the live library reported, in one release.

- **Two season/episode spellings the rule parser did not know.** A quarantine dry
  run named 1,557 rows as `Unparseable filename`, and an offline check of every one
  of them against the parser said 126 of them are catalogued in a shape the rules
  simply do not cover - not damaged names, not review-worthy names, just two
  spellings:
  - **the episode marker written out**: `S01EP11`, `S01 EP 04` (common in anime
    releases) - the season, then `E` or `EP`, then the episode number;
  - **a 4-digit season, which is not a season number at all**: `S1950E01` is the
    year that season first aired, then the episode number - how cartoon shorts get
    catalogued (`Tom.And.Jerry.S1950E01...`). It goes in the season slot, because
    that is what groups and orders the files; the `year` still comes from the name
    or the `(YYYY)` folder. Only `19xx`/`20xx` is accepted, so `S1234E01` stays
    unresolved instead of inventing season 1234.
  Both are one widened rule in `ruleParse`, not a second parser, so they behave like
  every other season/episode rule: first match wins, matched text is removed from
  the title, and the parse is marked decisive rather than review-flagged. Those 126
  rows needed no special repair - a normal **Scan Inventory** re-parses them,
  because a row whose `parse_source` is `NONE` already counts as stale to the scan.
  What was *not* touched is the rest of the list: a bare trailing `Show 01` with no
  dash, `Episode 7` with no `Season` word outside a season folder, and movies whose
  name carries no year stay as they were, for another day. The 756 new candidates
  under `\\bmanske-plex-pc\Plex-J\Overflow` also stayed: that share is new to the
  source list and mostly holds the same names, seen below.

- **A share you stopped organizing keeps its inventory rows, and they keep being
  acted on.** Dropping `\\bmanske-plex-pc\Plex-K\Overflow` from **Source drives**
  left 5,678 rows in the database. The next quarantine run offered 342 of them for
  moving. Nothing will ever look at those rows again - every scan starts from the
  roots the config names - yet they are counted as the library and quarantined from.
  The Inventory tab now has **Remove Rows for Missing Sources**, backed by a tenth
  job (`src/core/StaleRows.cpp`, `prune_stale_rows`) and
  `advanced.prune_missing_source_rows` (**off** by default, shown as **Forget rows
  for missing sources**):
  - a row is stale when the root it was crawled from belongs to no root the app
    knows: the source drives, the Plex drives, and the TV / Movies / Quarantine /
    temp roots - the write roots included because a moved row is stored under where
    it went, so leaving them out would call every organized file stale;
  - roots compare the way Quarantine compares paths (case, `/` vs `\`, `\\?\`
    prefix, trailing separator), and a root counts as known when it is inside a
    known root **or contains one** - narrowing a source from `H:\Media` to
    `H:\Media\TV` leaves the wider rows alone;
  - it **only ever deletes rows, never files**, both modes write the list as a
    CSV/JSON report first, a dry run deletes nothing, and every deletion is
    recorded in `actions_log` as `DROP_ROW` with the root that made it stale;
  - a config that names no root at all makes nothing stale, so a broken source
    list cannot empty the library, and with the switch off the button stops and
    says why. Also `--cli prune-rows`.

  Deliberately not stale: a source that is simply offline today keeps its rows -
  the decision is what the source list says, not what the network answers. Put the
  share back and **Scan Inventory** rebuilds them.

The offline comparison of 1,557 unresolved names against the parser (a throwaway
`nameprobe.exe` linking `mo_core.lib`) is what separated "the parser missed this"
from "the name says nothing", and it is how the 126 were counted before any rule was
changed. Test suite: **13444 checks** (was 13364).

## 0.14.0 - 2026-12-10 (one timeout for every file was the wrong number)

- **A fixed probe timeout cannot fit a library this mixed.** 0.13.0 put the
  timeout in Settings, but it was still one number for every file. A UHD disc rip
  can be over 50 GB; the sources here are local spinning disks, local SSDs, a
  Windows share and a Plex server. The network is 10 Gbit, but a share answers a
  file request at about 30 MB/s whatever the wire says, and a local volume
  measures nearer 60 MB/s. So the time one ffprobe gets is now worked out from the
  file and where it lives, and the old key became the floor under it:
  `probe_timeout_seconds` (**180**, clamped to 5..86400),
  `probe_local_mb_per_second` (**60**), `probe_share_mb_per_second` (**30**),
  `probe_margin_percent` (**25**, for a slow moment on the disk or the wire) and
  `probe_spinup_seconds` (**30**, for a spindle to come up) - five fields in
  Settings > Advanced. The allowance is
  `ceil(MB / MB per second) * (100 + margin) / 100 + spin-up`, never under the
  floor and never over a day, because one file must not hold up a whole-library
  scan forever. A 1.4 GB file on the Plex share gets 93 s, a 50 GB file on that
  share gets 2,164 s, and the same file on a local disk 1,098 s; a file with no
  size in the directory listing gets the floor. `pathOnShare` picks the rate: a
  UNC path or a `\\?\UNC\` path is a share, and a drive letter is asked of Windows
  (`GetDriveTypeW` == `DRIVE_REMOTE`), so the four mapped network drives on this
  machine read like the Plex share and the local volumes like local disks. The
  scan, the quarantine re-probe and the Plex comparison all use it.
- **A timeout line now shows its arithmetic**, because "timed out after 180s" said
  nothing about whether the allowance was sensible:
  `could not be read, left alone: <path> (ffprobe timed out after 93s (1470.3 MB
  read at 30 MB/s on a share, +25%))`, and the run's summary reads
  `... 1 file(s) could not be read inside the time their size and source allow,
  and were left alone.`
- **Verified in the app**, with the floor temporarily at 60 s so the file's own
  allowance was in force: the Quarantine dry run over the same 2,104 candidates
  finished, naming that file with `ffprobe timed out after 93s (1470.3 MB read at
  30 MB/s on a share, +25%)` and
  `DRY RUN: 2103 file(s) would be quarantined, nothing was moved. 1 file(s) could
  not be read inside the time their size and source allow, and were left alone.` -
  1,470 MB at 30 MB/s is 50 s, +25% is 63 s, +30 s spin-up is the 93 s in the log,
  and the file was still on the share, untouched. Back at the 180 s floor the same
  probe answered 170 s in with `no video stream or zero duration (file corrupt?)`,
  a *file* verdict, so the run planned all 2,104 rows; run again at the same floor
  it never answered and the file was left alone. Which of those two happens
  depends on whether the share answers that day - the allowance is a safety net,
  not a way to make probes fast, and a too-short one is what turns a
  slow-but-answerable file into an unreadable one.
- **The Settings tab could hide its own switches**, found while making room for
  five more numbers: the Advanced block is painted straight onto the window, so
  the log panel painted over the bottom of it, and at the smallest window the last
  switches and every number after them were simply gone - the block wants three
  columns of five rows, about 1000 px, and the window is 1000 px wide. The log now
  leaves the block as much room as it leaves the form (`advHeightNeed` in
  `gui/SettingsLayout.h`), the rows pack together down to a readable 18 px pitch,
  and what still does not fit **scrolls**: the wheel over the tab, a thumb in a
  narrow track at the tab's right edge, or a click on that track. Edit boxes that
  scroll away are hidden and checkboxes outside the band cannot be clicked, so a
  click always lands on the control it appears to be on, and the block is painted
  only inside its band so it can never cover the log or the tab strip. The
  window's minimum size is unchanged: every switch is reachable at it now.
- **Tests: 9,333 -> 13,364 checks, 0 failures** (Debug and Release).
  `test_ffprobe.cpp` works the allowance out by hand - the floor, a share against
  a local volume, 1.4 GB and 50 GB files, a file with no listing, junk and
  boundary rates, the one-day cap - and checks which paths count as a share (UNC,
  `\\?\UNC\`, a long-path prefix, a relative path, an empty path) and that a real
  file reports its size. `test_config.cpp` checks the five keys: defaults, clamps
  at both ends, junk values, save/load round trip. `test_quarantine.cpp` expects
  `Unverified` for the size-and-source timeout wording and for a stalled pipe
  read. `test_settings_layout.cpp` measures the Advanced block (columns, captions,
  numbers, the pitch floor) and every scroll rule - at every window and log height
  and every offset, what hangs below the band is exactly what can be scrolled, and
  the thumb stays inside the band.

## 0.13.0 - 2026-12-10 (one unreadable file stopped the whole quarantine)

- **Reported from the running app:** the *Quarantine Files* tab appeared to do
  nothing - the dry run finished and nothing was quarantined. The job had run: it
  selected **2,104 candidates from 13,621 rows**, and stopped on
  candidate **1,940** with
  `ffprobe could not run (ffprobe timed out after 180s) - nothing was quarantined.`
  Nothing had been staged, no CSV or JSON was written, and the plan tab stayed
  empty - which is why it looked like nothing had happened. The failure was
  deterministic: candidates are sorted by path, so every run stopped at the same
  file.
- **The file, not the tool.** The candidate was
  `\\bmanske-plex-pc\Plex-K\Overflow\Anime Series (unsorted)\...\My Hero Academia
  S08E01-Toshinori Yagi Rising-Origin 1080p.mkv` (1.4 GB). Its directory listing,
  size and timestamp answer instantly; a plain sequential read of the contents had
  not returned a single byte after 300 s, and ffprobe stayed silent for 60 s even
  when limited to the first 5 MB. Its own seek-based read sometimes answers - one
  probe took **170 s** to report `no video stream or zero duration (file
  corrupt?)`, just inside the limit - and sometimes never does, which is how the
  reported run died at 180 s. So the file
  is a real quarantine candidate, and it always was: what was wrong was that a
  probe going past the limit stopped the *run*, and that the plan, the CSV and the
  on-screen report were all thrown away with it.
- **Timeouts are now per file, not per run.** `classifyProbeFailure` answers
  `ProbeVerdict::Unverified` for a probe that ran out of time or whose output
  could not be read off the pipe; only a *tool* failure (`ffprobe not found on
  PATH`, `CreatePipe failed`, `ffprobe launch failed`) still aborts. The
  candidate is left exactly where it is, named in the log
  (`not verified in 20s, left alone: <path> (ffprobe timed out after 20s)`),
  counted in the stats and in the summary
  (`... 1 file(s) could not be read within 20s and were left alone.`), and the
  remaining candidates are planned normally. A tool-side failure now names the
  file it happened on as well.
- **A stuck pipe reader could hang the timeout itself**, found while verifying:
  after `TerminateProcess`, `std::thread::join()` waited forever, because a
  process blocked in a read the kernel will not release is not reaped, so the
  write end of the pipe stays open. The reader is now a Win32 thread that owns
  its handle and its buffer: on timeout its pending `ReadFile` is cancelled with
  `CancelSynchronousIo`, and if it still will not stop it is left to finish on
  its own - one parked thread per unreadable file instead of one parked job.
  A probe whose process exited but whose output never arrived reports
  `ffprobe produced no readable output (pipe read stalled)`, which is
  `Unverified` too.
- **A failed run is no longer described as a dry run.** The plan band checked
  whether a plan was staged, and an empty plan sent everyone to the same advice:
  *"Run it in dry run to see what it would do."* / *"Switch "Dry run" off and run
  it again."* - pointing at the button that had just failed. `PostedDone` carries
  whether the run finished, and after a failure the band reads
  *"The last run stopped with an error: it staged nothing."* with
  *"Last run failed: <message>"* underneath. Rows a job had already decided
  before failing are still listed, and the band says they came from a run that
  stopped with an error.
- **Verified in the app** with the timeout at 20 s: the same Quarantine dry run
  over the same 2,104 candidates finished in 23 s -
  `DRY RUN: 2103 file(s) would be quarantined, nothing was moved. 1 file(s)
  could not be read within 20s and were left alone.`, the CSV and JSON written,
  2,103 rows listed under the report band, the bar at
  `Done - 100.0% - 2104 of 2104 complete`, and the one UNC file still on the
  share and untouched.
- **The default is still 180 s, and that turns out to matter.** With the
  timeout back at 180 s the same probe *does* answer for that file: 170 s later,
  `no video stream or zero duration (file corrupt?)`. That is a file verdict, so
  the file is quarantined like any other corrupt one and the run plans all
  2,104 rows and finishes
  (`DRY RUN: 2104 file(s) would be quarantined, nothing was moved.`). The
  timeout is a safety net, not a way to make probes fast: a short one is what
  turns a slow-but-answerable file into an "unreadable" one, and the number is
  now in Settings where that trade-off can be seen.
- **Tests: 9,325 -> 9,333 checks, 0 failures** (Debug and Release).
  `test_quarantine.cpp` expects `Unverified` for `ffprobe timed out after Ns`
  and for a stalled pipe read, and still expects `ToolUnavailable` for the three
  launch failures; `test_config.cpp` checks the `probe_timeout_seconds` default,
  its 5..3600 clamp at both ends and its save/load round trip.

## 0.12.0 - 2026-12-09 (three things reported from the running app)

- **A dry run's plan stays on screen.** An Organize Movies dry run over a couple of
  thousand movie files reached `100.00%`, wrote its CSV and JSON, logged
  `DRY RUN: 1874 move(s) planned.` - and the Movies tab still read *"No planned changes
  for this job yet. Run it in dry run to see what it would do."*, with an empty grid
  under it. Two things were wrong. A dry run stages nothing in `plan_actions` (by
  design: the staged plan is what **Release Selected** and **Exclude Selected** act on,
  and a preview row must never be releasable), so the summary band had nothing to count
  - and then `onAppDone` reloaded the plan and `buildPlanTable` rebuilt the tab's table
  from that empty plan, **throwing away the report table the job had just produced**. A
  dry run's proposal was therefore visible only in a log file and two report files.
  - `showsRunReport` now tells the two tables apart: a plan tab with no staged rows
    keeps the run's own report, and `buildPlanTable` refuses to replace it. Clicking a
    header sorts that table too.
  - The band describes the run that happened instead of asking for one:
    *"Report from a dry run: this is what the job would have done, and nothing is
    staged to release."* / *"Last run: DRY RUN: 1874 move(s) planned. 1967 row(s)
    listed below. Switch "Dry run" off and run it again to put those changes here, one
    row at a time."* `PostedDone` carries the mode the job ran in, because the "Dry run"
    switch may have moved since.
  - Verified in the app: an Organize Movies dry run over 1,967 movie files left 1,967
    rows in the Movies grid (title / year / status / files, each `MOVE` or `DUPLICATE`
    with its path) under that band, with the bar reading
    `Done - 100.00% - 1874 of 1874 complete`; a Duplicates dry run left 480 rows
    (group / key / keep / keep_score / quarantine / quarantine_count / media_type);
    and the TV tab's 4,046 staged rows still show their counts, chips, destination bars
    and check boxes exactly as before.
- **A "Test TMDB" button beside "Test TVDB"** on the Settings tab. The old
  `TmdbClient::ok()` only says a key is *present*, which is not the same as the key
  working, so `TmdbClient::ping()` now makes the cheapest authenticated call the API
  has - the movie genre list, which the client caches anyway, so a passing test warms
  the run that follows - and the button reports what came back:
  `TMDB answered: 19 movie genre(s)`.
- **The Settings form is no longer buried under the log pane** ("with the log window
  holding more than 11 lines the settings controls and the text of the log window get
  mixed together"). The form is painted straight on the window, one row under the next,
  and the log panel paints over whatever falls below it: fifteen rows at the roomy 32 px
  pitch need 480 px, and even the default 130 px log pane already covered the last two
  rows. `settingsSplit()` (new `gui/SettingsLayout.h`) now splits that height in one
  place - the log gives way first, down to where the last row sits at a 28 px pitch
  (the edit boxes are 26 tall); only when that is not enough do the rows pack, and
  never tighter than 28 px. The height the user set is not overwritten: the Settings
  tab shows less of the log, the tabs that have room keep it. Dragging the divider up
  on Settings leaves every row visible; the Movies tab still gets its 236 px. The
  divider on that tab now answers to the room the form leaves, so the handle stops
  where the pane stops growing rather than setting a height only the other tabs show.
- **Tests: 3,702 -> 9,325 checks, 0 failures.** `tests/test_settings_layout.cpp` sweeps
  window heights from 560 to 1600 px against every log height the divider can be dragged
  to, and checks the invariant that failed - the last settings row stays above the log
  panel - plus the two floors (the log's 60 px, the rows' 28 px), that the room the form
  leaves is the same ceiling at any log height, and that a tall window keeps the roomy
  pitch.

## 0.11.0 - 2026-12-09 (the progress bar says how far along the job is)

Reported from the running app: the bar at the bottom almost never moved. It was driven
by a single percentage, and the jobs that take longest - scan, cleanup, TV, movies,
quarantine - reported "indeterminate", so the bar sat empty while the work ran.

- **Progress is counts, not a percentage.** `JobContext::report(done, total, label)`
  is what every job calls, and `JobProgress{frac, done, total, label}` is what travels
  to the UI; the fraction is derived from the counts in one place, so the number in the
  bar cannot disagree with the number in the log. The bar prints its counts centered
  inside itself, the percentage to **two decimals**, because on a 67,000 file scan a
  whole-number percent sits unchanged for a minute at a time and reads as a stall.
- **Every job reports.** scan and cleanup count the tree before crawling it
  (`countCrawlTargets`: enumeration only, no stat and no probe, and it answers Cancel
  as it goes) so a crawl has a real total; the crawl then ticks per file. cleanup's
  staging loop, duplicates' on-disk check and group ranking, TV's series lookups and
  per-season/per-file planning, movies' lookups and groups, the review queue,
  apply-decisions, the quarantine probe and staging loops, `jobApplyPlan` and the Plex
  comparison all report their counts.
- **A multi-phase job says which phase it is in.** TV organize counts 3,048 series
  lookups and then 2,950 files, so one phase's `N of N complete` falls back to the next
  phase's `0 of M`; the bar prints the phase name in front of the numbers when it is
  wide enough for both - `Looking up series on TVDB  -  10.20%  -  311 of 3048
  complete` - and drops the name, never the numbers, when it is not. Each phase now
  announces itself with `report(0, total, phase)` the moment it starts, which also
  fixed a bar that kept showing the previous phase's finished count while the next
  phase's slow setup ran.
- **A job with nothing to measure says so instead of showing an empty bar.** Before a
  count pass finishes there is no total, so the bar draws translucent advancing stripes
  with its label - `Starting cleanup_unnecessary`, then `Counting files under
  H:\Overflow\Video`. Translucent on purpose: an opaque band would look like a bar half
  full, the one claim there is no basis for.
- **A finished job closes the bar at 100%** with its counts rounded up to the full set;
  **a cancelled or failed job keeps the counts it stopped at**, because a bar that fills
  to 100% because the job was stopped is a lie. Two bugs of that kind were fixed on the
  way: closing at 100% whatever happened, and reading the outcome from a `PostedDone`
  **after it had been deleted** - which is what made a cancelled job show a full bar.
- **The CLI prints the same numbers**, one line per half percent, per phase:
  `0.45%  50 of 11068 complete  Checking files on disk` through `100.00%  481 of 481
  complete  Ranking duplicate groups`. Its throttle counted against the whole run, so a
  second phase that restarts at 0 printed nothing; the throttle now resets when the
  total changes.
- `ProgressBar` carries `frac`/`done`/`total`/`label` instead of one `pct`, clips what
  it draws to its own rectangle, and takes the font it prints with. The wording lives in
  `formatProgressText` / `formatProgressTextWithLabel` in core, next to the other text
  helpers, so it is testable without a window.
- **Verified in the running app**: stripes with `Counting files under H:\Overflow\Video`
  during the count pass, `Looking up series on TVDB  -  4.76%  -  145 of 3048 complete`
  a minute into an Organize TV dry run and `10.20%  -  311 of 3048` a minute later with
  the fill grown to match, `100.00%  -  13626 of 13626 complete` when cleanup finished,
  and `Stopped  -  10.24%  -  312 of 3048 complete` after Cancel - the fill left where
  the job stopped, not full.
- **Tests: 3,674 -> 3,702 checks, 0 failures.** `tests/test_progress.cpp` covers
  `formatProgressText` (two decimals, the counts, the fraction-only and label-only
  cases, a count that overshoots a total changed mid-job, nothing reported at all) and
  `formatProgressTextWithLabel` (the phase in front, and the short line when there is
  nothing to put in front of it or behind it), plus `JobContext::report` (the counts
  pass through, the fraction is derived and clamped, total 0 means no fraction, and a
  context with no callback survives every report).

## 0.10.1 - 2026-12-09 (the log keeps to its own half of the window)

A reported bug from the running app: clicking a column header six times filled the
log, and the oldest line was written **above the log panel** - across the divider and
over the bottom of the grid - while a blank line sat unused at the panel's bottom
edge.

- **`LogView::draw` drew one row too high.** It started from `y = rc.Y + rc.Height
  - lh` and drew each line at `y - lh`, so every line sat a row higher than the slot
  it was measured against: the newest line left an empty band under it, and it drew
  `rc.Height / lineHeight` rows - one more than the space that was actually left -
  so the oldest line climbed over the panel's top border and painted across the
  divider and the bottom of the grid. `y` is now the **bottom** of the row being
  drawn and starts at `rc.Y + rc.Height`: the newest line is flush with the lower
  edge, exactly `visibleLines()` rows fit under the top border, and a log with fewer
  lines than that leaves its blank space at the **top**, which is where a log is
  read from.
- **The wheel scroll could empty the bottom of the pane.** The clamp on
  `scrollBack` was `lines.size() - 1`, so scrolling back moved the text up until the
  last rows of the panel were blank. It is now `lines.size() - visibleLines()`: the
  bottom row on screen is always a line of text.
- **The wheel was reversed over the log.** Wheel-up *decremented* the scroll-back
  counter, which was already at zero - nothing happened - and wheel-down scrolled
  into the past. Up now looks back through older lines, matching the grid above it.
- `visibleLines()` and the row height (`kLineHeight`) moved into `LogView`, where the
  draw pass and the scroll clamp share them; they had each worked out the row count
  their own way, which is how they drifted apart.
- **Verified in the running app** (pixel checks on screenshots): with the panel 129
  px tall and a header clicked six times, seven lines now occupy the panel exactly -
  first row from its top border, last row flush at its lower edge, and nothing above
  the divider - and the same holds at the 60 px floor (three rows in 713..754 of a
  panel spanning 701..760), with the tall 555 px panel keeping its blank space at the
  top, and on the Settings tab, where the grid is hidden. Rolling up over the log
  brings the startup lines back, rolling past them stops without blanking the bottom,
  and rolling down returns to the newest line; the grid's own wheel is unchanged.
- **Tests: 1,206 -> 3,674 checks, 0 failures.** The pane's drawing cannot be tested,
  but the arithmetic behind it can, so the row window moved out of the draw loop and
  into `LogView::windowStart` / `windowEnd` / `rowBottom`, which `draw` uses and
  `tests/test_logview.cpp` checks: rows per pane height, which lines are on screen,
  where the newest one sits, how far the wheel may go, and a sweep across every pane
  height, line count and scroll position asserting that the rows never cross the
  panel's top border and always reach its bottom edge. `LogView::draw` also clips to
  the panel, so if that math is ever wrong again the text is cut off inside the pane
  instead of painted over the grid.

## 0.10.0 - 2026-12-09 (the window keeps its shape: totals stay put, layouts come back, the log resizes)

0.9 put the grid under the mouse. This release fixes what that left awkward: a
sorted Dashboard turned its own total into the first row, and every sort, width and
the 130 px log were forgotten the moment the window closed - on a 4,049-row plan
that meant re-sorting and re-widening the same columns at every start.

- **The Dashboard's TOTAL row never moves.** `pinnedTailRows(tab)` says how many
  rows at the bottom of a table are not entries but a sum - one on the Dashboard,
  none anywhere else - and `sortTableRows` sorts only the rows above that tail and
  puts the tail back on the end, so `planVisible_` follows it like everything else.
  Sorting `count` Z-A gives 54,810 / 9,909 / 1,577 / 1,283 / 5 / 4 with
  **TOTAL 67,588** still last; A-Z reverses the six and leaves TOTAL where it was.
  The rule belongs to the table, not the column, so no sort can lift the total.
- **Sort, column widths and log height are saved to `config.json`.** New window
  state beside the library settings: `log_height`, and `grid_views` - one entry per
  tab, keyed by the tab's lower-case name, holding `sort_column`, `sort_ascending`
  and a `column_widths` map. The window writes them as they change (a sort click, a
  width drag ending, a fit-to-content, a log drag ending) through the same
  read-modify-write the dry-run switch uses, and reads them back at startup. Junk in
  those keys - a string where a width should be, an entry that is not an object - is
  ignored rather than fatal, and deleting them returns the defaults.
- **Sorting remembers the column by name.** `tabSort_` used to hold a column index,
  which stops meaning anything once the tab is showing something else: the Inventory
  tab has 24 columns, a plan tab has four. It now holds the column's *title*, and
  `sortIndexFor` resolves it against the columns actually on screen, returning -1
  when there is none. A tab sorted before its plan was built still sorts correctly
  the moment the plan arrives, and a report whose columns changed is left in the
  order the job built instead of being sorted by an unrelated column.
- **The log pane is resizable.** The eight-pixel band between the grid and the log
  is a divider: drawn as a line with three marks in the middle so the handle is
  findable, lit in the accent colour under the mouse, cursor `IDC_SIZENS`. Drag it -
  down shrinks the log and the grid takes the difference - and double-click it to go
  back to 130 px. The height is clamped between 60 px and what this window can
  spare, so a height saved in a 1200 px window does not squeeze the grid away in a
  600 px one, and it is remembered like everything else.
- **Verified in the GUI** against the live library (67,588 files, 4,049 rows
  waiting, dry run on): the Dashboard sorted Z-A then A-Z by `count` with TOTAL
  pinned last both ways; the log divider dragged to the 60 px floor, back up to
  238 px, then double-clicked back to 130 px; `media_type` dragged 140 -> 260 px on
  the Dashboard and `file` 430 -> 548 px on the TV tab. After a restart the
  Dashboard came back with its 260 px column, its `count` Z-A caret and TOTAL last,
  the TV tab with its 548 px `file` column sorted A-Z, and the log at 130 px - and
  neither tab's widths had touched the other's.
- **Tests:** 1,189 -> **1,206 checks, 0 failures** - a window-state case round-trips
  `log_height` and two `grid_views` entries through the file, and feeds the reader
  hand-edited nonsense (`"log_height": "tall"`, a view that is a string, widths that
  are words) to check it falls back to the defaults instead of failing.

## 0.9.0 - 2026-12-09 (the grid takes instructions: sort a column, widen a column)

A plan tab can hold 4,046 rows, and until now they arrived in the order the
staging loop wrote them - finding the two rows that belong to one episode meant
copying a path into Explorer. The grid header is a control now.

- **Click a column header to sort by it, click it again to reverse the order.**
  Every grid in the app answers to its header: the plan tabs' **action / file /
  to / why** and the report tabs' columns. The sorted header is drawn in the
  accent colour with a caret - point up for A-Z, down for Z-A - so the order you
  are looking at is visible without reading the log line that announced it.
- **The order is the one a library has in your head.** A run of digits is
  compared as the number it spells, so `Season 2` sorts before `Season 10` and
  `S01E09` before `S01E10`; letters fold case and `\` folds to `/`, because most
  of the cells are paths. It lives in `src/core/common.cpp` as `naturalCompare`
  so it can be unit-tested, not as a GUI lambda.
- **Sort state belongs to the tab.** Sorting TV by `file` and switching to Movies
  leaves Movies alone, and a plan tab re-applies its order whenever the plan is
  reloaded - including after a job has just staged something new.
- **Drag the border between two headers to resize a column.** The border lights
  up in the accent colour under the mouse and the cursor becomes the resize
  arrow, so the grab target is findable. A column never shrinks below 44 px and
  never grows past the room the grid has: there is no horizontal scroll, so a
  wide `file` column eats `to` and `why` and then stops. **Double-click a border**
  and the column fits its content - measured over the first 400 rows, so a
  4,046-row plan does not pause. Widths are remembered per tab and column name.
- **On a plan tab the order is not cosmetic.** The check box withdraws the change
  behind a row, so `planVisible_` - the map from grid row to staged action - is
  permuted by the same sort, and a check box can never withdraw the wrong change.
- **Verified in the GUI** against the real plan (4,049 waiting rows, dry run on):
  `file` A-Z then Z-A (the caret flips, `Urusei Yatsura … E23` on top), the
  `file | to` border dragged far past the window and stopping at exactly the
  clamp (`file` 430 → 584 px, the `why` column landing flush with the right edge),
  double-click on `action | file` fitting that column to `RENAME_DIR`
  (120 → 86 px, everything else sliding left), and the Cleanup tab keeping its
  own widths and order while TV kept its own across a tab round trip.
- **The suite stopped flaking.** Four test files failed at random - 4, 7, 11
  failures in different runs, always in the tests that open a scratch database -
  and the cause was in the harness, not the code: every scratch folder was named
  with `nowReportStamp()`, which only resolves to the second, so two runs started
  in the same second shared a folder and the second run found the first one's
  `old.db` and leftover files in place. `scratchDir(tag)` in `tests/harness.h`
  now names them with a microsecond stamp and the process id, and the 19 places
  that built their own name use it. 16 back-to-back runs, Debug and Release: 0
  failures each time.
- **Tests:** 1,175 → **1,189 checks, 0 failures** - `naturalCompare` brings 14
  cases: digit runs, leading zeros that must not make a bigger number, the
  20-digit numbers that must not overflow, and case / separator folding.

## 0.8.0 - 2026-12-09 (a job plans, you review, then it applies)

Until now the only brake on a destructive job was `dry_run`: with it off,
`--cli tv --apply` or a click on **Organize TV** moved 4,046 files and 7.3 TB in
one go, and the plan report described the change afterwards. Reading a CSV of
what already happened is not review. From this release an apply run **stages**
its changes instead, and nothing touches the library until a change is released.

- **Staged plans.** A planning job in apply mode writes its report as before and
  then records one row per proposed change in a new `plan_actions` table:
  `script`, `action` (`MOVE` / `QUARANTINE` / `RENAME_DIR` / `DELETE_FILE`),
  `source_path`, `dest_dir`, `new_name`, `bytes`, `reason`, `status`
  (`pending` / `done` / `failed`) and `fields_json` - the `media_files` columns
  that change decided. DRY_RUN plans and stages nothing. Five jobs stage:
  cleanup, duplicates, tv, movies, quarantine.
- **The plan is the grid.** On the Cleanup, Duplicates, TV, Movies and Quarantine
  tabs the grid now lists the staged plan instead of the job's last report:
  **action / file / to / why**, one row per change. A **summary band** above it
  counts what is waiting ("4046 waiting, 7.3 TB"), puts a chip on each kind of
  change (`MOVE 4003 (7.3 TB)`, `RENAME_DIR 43`) and draws a bar of the waiting
  bytes per destination root - on the real library, 5.3 TB staying under
  `H:\Overflow\Video` (the season renames happen where the files are) and 2.0 TB
  coming into `H:\MO_Video\TV`.
- **Release one change, or all of them.** **Release Selected** on a plan tab
  applies the row under the cursor; **Apply All** on the Dashboard releases every
  waiting change, and `--cli apply-plan` does the same from the console. Releases
  run in plan order, so a season directory is renamed before the files inside it
  move - `rebasePaths` rewrites `file_path` *and* `drive_root` for every row under
  the new name, and the following moves read the rebased row. A released row is
  dropped from the plan and its result goes to `actions_log`; a failure stays
  listed with the reason in its `detail`.
- **Excluding a change is durable.** The check box on a plan row, **Exclude
  Selected**, or `--cli exclude` withdraws it: the row is struck through, hidden
  until **Show excluded** is on, and stored in `plan_exclusions` keyed by
  `(action, source_path)` - with no script in the key, so withdrawing one change
  drops it from *every* job's plan immediately and no later run proposes it
  again. `--cli restore` (or clearing the check box) puts it back. A re-run of
  cleanup on the scratch library staged 5 changes and reported "2 proposed
  change(s) were skipped because you excluded them".
- **Three refusals, enforced in the core.** A dry run refuses every release, one
  row or the whole plan. A staged `DELETE_FILE` is never released from a plan -
  deletions still need the Apply Decisions tab's confirmation. And the columns a
  release writes back are checked against an allow-list, so a stored plan cannot
  write arbitrary inventory fields.
- **`review_planned_changes`** (Settings → Advanced **Review plan before
  applying**, default on) is the escape hatch: switched off, a job releases the
  plan it just staged - the behaviour before 0.8 - with one call at the end of
  each job, so there is still only one path from a plan to the file system.
  `--cli --no-review` for a single run. `--cli plan --clear` throws a waiting plan
  away, keeping your exclusions.
- **Measuring it on the real library** (67,588 rows): `--cli cleanup --apply`
  staged 3 junk quarantines; `--cli tv --apply` took 6.3 min and staged 4,046
  actions - 4,003 moves and 43 season-directory renames - with nothing changed on
  disk, and the TV tab showed the whole plan with its destination bar. The
  scratch-workspace walk (`MEDIAORGANIZER_HOME` pointing at a temp home) ran
  scan → `cleanup --apply` → `plan` → `exclude` → `cleanup --apply` →
  `apply-plan --script=cleanup` → `plan` → `restore`, and the files moved only at
  the `apply-plan` step.
- **Bug fix along the way:** a `config.json` saved with a UTF-8 byte-order mark
  (Notepad, `Set-Content -Encoding UTF8`) parsed as garbage, which meant an empty
  config - no drives, no paths - with no explanation. The mark is skipped now, and
  when a config still cannot be parsed the GUI logs it and the CLI prints a
  warning instead of quietly running on defaults.
- **Tests:** 1,035 → **1,175 checks, 0 failures**. New `tests/test_plan.cpp`
  covers staging and suppression, one job's plan surviving another's, releasing a
  move / quarantine / rename-then-move, the refusals, `done` carry-over and
  failed rows, a withdrawal clearing every plan, `clearPlanActions`, and the
  review switch; the quarantine job's end-to-end cases now stage and then release.

## 0.7.0 - 2026-12-09 (the program's own files move to the user profile)

Every release so far kept `config.json`, `config_local.json` and the `data\`
folder - the inventory database, job logs, reports, the review queue and the
decisions file - beside the executable. That makes the library a property of
whichever folder the exe happened to be built into. Rebuilding into
`build\Release`, copying the exe to another machine, or simply losing `build\`
means an inventory that looks empty, and the 67,588-row inventory in
`build\Debug\data` was one `cmake --build` mishap from being invisible.

- **The home folder is now `%APPDATA%\MediaOrganizer`** (`C:\Users\brad\AppData\Roaming\
  MediaOrganizer` here): `%APPDATA%` from the shell folder API, not the `APPDATA`
  variable, so it stays right when the profile path is unusual. The config file,
  the secrets file and `data\` all live there, and both the GUI and `--cli` use the
  same home.
- **`MEDIAORGANIZER_HOME`** overrides it outright. That is how a scratch workspace
  runs against its own config, database, logs and reports instead of the real ones -
  every experiment in these release notes now runs that way.
- **First run copies the old layout in.** When the home folder does not exist yet
  and the folder the exe runs from has a `config.json`, that folder's
  `config.json`, `config_local.json` and the whole `data\` tree are copied across
  and the log says what happened. The originals are left alone. Two guards: the
  copy only happens when the home folder was *just created*, so a `config.json`
  deleted on purpose is not silently refilled, and `copyUserFiles` returns 0 when
  there is no config to bring over.
- **`data_dir`** (Settings field **Data folder (database, logs)**, config key
  `data_dir`) moves the working files on their own while the config file stays in
  the home - a database on a different disk, or a folder that is backed up. The
  field shows the resolved path; saving the default back stores an empty value so
  the folder keeps following the home instead of being pinned to one absolute path.
  Every derived path is joined without doubling a separator, and a volume root
  written as `C:\` keeps its separator. The database and job logs are opened at
  startup, so a change there takes effect at the next start; the log says so,
  including that nothing is copied for you. A `...` button beside the field opens
  the shell folder-tree picker (the same control the drive-list editor uses), so
  pointing at a folder on another disk does not mean typing it.
- **`--cli paths`** prints the whole map - home, config, secrets, data, database,
  logs, reports, review queue, decisions - with the row count of the database it
  opens, which is the shortest way to prove which inventory a job will use.
  `mo_probe_network.exe` now reads the same home instead of the exe's folder.
- The status line gained `Data: <folder>`, the **Open Data Folder** button opens
  the folder the running program writes to, and the log records where the config
  and database were found.

Measured:

| check | result |
|---|---|
| fresh scratch home, one MKV scanned | `data\media_inventory.db` and the job log appear under the home, `paths` reports `rows 1` |
| `data_dir` set to another folder | config stayed in the home; database, `logs\` moved; `paths` reports the new location |
| `data_dir` with a trailing separator / blank | separator ignored; blank means `<home>\data` |
| first-run copy (copied exe, one-row database, tiny tree) | 5 files copied into the new home, database readable with its row, exe folder untouched; second run copied nothing; an existing home with no `config.json` was not refilled |
| Settings > Data folder, both branches | default path saved as `""`, non-default path saved verbatim (driven through the real window) |
| live library, `--cli paths` from `build\Debug` | home created, 97 files (config, secrets, database, review queues, 49 logs, 42 reports) copied, and the two databases agree exactly: 67,588 rows each, `integrity_check ok`, same content digest `8d705a3e6a658699`, and `paths` reads it back with `rows 67588` |

Tests: 1004 → **1035 checks, 0 failures**. `test_config.cpp` gained
`home folder, data_dir, and moving the files`: `copyUserFiles` between two temp
folders (copies the config, the secrets, the database and nested log folders,
leaves the source alone, returns 0 with nothing to copy), every derived anchor
re-rooted onto a second home, the `data_dir` round trip with a trailing
separator, blank and separator-only values falling back to `<home>\data`,
`MEDIAORGANIZER_HOME` winning over the default, and the default containing
`MediaOrganizer`. `prepareHome`'s copy is exercised by running the program rather
than in a unit test, because it reads the folder the test binary runs from - which
here is a real 67,588-row inventory.

## 0.6.0 - 2026-12-09 (one name per library)

The 0.5.2 note about shares ended with advice that does not survive a real LAN:
"be consistent about the form - pick one". On this network that is not possible.
There are more drives than drive letters (and `K:` here is a local disk, not the
`Plex-K` share it is named after), and addresses are handed out by DHCP, so an IP
in a config is a name with an expiry date. The inventory keys a row by an exact
string match on its path (`db.getFiles("file_path = ?", …)`), so *any* difference
in spelling means a second row - and then the duplicates job moves a file onto
itself.

Measured first, on a 6-file folder on the Plex machine listed as two source roots:

| roots pointing at one folder | 0.5.2 | 0.6.0 |
|---|---|---|
| inventory rows | 12 | 6 |
| `duplicates` plan | quarantine 6 files | nothing to do |
| the spellings tried | `\\192.168.1.3\Plex-K\…`, `\\BMANSKE-PLEX-PC\PLEX-K\…` | one crawl, one row set |

What the LAN actually offers, also measured: `bmanske-plex-pc`, `BMANSKE-PLEX-PC`,
`bmanske-plex-pc.lan` and `192.168.1.3` all resolve to one address, and
`192.168.1.3` resolves back to `BMANSKE-PLEX-PC.lan`. Four spellings of one share
returned identical listings, sizes and mtimes. So the durable name is
`\\<machine name>\<share>\<folder>` - and the share names in this library
(`Plex-K`, `Plex-J`, `Daisy-G`, `Donald-F`) already say which drive of that
machine they are, which is what a drive letter was supposed to say.

New module `core/PathIdentity.{h,cpp}`, run once by the CLI and the GUI after the
config and database are open and before any job looks at a path:

- **Roots are canonicalized.** The machine name is lower-cased (DNS is
  case-insensitive), a DNS suffix handed out by the LAN is dropped (the suffixes
  come from this machine's own adapters, via `GetAdaptersAddresses`), a numeric
  host is replaced by the name it resolves to (`getnameinfo`, one lookup per
  address per run), and the `\\?\` / `\\?\UNC\` prefix from `apiPath()` is removed
  because it is a calling convention, not part of a name. Share and folder case is
  **kept**: SMB and NTFS are case-insensitive but case-preserving, and people read
  these paths in the plan tables. A local volume (`C:\…`) is only tidied - a letter
  means something on exactly one machine, and each machine keeps its own database.
- **A remote root written as a mapped letter is expanded** to the share it points
  at (`GetDriveType` + `WNetGetConnection`), so a library is stored under the
  server's name, not under a letter one machine happens to have. On this machine
  `Z:\` → `\\dale\Work`, `V:\` → `\\goofy\games`, `W:\` → `\\chip\Work`,
  `Y:\` → `\\goofy\work`. The API wants the device as `Z:`, not `Z:\`: passing the
  trailing backslash returns nothing, which is what the first version did until a
  test caught it.
- **Roots that name one folder are crawled once**, with a warning naming the
  duplicate, and a folder listed as both a source and a Plex drive is read as
  curated - the same way provenance is sticky everywhere else.
- **Stored rows are re-keyed in place.** Each row is rewritten to the spelling the
  scan would use now: the part under a configured root is replaced by that root,
  because everything below it came from a directory listing and already carries the
  server's own spelling. A row under no configured root keeps its own root rather
  than having one guessed from its parent folder. Where one file turns out to be
  spelled two ways, the row holding more state survives (moved/planned first, then
  a parse, then a hash), the other is deleted, and both paths are logged.
- **A switch**: **Canonical share paths** in Settings > Advanced
  (`normalize_paths`, default on). Off, every path is used exactly as written, and
  the hazard table above reads 12 rows again.

Migration checked against real data, on copies only:

- the 67,588-row live inventory, copied, roots all local letters: **0 rows
  re-written, 0 removed**, and a digest over path, root, hash, codec, track lists
  and status is identical before and after (`e8cc57aa453ab64d`). The pass costs
  nothing when nothing needs fixing.
- the 4,009-row share library scanned in 0.5.2 under `\\192.168.1.3\Plex-K\Overflow`:
  **4,009 rows re-written** to `\\bmanske-plex-pc\Plex-K\Overflow`, 0 removed, no
  re-probe - the scan that follows logged `0 processed, 342 re-parsed, 3667
  skipped (unchanged)` in seconds, and the digest shows hashes, codecs and track
  lists untouched.

## 0.5.2 - 2026-12-09 (a library on another computer, and the 260th character)


Checking that a source drive can be a share on another machine turned up the
off-by-one that 0.5.1 had left behind. Scanning `\\192.168.1.3\Plex-K\Overflow`
(4,011 files, 4,009 of them video) into a scratch inventory logged four warnings:

```
[WARNING] [SCAN] Cannot stat \\192.168.1.3\Plex-K\Overflow\Split File Encodes\
The New Woody Woodpecker Show (1999) S01 1080p PCOCK.WEB-DL.AAC2.0.H.264-iVy\
The.New.Woody.Woodpecker.Show.S01E01-E03.Wiener.Wars.&.Electric.Chilly...mkv
```

Every one of those paths is **exactly 260 characters**, while a 315-character file
on the same share was inventoried without any trouble. So the 0.5.1 prefixing worked
- except at one particular length. `toLongPath()` added the prefix to paths *longer
than* 260, which is one character late: `MAX_PATH` is 260 **including the terminating
NUL**, so 259 characters is the longest path the unprefixed API accepts, and 260 is
already refused.

Measured rather than argued, with this program's own exe: three real tiny MKVs in
the same folder, file names sized so the full paths land on 259, 260 and 261.

| path length | before | after |
|---|---|---|
| 259 | inventoried | inventoried |
| 260 | `Cannot stat`, left out | inventoried |
| 261 | inventoried (prefixed) | inventoried (prefixed) |

- The trigger is now `min(max_path_length, 259)`, in one place: `toLongPath()`, which
  `apiPath()` and every file helper go through.
- Why nobody hit this locally: the reference library contains no path of exactly 260
  characters (4 at 259, 2 at 261, longest 395). A share full of long `.WEB-DL.`
  release names runs right into that length. It also stays invisible from scripts -
  `python.exe` declares `longPathAware`, so the limit is lifted for it, and ffprobe
  does its own long-path handling. Only a process like this one meets the wall.
- A share was also verified end to end, which had never been measured: see
  `docs/engineEvaluation.md`. 4,009 files on `\\192.168.1.3\Plex-K\Overflow`, 5.5 TB,
  every row carrying sizes and mtimes identical to a direct read of the share, a
  probe and a quick hash; 0.19 s per file, so the network costs about a third again
  what a local disk costs.
- Unreachable roots behave: a dead IP, an unknown host name and a valid host with a
  missing share each log one `[SCAN] Path not found, skipping:` warning and the job
  finishes normally. The timeouts cost seconds per root, not a hang.
- For a share past the limit the prefix must be `\\?\UNC\host\share\...`; the plain
  `\\?\` form is rejected (error 123). Tests assert both, and `\\?\UNC\` was
  confirmed against a file on that share.
- **Tests: 890 -> 918 checks, 0 failures.** `test_path.cpp` gained the exact boundary
  (258/259/260, drive and UNC form); `test_fileops.cpp` gained the same boundary at
  the filesystem level - files created, stat'ed, hashed and deleted at 259, 260 and
  261 characters, which is the shape of the four files this release recovers.

## 0.5.1 - 2026-12-09 (files deeper than 260 characters are no longer invisible)

The live scan of the Plex library surfaced a defect that had been hiding in the
warning log. 123 files on `H:\Overflow\Video` were reported as

```
[WARNING] [SCAN] Cannot stat H:\Overflow\Video\Anime Series (complete)\Bogus Skill
＜＜Fruitmaster＞＞ ~About that time I became able to eat unlimited numbers of Skill
Fruits (that kill you)~ (2025) S01 E12\...mkv
```

and left out of the inventory. They are not broken: the longest is 395 characters,
it reads fine from Python, and `ffprobe` probes it successfully, prefix or no
prefix.
What failed was the engine's own measuring step. `fileSizeOf` / `fileMtimeOf`
handed the raw path to `std::filesystem`, and MSVC's `<filesystem>` refuses any
path over 260 characters unless it carries the `\\?\` prefix - so the scan
enumerated the file, failed to stat it, warned, and moved on. Nothing else in the
program was affected that way, because the paths the *organizer* builds already
went through `toLongPath()`: `specs/overview.md` NFR2 ("long paths beyond the
platform limit must still be operable") held for moving and renaming, and silently
did not hold for reading a library.

- A shared helper, `apiPath()`, applies the API's own 260-character rule rather
  than the configured `max_path_length` - that setting is a policy about what the
  organizer may *create*, not about what it may read. `pathExists`,
  `isDirectory`, `createDirectories`, `deleteFile`, `fileSizeOf` and
  `fileMtimeOf` all go through it now, so the fix is in one place instead of at
  each call site.
- The same rule for `quickHash`: MSVC's stream open fails on the unprefixed path
  too, so an inventory row for a deep file would have existed with no hash and
  the duplicates job could never have grouped it.
- `removeEmptyDirs` canonicalizes and removes through the same helper. Before, a
  deep directory could not be opened to check whether it was empty, so it was
  left behind after its files moved; and because the canonical form of a long
  path could not be computed, the protected-directory comparison was comparing a
  value that had failed to resolve.
- Probing needed no change: ffprobe takes the path as an argument and does its
  own long-path handling.
- **Measured**: `test_fileops.cpp` gained a `long paths` suite - folders built out
  past 260 characters, then created/stat'ed/hashed/deleted through the helpers
  (875 -> **886 checks, 0 failures**). A re-scan of the live inventory, 1 minute
  because everything else was unchanged, logged `123 processed, 1283 re-parsed,
  66159 skipped (unchanged), 67588 total` with **zero** "Cannot stat" warnings.
  All 123 rows (up to 395 characters, 9,601 unorganized rows in total) came in as
  `PARSED` with a probe and a quick hash, so the duplicates job can group them too.
- One limit stays, and it is now documented rather than implied: a *directory*
  deeper than 260 characters is still not descended into by the walk, because
  `recursive_directory_iterator` opens each directory by path. In this library no
  folder reaches that depth - the deepest is 144 characters, and its children at
  395 are files, which are now handled.

While this was being measured, the live library also produced the first real
numbers for the 0.5.0 Plex comparison; they are in `docs/engineEvaluation.md`.

## 0.5.0 - 2026-12-07 (a Plex library as a second source, and which copy is better)

The library on disk is two libraries: the folders a Plex server serves are
already curated - named, encoded, watched - and the rest is the inbox. Until now
the toolkit treated every drive it crawls as the same pile, so the duplicates job
was just as willing to quarantine a curated file as a bad rip, and there was no
way to ask the question that actually matters about the inbox: *for a title I
already have in Plex, which copy is the better one?*

- **Plex drives** is a second source on Settings, above *Source drives*, with the
  same multi-drive editor and its own pencil button. `scan` crawls both lists and
  stamps each row `media_files.source_kind` = `plex` or `source`. That column is
  the only place provenance lives, and every other job filters on it
  (`plexRowFilter`), so the curated library is skipped by duplicates/TV/movies/
  quarantine unless *Jobs may move Plex rows* is switched on. Provenance is
  sticky toward `plex`.
- **The probe records what a comparison needs.** Each scan now stores video
  profile and level (`High`/4.1), the HDR tag, pixel format, and one line per
  audio and subtitle track (`tag|language|default|title`). Seven new columns,
  added by a `PRAGMA table_info` diff at open - the schema has no version counter,
  so an old database simply gains the missing columns and stamps its existing rows
  `source`. Rows written before the change have no detail to score, so a scan
  re-probes them once (`plex_backfill_probe`) and the comparison can also re-probe
  on demand (`plex_compare_probe`).
- **A ninth job: `plex` (report-only).** `--cli plex` or the Plex tab pairs each
  uncurated row with the curated copy of the same title - the duplicates job's
  keying, so the two reports agree about what "the same title" means - scores both
  copies and writes `plex_compare_comparison_*.{csv,json}`. It never moves
  anything, in either mode, and there is no apply path.
- **The preferences are switches**, because a rule that reads wrong on one
  library has to be switchable: *Prefer H.264 High 4.1*, *Prefer target size*
  (+ `plex_movie_height` 1080 / `plex_tv_height` 720), *Prefer English audio*,
  *Prefer English subtitle set*, *Look up anime on TMDB*, plus the three that
  decide what the scan records and what the other jobs may touch.
- Two of them encode a decision rather than a weight. "Prefer H.264 High 4.1" is
  an override: when one copy is that encode and the other is not H.264 at all, the
  pair is decided there, because otherwise a bigger HEVC file with more subtitles
  would win the trade-off. And a copy with no subtitle tracks is not penalized when
  its default audio is already a preferred language - 272 of the 278 pairs in the
  first measured run were store-bought m4v in exactly that shape, and the first
  draft of the rules preferred a rip over all of them.
- **Anime is decided by the file, not by TMDB.** CJK audio, a CJK title, or an
  `Anime` folder segment makes a title anime; TMDB's *Animation* genre is cached in
  `tmdb_genre_cache` and only marks a title as animation, which does not demand the
  signs/songs subtitle track. CJK audio counts only when it is the audio you
  actually hear - the dubbed `Song of the South` here carries a Japanese track
  among eight, and that is a dub, not anime.
- **Colour is never scored.** An HDR tag or pixel format that differs is reported
  as `check by eye: ...`, because "HDR converted to standard colour space by a bad
  video conversion" is something only a viewer can confirm.
- **Measured on the real library.** The Plex drives here (`F:\Video\Movies`,
  `TV`, `Cartoon Shorts`) hold 30,692 files: the scan took 94 minutes (~0.2 s per
  file, ffprobe-bound) and 29,928 of those rows are usable for comparison.
  Against the 9,478 uncurated rows: **414 titles exist on both sides** - 249 where
  the curated copy is better, 138 where the uncurated copy is, 27 ties, 0 byte
  identical; 89 pairs were decided by the H.264 High 4.1 rule and all 89 are
  cross-codec pairs where the curated copy won. Of the 91 pairs where the uncurated
  copy is HEVC and the curated one H.264, 87 keep the curated copy; the 4 that do
  not are curated copies that are not High@4.1 (`h264 Main 4.0 720p`) and well below
  the target height, which is the rule working as stated. 14 pairs carry a colour
  note; 25 titles were marked animation by TMDB and 5 were anime by their own
  streams. The second comparison run took 22 seconds (414 sides re-probed, no TMDB
  lookups left to do).
  Before the two rule changes above, the same run said 62 / 197 / 19 - the rules
  were preferring rips over the store-bought m4v this library is curated with.
- **GUI**: the Plex tab (*Compare with Plex*), the Plex drives field, and an
  Advanced block that now uses up to three captioned columns - *Matching &
  general*, *Quarantine rules*, *Plex library* - with the group captions and the
  numeric fields placed per column, so nothing is clipped at any window width.
  The default window is 1400x820.
- **Tests**: `test_ffprobe.cpp` (deep probe parsing, the track-list encoding, the
  column migration) and `test_plex.cpp` (the copy preferences: codec override,
  height targets, audio/subtitle/default-track rules, the anime set, `localTitleKind`,
  pairing, the genre cache, the pair verdict) take the suite from 698 to **875 checks, 0 failures**.

## 0.4.3 - 2026-12-07 (TV job: its own failures can be retried)

Working the backlog, item 4 (loose season folders) shipped as 0.4.2 and item 14
(alias/translation-tolerant matching) turned out not to exist as a fix. Probing
TheTVDB before writing code - 200+ read-only searches over the 1,977 distinct
titles this library cannot resolve - showed why:

| probe | result |
|---|---|
| `/search/series?name=` (the endpoint the backlog assumed) | HTTP 400 on every query: gone from v4 |
| the endpoint the client uses, on failing names | nothing returned for 98 of 100 |
| size of the answer for a cleaned name | 1 result in 37 of 40 cases - nothing past the 5 candidates read |
| sampled `(title, year)` failures with an exact-name candidate | 10 of 150; 140 have no such candidate |
| failures caused only by the year rule | 0 of 150 |

Cleaning the name first does make TVDB answer (28 of 60), but the top hit is
then often the wrong show - `Saekano` returns `マイ・セカンド・アオハル`,
`Fairy Tail` returns the 2024 sequel - so loosening the matcher would rename
files into the wrong series. What is actually broken is smaller and real: the tv
job takes `PARSED`/`PLANNED` rows plus review rows it can fix, and its own two
metadata failures are not among them, so those rows are never looked at again
however the parser improves.

- **One switch**: `advanced.tv_retry_unmatched`, off by default, as the
  Settings > Advanced checkbox *Retry unmatched TV rows*. On, the tv job also
  takes rows parked as `No metadata match` / `Ambiguous metadata match`;
  `No TVDB API key` rows were always retried and still are.
- **Measured on the reference library** (dry run, a scratch copy of the real
  inventory): the run goes from considering 4,100 TV rows to **7,082** - the
  2,982 parked rows come back into play - and the plan grows from 3,102 moves to
  **4,110** (+1,008): rows the parser has since learned to read are resolved
  this time, and whole season groups that were incomplete become complete.
  Resolved series go from 255 to 640 (the baseline run reports no lookup
  failures at all - every name it queries is one it has already given up on,
  parked out of its own selection). The review queue does not shrink - it is
  re-labelled: `No metadata match` falls 2,541 → 1,731 while `Ambiguous
  metadata match` rises 441 → 1,251, i.e. 810 rows now reach TVDB and get
  candidates that still fail the strict match, which is a different and more
  actionable thing to look at than "TVDB knows nothing". A retry pass costs
  time: 15 minutes instead of 3, because it re-issues roughly 2,000 searches.
  Off is still the default - turn it on after a parser change, not on every run.
- **Backlog**: item 7 is now closed for `tv` (still open for `movies`), and
  item 14 is closed as unfixable through the metadata API, with the probe
  numbers recorded in `docs/engineEvaluation.md`.
- **Tests**: 690 → **698 checks, 0 failures** - `tvRowSelection` checked against
  a temp database of eight rows (3 selected with the switch off, 5 with it on,
  and a `Low-confidence parse` row never), plus the new key's load/save
  round trip.

## 0.4.2 - 2026-12-07 (TV job: recognize season folders you did not create)

The language-rule review surfaced the oldest open defect in the backlog (item 4):
the TV job only recognizes a season directory in the exact shape it writes
itself, `Show (2001) S02 E24`. Anything else - a folder with an empty year, a
trailing `(complete)`, the season spelled out, encode markers after it - is not
recognized, so the job rebuilds the season under `tv_destination_root` and
leaves the original folder where it was, with the files pulled out of it.

- **`parseSeasonDirNameLoose`** (`src/core/NameParse.cpp`) fills the same
  `SeasonDirName` fields as the strict parser and additionally accepts: a
  missing or empty year (`Dragon Ball Z Kai () S01 E`), a missing episode count,
  a trailing note (`The Dangers in My Heart (2023) S01 E12 (complete)`), a
  spelled-out season with encode noise (`Bewitched Season 2 1080p h265`), a year
  after the season (`Futurama S04 E24 (1999)`), and a bare `Season 2` - returned
  with an empty `show`, which the caller matches on the season number alone.
  Brackets inside a name survive (`The Office (US) (2005) S03 E01`).
- **One switch**: `advanced.loose_season_dirs`, on by default, as the Settings >
  Advanced checkbox *Loose season folder names* in the *Matching & general*
  column. Off, the strict shape from 0.4.1 is used unchanged.
- **Measured on the reference library**: of the 236 directories holding TV rows,
  46 match strictly and 218 loosely (875 rows vs 3,844). A dry run over the same
  inventory plans the same **3,102 file moves** either way - the switch does not
  decide what is organized, only where it lands: 47 seasons verified in place
  (was 24), 35 directories renamed in place (was 2), 1,790 files moved inside
  the tree they are in (was 521), 1,312 pulled out to the destination root
  (was 2,581). No apply run was performed; nothing was moved.
- **Checked while measuring**: the 127 language-rule rows with no year in their
  name (v0.4.1's open loose end) are 7 titles in 2 folders, all foreign dubs of
  animation - `Dragon Ball Z Kai` (French, 89 rows), `Sousou no Frieren`,
  `Sentenced to Be a Hero`, `Saga of Tanya the Evil` (Portuguese). None is
  dialogue-free, so `language_no_dialogue_titles` stays empty on this library;
  102 of the 127 would date correctly from another row with the same title,
  which is a scan improvement, not a language-rule one.
- **Tests**: 613 → **690 checks, 0 failures** (`t_season_dir_names`: strict/loose
  agreement, the ten loose-only folder shapes, both forms rejecting `Video`,
  `TV`, `Season 1999` and a bare `2`; `loose_season_dirs` load/save coverage).

## 0.4.1 - 2026-12-07 (language rule: films with nothing to say)

Asked whether "primary audio language" should mean the *default* track, the
answer was no: if a file has an English track anywhere, or English subtitles, it
is watchable - keep it. That leaves the opposite hole, which the first release of
the rule would have walked straight into: a film with **no spoken language at
all**. Silent-era releases and titles like *The Red Turtle* (2016) are not in a
language you do not watch; their audio carries nothing to understand, and it is
usually tagged `und` or nothing - precisely the rows `language_flag_unknown_audio`
would sweep in.

- **The no-dialogue exception** (`noDialogueException`, `titleMatchesAny`): a row
  is usable when any one of three signals says there is nothing to say -
  * its audio is tagged `zxx` (ISO 639-2 "no linguistic content", as written by
   the muxer);
  * its year (or the official year from a lookup) is known and below
    `language_silent_year_before`, default 1931, 0 turns the test off;
  * its title is on `language_no_dialogue_titles`, matched case-insensitively
    against the parsed title, the official title and the file name, with
    `.`/`_`/`-` folded to spaces (`red turtle` catches
    `The.Red.Turtle.2016.1080p.mkv`) and `*` as a wildcard.
- **Three more switches** (`language_exempt_no_dialogue` on, `language_silent_year_before`
  1931, `language_no_dialogue_titles` empty) as Settings > Advanced controls: a
  checkbox, a number under the quarantine column, and a `;`-separated field in
  the form. The list starts empty because only the owner of a library knows which
  titles have no dialogue.
- **Measured on the same 9,478 rows**: 10 rows carry a `zxx` audio tag, 0 of the
  1,217 language rows is dated before 1931 (1 before 1960), and 127 of them have
  no year at all - so the automatic signals rescue 9 rows in the strictest
  setting (1,454 → 1,445) and the title list is what covers the undated ones.
  The default dry run is unchanged at **1,307 candidates**, nothing moved, no
  `quarantine_dir` created: the exception is there to prevent a wrong move, not
  to plan more.
- **Tests**: 569 → **613 checks, 0 failures**. Silent-era boundary (the cutoff is
  exclusive), `officialYear` fallback, `zxx` beating the unknown-audio switch,
  title matching over all three fields with dot/dash/wildcard forms, the
  exemption switch itself, and the round-trip/clamping of the three new keys.
  The test binary now also sends CRT assertions to stderr instead of a modal
  dialog, so a crashed suite reports instead of hanging.

## 0.4.0 - 2026-12-07 (quarantine: the audio language rule)

0.3.0 answers "is this file broken or unfileable". The next question is about
content: audio in a language this library is not kept for, with no subtitle to
fall back on. Measured in the 9,478-row inventory before writing code: 2,617
rows carry no English audio track at all, 1,463 of those have no English
subtitle track either, and 3,367 rows carry English audio *next to* another
language (dubbed anime) - so the wording "primary audio language" decides
whether the rule touches 1,463 files or 4,830.

- **"Any track counts" is the rule** (`src/core/Quarantine.cpp`:
  `classifyLanguages`, category `Wrong audio language`, reason folder `Wrong
  language`, switch `quarantine_wrong_audio_language`, **default off** - the
  only quarantine rule that is a taste judgement rather than a fact about the
  file). A row is selected only when the inventory positively knows its audio
  languages, none of them is in `preferred_languages`, and no subtitle track is
  either. Sampling 40 dual-language files showed ffprobe marks the *default*
  disposition Japanese in 16 and the first stream Japanese in all 40, and the
  inventory does not store dispositions at all - a default-track reading would
  need a schema change plus a re-scan, and would flag 48% of the library.
- **Four sub-switches for the judgement calls**, all user-visible:
  `language_accept_preferred_subs` (on: a preferred-language subtitle track
  rescues the file), `language_flag_unknown_audio` (off: audio streams tagged
  `und`/nothing are not evidence), `language_unknown_subs_are_missing` (on:
  untagged subtitles count as no subtitles), `language_match_alias_tags` (on:
  `fre`/`fra`, `ger`/`deu`, `chi`/`zho`, `en`/`eng` are one tag).
- **Tag handling** (`normalizeLanguage` / `parseLanguageList` /
  `isUnknownLanguage`): ISO 639-1 expanded, ISO 639-2/B folded into 639-2/T,
  `eng-GB` cut to `eng`, both sides of the comparison normalized - 2,583 of
  9,478 rows use at least one legacy spelling, so folding is not cosmetic.
- **`Unknown` is a first-class verdict**: a row with no probe data, or with
  audio that only says `und`, is never moved by this rule; the probe-data case
  belongs to the unusable rule.
- **No probing needed**: the decision reads the `audio_langs` / `sub_langs`
  columns the scan already wrote, so a whole-library pass is one query and the
  job's runtime is unchanged.
- **Guard rails unchanged**: the 25% share cap and the dry-run default are what
  keep a content judgement safe - the rule's strict settings reach 24.6% of the
  library, where an apply run is refused before anything moves.
- **Interfaces**: five more checkboxes under Settings > Advanced, in the
  *Quarantine rules* column under their own *Audio language rule* caption; the
  two columns were re-balanced (*Matching & general* / *Quarantine rules*) and
  verified unclipped at the 1000x740 minimum.
- **Measured on the real library (dry run, rule on, sub-switches default)**:
  1,307 candidates from 9,478 rows - 1,217 language rows (823 GB) plus the 90
  from 0.3.0 - 13.8% of the inventory, inside the cap, nothing moved, no
  `quarantine_dir` created. Re-deriving the selection from the inventory found
  0 wrongly selected rows, and the rescues are measurable: 1,140 rows kept for
  their English subtitles, 893 for their English dub. Strict variants: subtitles
  ignored 2,331 (24.6%), untagged subtitles left alone 486 (5.1%), untagged
  audio also flagged 1,454 (15.3%).
- **Tests**: 474 → **569 checks, 0 failures**. Language tag normalization, the
  classifier per row and per switch, precedence (name problem beats language),
  a trimmed `quarantine_reasons` falling back to `Unresolved`, a 4th end-to-end
  scratch-tree run (planned in dry run with category/reason/destination checked,
  moved to `TV\Wrong language` in apply mode while dubbed and subtitled rows
  stay put), and config round-trip of the five new keys.

## 0.3.0 - 2026-12-06 (quarantine job: unusable and ambiguous files)

The library had two kinds of row that no job could deal with. Measured on the
9,478-row inventory: 6 rows carry `quarantine_reason` `File Corrupt` (5
multi-GB files that reproducibly fail ffprobe - `EBML header parsing failed`
or `Invalid data found when processing input` - plus one 4.3 MB truncated
MKV); they are never reviewed, never organized and never moved. And 84 of the
3,361 `NEEDS_REVIEW` rows are review reasons that mean *the name* is the
problem: 17 `Unparseable filename` + 67 `Low-confidence parse` (154.9 GB)
that no amount of re-running will resolve.

New 8th job, `quarantine`, with its own tab and its own switches, and nothing
about it runs without a switch being turned on.

- **Two rules, each with its own switch** (`src/core/Quarantine.h/.cpp`):
  *unusable* (rows ffprobe could not read - `File Corrupt`, `ffprobe error`,
  or a row with no probe data at all; `quarantine_unusable`, default on) and
  *ambiguous* (`quarantine_unparseable_names` and `quarantine_low_confidence`,
  both default on). `quarantine_unrecognized` (`Not a recognized file
  format`) defaults off: ffprobe usually reads those containers fine, and
  this library has none of them. A row that matches both rules counts once,
  as unusable.
- **Re-probe before moving** (`verify_probe`, default on): a file is only
  quarantined when ffprobe fails a *second* time, and `classifyProbeFailure`
  separates file failures from tool failures (`ffprobe not found on PATH`,
  launch/pipe errors, timeouts). A tool-side failure aborts the run rather
  than moving files ffprobe never really read; a file that now probes cleanly
  is kept and its row refreshed from the new probe.
- **Guard rails that are not switches**: only unfinished rows
  (`SCANNED`/`PARSED`/`NEEDS_REVIEW`/`UNKNOWN`/`PLANNED`) are candidates, and
  anything under `quarantine_dir`, either destination root or `tmp_work_dir`
  is skipped, so the job never re-processes its own output.
- **Share cap** (`quarantine_max_share_percent`, default 25, 0 = off): an
  apply plan that would move more than that share of the inventory is refused
  before a single file moves. Dry runs are never blocked - the plan is still
  worth reading.
- **Moves** reuse `moveToQuarantine`: `<quarantine_dir>\<TV|Movies|Other>\<reason>\<name>`,
  status `QUARANTINED`, reason kept (`File Corrupt` / `Unresolved`),
  `review_reason` cleared, emptied source directories pruned. Plan columns:
  `id, file_path, size, media_type, reason, action, quarantine_reason, to`.
- **Interfaces**: `--cli quarantine`, a **Quarantine** tab (plan grid like
  every other job) and the 5 rule checkboxes plus a *Max share moved %* field
  under Settings > Advanced. The Advanced block is now two captioned columns
  (*TV series names*, *Quarantine rules*) that stack when the window is
  narrow; minimum window size raised to 1000x740 so the 14 settings fields
  plus the whole Advanced block are never clipped.
- **Measured on the real library (dry run, defaults)**: 90 candidates from
  9,478 rows - 6 unusable (14.6 GB, all 6 still failing ffprobe on re-probe,
  0 rescued) + 84 ambiguous (154.9 GB). That is 0.95% of the inventory, well
  inside the 25% cap; nothing moved, `H:\Overflow\Video-Quarantine` was not
  created. Switching `quarantine_unrecognized` on was measured too: still 90,
  because no row in this inventory carries `Not a recognized file format`
  (7,867 `.mkv`, 1,593 `.mp4`, 18 `.avi`).
- **Tests**: `tests/test_quarantine.cpp`, 11 cases - selection per switch,
  category precedence, stable ordering, managed-root exclusion,
  `pathUnderAny` (case/separator/`\\?\` insensitive), probe verdicts, the
  share cap, and 3 end-to-end job runs on scratch trees (ambiguous rows move
  in apply mode only, an oversized apply run is refused with nothing moved,
  an ffmpeg-generated playable video marked `File Corrupt` is rescued instead
  of moved). Config round trip covers the 6 new keys and the clamping.
  440 checks -> 474 checks, 0 failures.

## 0.2.3 - 2026-12-06 (TV series names derived from titles and folders)

The largest defect in `docs/engineEvaluation.md`: the TV job asked TheTVDB
with the *whole parsed file-name title*, which is not a series name for
the majority of a real library. Measured before the fix - only 38 of the
719 `Show - Episode Title` rows (5.3%) and 2 of 134 rows whose title
began with a stray `-` matched TVDB, 0 of the 25 rows ending in a scene
`- vN` tag, and 1,860 of the 3,089 unmatched TV rows (60.2%) sat in a
folder that states the series name.

- **Series-name derivation** (`src/core/NameParse.h/.cpp`):
  `splitShowAndEpisode` (title before the first ` - `), `folderHints`
  (series/year/season/episode-count from parent directories such as
  `Scrubs (2001) S02 E24`, with library layout folders like `Unsorted`
  rejected) and `seriesNameCandidates` (ordered guess list: split title,
  folder chain, raw title). `ruleParse` now also trims title edges
  (`S01e01-And You Thought...` no longer yields `-And You Thought...`)
  and cuts a trailing ` - v3` version tag, and `parseFilename` fills a
  missing season/year from a season directory (`applyFolderSeasons`),
  which resolves the `Episode 07 - Title.mkv`/`07 - Title.mkv` names.
- **TV job** (`src/core/Jobs.cpp`): rows are grouped by
  `(derived series name, year)` instead of raw title, each group is
  queried with up to 4 distinct names (first match wins) and shares one
  resolved series, so differently-named copies of the same show now
  resolve once and land in one `(tvdb_id, season)` plan. Unmatched
  groups record every name they tried in the review context
  (`series_candidates`), and the log line names the query that won plus
  a `(series name derived from '...')` note.
- **Duplicates job**: TV rows are keyed on the derived series name
  (`dupes_use_series`), which is what turns `Scrubs - My Golden Girl`
  and `Scrubs S02E12` into one group.
- **Scan**: unchanged files are now re-parsed on every scan (string work
  only - no ffprobe/hash pass), so parser improvements reach an existing
  inventory without `--refresh`; rows already `PLANNED`/`MOVED`/
  `QUARANTINED` keep their recorded parse, and a re-parse may never
  downgrade a row (`adoptReparse`): the first run of the always-re-parse
  rule, with the LLM fallback off, threw away the 620 parses the fallback
  had contributed and sent 481 files back to review.
- **Settings tab > Advanced** (`src/gui/MainWindow.*`): the switches are
  user-facing - `split_titles`, `folder_series`, `folder_levels` (edit
  field), `raw_title_first`, `dupes_use_series`, `parse_folder_seasons`,
  plus `remove_empty_source_dirs` and `organize_partial_seasons`, which
  had no GUI exposure before. Config layer (`src/core/Config.*`) reads
  and writes them in a nested `"advanced"` object, and also accepts the
  same keys at the top level so hand-edited files keep working;
  `config.example.json` and `specs/configuration.md` document the block.
- Movie job logging: the `[TMDB] ... -> ...` line now carries `tmdb_id=`
  like the TVDB line does.
- New/updated unit tests for the split, the folder hints, the candidate
  order and its switches, the title-edge/version scrub, the folder-season
  parse, the `advanced` config round trip, the series-keyed duplicate
  groups and the re-parse guard. Suite: 359 checks, 0 failures.
- Real-library re-measurement (dry run, LLM fallback off, 9,478 rows on
  `H:\Overflow\Video` + `Q:\Video`, DB seeded from the v0.2.2 end state;
  job order `scan, duplicates, tv, movies, review`):

  | job | v0.2.2 (see `docs/engineEvaluation.md`) | 0.2.3 |
  |---|---|---|
  | `scan` | kept the stored parse, never re-parsed | 4 s, 340 rows re-parsed by name |
  | `duplicates` | 26 groups, 26 copies | 381 groups (TV 278, movie 79, hash 24), 404 copies |
  | `tv` | 42 min, 2,268 distinct name queries, 179 accepted (7.9%) | 5.6 min, 180 distinct names over 360 lookups, 255 groups resolved (71%), 70 of them by a derived series name |
  | `movies` | 10.4 min, 1,889 accepted | 7.9 min, 1,910 accepted, 2 with no result |

  TV rows resolved for planning 3,950 -> 4,123, TV rows carrying a
  metadata-failure review flag 3,089 -> 2,982, `Low-confidence parse`
  125 -> 59 (the season-folder parse closed most of those). Plans: TV
  3,125 moves, movies 1,891 moves, 404 duplicate copies; `actions_log`
  stayed at 0 rows, so nothing moved. Considered counts differ between
  passes because each job only takes rows still in `PARSED`/`PLANNED`.
  What is left on the TV side is TheTVDB itself: out of 360 lookups on
  now-correct series names, 95 answered with several candidates and 10
  with nothing - tracked as a new backlog item in
  `docs/engineEvaluation.md`.

## 0.2.2 - 2026-12-06 (TVDB series ids, live network probe, evaluation report)

Found by the real-library metadata run (full measurements in
`docs/engineEvaluation.md`):

- **TVDB series ids were parsed as `0`** (`src/core/TvdbClient.cpp`).
  TVDB v4 serialises ids as strings (`"tvdb_id": "73871"`,
  `"id": "series-73871"`) and `lookupSeries` only accepted a JSON
  number, so every matched series ended up with `tvdb_id = 0`:
  `/series/0/extended` answers 404, so season counts, the
  `(season, episode)` episode map and official episode names were all
  empty, `tvdb_id = 0` was written to inventory rows, and the per-series
  episode cache key collapsed to `(0, season)` for the whole run. Search
  results are now parsed by `parseTvdbSearchResults()`, which takes the
  id from `tvdb_id` or `id` as a number or a numeric string, and
  candidates without a usable id are skipped instead of being cached.
  Live check: `Futurama` now resolves to `id=73871` with 11 seasons and
  164 episodes.
- **New manual network probe** `tests/probe_network.cpp` (CMake target
  `mo_probe_network`, `MO_BUILD_PROBE`, deliberately not registered with
  CTest): exercises TVDB login + lookup, TMDB lookup and the LLM
  endpoint against the live APIs. The TVDB check requires a usable
  series id **and** a non-empty season/episode map - a name match alone
  passed while the feature was broken, which is why the unit tests and
  the first probe run both missed this defect.
- **New unit tests** `tests/test_tvdb.cpp` pin the captured v4 payload
  shape (string ids, numeric ids, `id` fallback, non-numeric ids,
  missing fields). Suite: 296 checks, 0 failures.
- `docs/engineEvaluation.md`: measured behaviour of the engine over the
  real 9,478-file library in dry-run mode - parse accuracy with and
  without the LLM fallback, title cleanliness, throughput, corrupt-file
  verdicts, duplicate/junk counts, directory-structure findings and the
  v0.2.2 defect backlog.

## 0.2.1 - 2026-12-06 (scan + network fixes from the real-library run)

Two defects found while running the engine over ~9,500 real video files
(`H:\Overflow\Video`, `Q:\Video`); both made whole features look dead:

- **ffprobe pipe deadlock** (`src/core/Ffprobe.cpp`): the probe waited for
  ffprobe to exit *before* draining its stdout pipe. ffprobe's JSON for a
  multi-stream file is 30-100 KB but the anonymous pipe buffer is ~8 KB, so
  ffprobe blocked on write and the app blocked in `WaitForSingleObject` -
  every probe burned the full 180 s timeout and was logged as
  `ffprobe error` (measured: 1 file / 180 s vs 78 ms). The pipe is now
  drained on a helper thread while the process is awaited, with a 1 MB
  buffer requested as a second margin. Throughput: ~5 files/s, 9,478 files
  scanned in ~22 min.
- **`WinHttpQueryHeaders` buffer size** (`src/core/Http.cpp`): the size
  argument was passed in as `0`, so the status-code query always failed and
  `HttpResponse::status` stayed `0` on *successful* responses. Because
  `ok()` requires 2xx, this broke every network feature at once: TVDB login
  aborted with an empty error message, all 1,439 TMDB movie lookups reported
  "No match", and `LlmClient::available()` judged the LLM unreachable (so
  the fallback silently never ran). `statusSize` is now initialised to
  `sizeof(status)` and a failed query surfaces as a transport error.

Name parsing (measured on the real library: 93% of movie titles still carried
release naming, and TMDB matched 0/40 raw titles versus 33/40 after cutting):

- Titles are now **cut at the first encode marker** - a bracket block
  (`[Bluray-1080p]`, `[Opus 2.0]`), a resolution (`1080p`), a codec
  (`x265`, `H.264`), a source (`WEB-DL`, `BluRay`, `REMUX`) or an audio
  format (`DD5.1`, `EAC3`, `FLAC`) - instead of only trimming tags from the
  end, so `The.Last.Boy.Scout.1991.1080p.BluRay.x264-CiNEFiLE` yields
  "The Last Boy Scout".
- Scene/anime **`S01E21v2` version suffixes** no longer break the `SxxExx`
  match (132 files in this library were mistyped because of it: 68 as MOVIE,
  64 as unparseable).
- Doubled separators left by removing year/`SxxExx` tokens are collapsed
  ("Show - - Episode Title" -> "Show - Episode Title").
- **Enabling the LLM fallback no longer requires `--refresh`.** `scan`
  re-parses rows that never parsed (`parse_source = NONE` or confidence
  < 0.5) using the cached probe data, so turning the fallback on is a cheap
  re-parse pass instead of a full ffprobe re-scan.

## 0.2 - 2026-12-06 (source drives editor)

Settings tab:

- The "Source drives" field now has a pencil (✎) edit button to its
  right that opens a modal **Edit Source Drives** dialog
  (`src/gui/DrivesDialog.cpp`):
  - one entry per line in a dark owner-draw list box; selecting a line
    loads it into the "Current entry" edit below;
  - **Update Entry** (or Enter in the edit) rewrites the selected line;
  - **Add New Entry** appends the text typed in the edit;
  - **Add From Folder...** opens the shell folder-tree picker
    (`SHBrowseForFolder`) to pick a new source directory;
  - **Move Up / Move Down** reorder entries into scan-preference order;
  - **Remove Entry** deletes the selected line;
  - duplicate paths (case-insensitive) and blank entries are ignored;
  - **OK** replaces the field contents (`;`-joined), **Cancel**
    discards; press "Save Settings" afterwards to persist.
- Requires the Common Controls v6 manifest dependency (added in
  `src/main.cpp`) for the modern folder-tree picker.

## 0.1 - 2026-12-05 (initial C++ release)

Full port of the Python media-organization toolset (`Starter Files/`) to
C++17 with a native Win32 + GDI+ interface, built with CMake and MSVC.

Core (portable, `mo_core` static library):

- SQLite inventory database with the same schema as the Python version
  (`media_files`, `llm_cache`, `tvdb_ep_cache`, `tvdb_series_eng_cache`,
  `actions_log`).
- Scanning with ffprobe metadata capture, rule-based name parsing, and
  optional LLM fallback for hard-to-parse names.
- Junk cleanup, duplicate detection (SHA-256 + size, quality-ranked keep
  decision), TV organizer (TVDB lookups, season grouping), movie organizer
  (TMDB lookups), review-queue generator, and apply-decisions executor.
- Dry-run safety: destructive jobs plan and report only unless
  `dry_run: false`; `actions_log` records every real move.
- Hand-written SHA-256 (verified against NIST test vectors), WinHTTP
  client, TVDB v4 + TMDB API clients with response caching.
- Unit-test executable (`mo_tests`) wired into CTest: 263 checks.

Interface:

- Win32 GUI, one window, nine tabs (Dashboard, Inventory, Cleanup,
  Duplicates, TV, Movies, Review, Apply, Settings), custom GDI+ widgets
  (buttons, checkboxes, tab strip, grid with scrollbar, log view, progress
  bar), dark theme, live per-job logging and progress, job buttons run on
  a worker thread.
- Settings tab edits `config.json` (text fields + checkboxes); API keys
  are read from environment variables or `config_local.json` and are never
  written by the GUI.
- `--cli <job>` mode for scripted use, sharing the exact same job code.

Deviations from the Python original (see `docs/implementation.md`):

- `guessit` is not embedded. Name parsing uses a rule-based parser
  covering the common release-naming patterns, with the existing
  LLM-fallback and review-queue paths covering everything else.
