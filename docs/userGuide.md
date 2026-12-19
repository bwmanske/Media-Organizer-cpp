# User Guide

## What it does

Media Organizer inventories the video files on your drives, identifies
what each one is (TV episode vs. movie, show/season/episode, movie
title/year), quarantines junk, duplicates and files that cannot be used
or named, and renames/moves the rest into a clean library layout.
Everything plans in **dry run** first; nothing moves until you explicitly
apply.

This is the reference guide: every tab, every switch, what each job decides. If
you have never run the program, `docs/quickStart.md` walks through a first pass
instead.

## Getting started

1. Build (or copy) `MediaOrganizer.exe`. Its own files live in the user's
   application-data folder - `%APPDATA%\MediaOrganizer` - not beside the exe:
   `config.json`, `config_local.json`, and a `data\` folder with the database,
   logs, reports and queues. A build in `build\Debug` and one in `build\Release`
   therefore share one setup and one inventory instead of each keeping its own.
   If that folder is new and the exe's own folder already has a `config.json`, the
   configuration and the `data\` tree are copied in - nothing beside the exe is
   deleted. `MediaOrganizer.exe --cli paths` prints every one of these locations,
   with the number of rows in the database it finds there.
2. Copy `config.example.json` to `config.json` **in that folder** and
   edit at least:
   - `source_drives` — folders to crawl
   - `tv_destination_root`, `movie_destination_root`, `quarantine_dir`
3. API keys (optional but recommended). The GUI never writes keys to
   `config.json`. Provide them either way, environment variables win:
   - environment: `TVDB_API_KEY`, `TVDB_PIN`, `TMDB_API_KEY`,
     `OPENROUTER_API_KEY`
   - or `config_local.json` in that same folder (git-ignored)
4. Make sure `ffprobe.exe` (from ffmpeg) is on `PATH`.

Without a TVDB key the TV job fails with a clear log line; without TMDB
the movie job still runs but unmatched files go to the review queue;
without an LLM key the fallback parser is simply skipped.

Turning the LLM fallback on does not require a full re-scan: every
**Scan Inventory** pass re-reads the file names it already knows (a cheap
string pass, no ffprobe or hashing for unchanged files), so parser
improvements reach an existing inventory by themselves. Files that have
already been planned, moved or quarantined keep their recorded state.

### A drive on another computer

`source_drives` and `plex_drives` may name folders on any accessible path,
including a share on another machine — either a UNC path
(`\\server\Share\Video`) or a mapped drive letter (`Z:\Video`). The GUI's drive
dialog accepts both: type the path in the edit box and press **Add**, or use
**Browse** and navigate into Network. The scan, the change detection between
scans, ffprobe and the hash pass all work over the network unchanged; measured,
scanning a share costs about 0.19 s per file against 0.14 s on a local disk.

Write a share as `\\<machine name>\<share>\<folder>`, which is what the program
stores it as anyway:

- The machine *name* is the part that stays the same. Addresses on a DHCP LAN are
  handed out again, so `\\192.168.1.3\Plex-K\Overflow` is a temporary name for the
  same library. A name is looked up each run, and a name that no longer resolves
  logs one warning rather than losing the library.
- A drive letter is a name only on the machine that has it, and a LAN with more
  drives than letters cannot be mapped at all, so a root written with a letter is
  resolved to the share it points at (`Z:\Video` on a machine where `Z:` is
  `\\dale\Work` becomes `\\dale\Work\Video`).
- Since 0.6.0 the spelling is *canonicalized* (**File > Settings > Job limits**,
  **Canonical share paths**, `normalize_paths`): the machine name is lower-cased, a DNS suffix
  is dropped (`\\server.lan\Share` is `\\server\Share`), an address is replaced by
  the name it resolves to, and a mapped letter is expanded. Two spellings of one
  library then mean one set of rows, and existing rows are re-keyed in place,
  keeping their parse, hash and probe detail. Switched off, paths are used exactly
  as written.
- Two roots that name the same folder are crawled once, with a warning naming the
  duplicate; a folder listed as both a source and a Plex drive is read as curated.

**An offline drive is not an error.** A root that cannot be reached logs one
`[SCAN] Path not found, skipping: …` warning and the rest of the scan carries on,
so a sleeping machine costs a few seconds rather than breaking the run.

## The program's own files

Since 0.7.0 the configuration, the inventory database, the logs and the reports
belong to the user rather than to the build folder. The home folder is
`%APPDATA%\MediaOrganizer` - on this machine
`C:\Users\brad\AppData\Roaming\MediaOrganizer` - and it holds:

```
config.json            settings (what a settings dialog's OK writes)
config_local.json      API keys, never written into config.json
data\media_inventory.db
data\logs\             one file per job run
data\reports\          the plan tables (CSV + JSON)
data\review_queue.json / .md
data\decisions.json
```

Three ways to point that somewhere else:

| what | effect |
|---|---|
| **File > Settings > Library paths**, the **Data folder** row | moves `data\` - the database, logs, reports and both queues - to any folder; the config file stays in the home. The field shows the folder in use; typing the default back stores an empty setting so the folder keeps following the home. The database and job logs are opened when the program starts, so a change there takes effect at the next start, and nothing is copied for you: move `media_inventory.db` into the new folder first or the inventory starts empty |
| `data_dir` in `config.json` | the same thing, by hand |
| `MEDIAORGANIZER_HOME` environment variable | moves the whole home - config, keys and `data\` - which is how a scratch run gets its own inventory instead of the real one |

`MediaOrganizer.exe --cli paths` answers "where is everything right now", and
includes the row count of the database it opens, so it is also the quickest way to
confirm a job will use the inventory you expect. The Dashboard's **Open Data
Folder** button opens the folder the running program writes to, and the status line
under the tabs shows it.

On the first run after installing 0.7.0, if the home folder does not exist yet and
the folder the exe runs from has a `config.json`, that folder's configuration, keys
and `data\` tree are copied into the home. The log says how many files were copied
and where the originals are; they are left in place, so the new location can be
checked before they are deleted.

## Using the GUI

Start `MediaOrganizer.exe`. Along the top is the menu: **File** (the settings
dialogs under **File > Settings**, then **Exit**), **UseCase** (for anything the
user wants to happen straight away - still empty, and it says so), and **Help**
(**About Media Organizer**, which names the version and when this build was
compiled). Below it the tab strip picks a tab; each tab shows
its action buttons in the toolbar, its result table in the grid, and the
shared log + progress bar at the bottom. The **Dry run** checkbox is
global and persists immediately.

| Tab | Purpose |
|---|---|
| Dashboard | inventory summary counts by type/status; **Refresh** re-reads the database; **Apply All** releases every planned change that is waiting |
| Inventory | **Scan Inventory** crawls source drives (probe + parse); files unchanged since the last scan keep their probe data but their name is re-parsed; grid lists every file. **Remove Rows for Missing Sources** lists - and in an apply run deletes - the rows the inventory holds for a share or folder that is no longer in the source list; rows only, never files |
| Cleanup | finds junk (`.tmp`, samples, `thumbs.db`, tiny files, fake extensions); grid lists each proposed change, one row per file, with the rule that called it junk in *quarantine reason* |
| Duplicates | hashes files, groups exact duplicates and same-series/same-episode candidates; grid lists the copy that would be quarantined and why |
| TV | plans renames of parsed TV episodes using TVDB; grid lists the staged moves and season-directory renames |
| Movies | plans movie renames using TMDB; grid lists the staged moves |
| Review | regenerates `data\review_queue.json` / `.md` for files the parsers couldn't resolve — fix names or add manual entries |
| Apply | executes `data\decisions.json` (your manual decisions file) |
| Quarantine | **Quarantine Files** stages unusable files (ffprobe cannot read them) and files whose names could not be worked out; grid lists every candidate with its reason |
| Plex | **Compare with Plex** scores every title that exists both in the curated Plex library and among the files that are not in it, and says which copy is better; report-only, nothing is moved |
| Split Files | **Detect Split Files** finds files that hold two or three episodes and plans one output file per episode; **Encode Episodes** runs HandBrakeCLI over that plan and writes those files. The grid shows one row per source, or one row per planned episode file (**Show each episode**), or the last encode run (**Show encode run**) |

Settings are not a tab: **File > Settings** opens one dialog per subject, and each
dialog writes only the keys it shows - **OK** stores that page, **Cancel** stores
nothing. The four API keys are read from the environment or `config_local.json` and
written back only to that file, never to `config.json`. See
*Settings dialogs (File > Settings)* below.

The grids answer to their headers. **Click a column header to sort by that column,
click the same header again to reverse the order** - the column being sorted is
drawn in the accent colour with a caret, point up for A-Z and down for Z-A. Text
is compared the way a library reads it: a run of digits counts as the number it
spells, so `Season 2` comes before `Season 10` and `S01E09` before `S01E10`, and
case and the difference between `\` and `/` are ignored. Each tab keeps its own
sort, so sorting the TV plan does not move the Movies plan.

**Drag the border between two headers to resize a column** - the border lights up
under the mouse and the cursor becomes the resize arrow - and **double-click a
border** to make the column exactly as wide as its content. A column may now be
wider than the window: pull its border to the right edge of the grid and keep
holding there, and the view scrolls along with the border, so `file` can be wide
enough to read a whole path at once without eating the `to` and `why` columns. The
widest a column may become is 2,400 px. Widths are remembered per tab, and
double-clicking a row still copies that row's path to the clipboard.

**When the columns are wider than the grid, a scroll bar appears along its bottom
edge.** The columns keep the widths you gave them and the view slides sideways -
nothing is squeezed down to fit. Drag the thumb, click the track on either side of
it to page most of a screen that way, or use the wheel: a tilt wheel, or **Shift** +
wheel over the grid, moves the view 80 px a notch. The check column stays pinned at
the left, so rows can still be ticked while the rest of the row is off to the side.
It keeps its own narrow strip there, marked by a rule line: a column that has
scrolled to the left is cut off at that line and carries on behind the strip, which
is why a long path never ends up written across the boxes you are trying to click.
The room for the vertical scroll bar is always kept, so the columns do not jump
when a long plan adds that bar.

**And when there are more rows than fit, a second scroll bar runs down its right
edge** - the same bar, turned through a right angle. Its thumb is as tall as the
part of the list you can see, so a 120-row plan over 20 visible rows gives a thumb
a sixth of the track; it never shrinks below something you can grab, whatever the
size of the plan. Three ways to move it: drag the thumb (the cursor becomes the
up/down arrow over it), **click the track above or below the thumb** to page three
quarters of the visible rows that way, or roll the wheel over the grid. Page clicks
leave some rows in place, so you can tell how far you jumped. A click in that track
belongs to the scroll bar and not to the row drawn underneath it: it never selects
a row and never ticks a withdrawal box, which is the difference between a bar that
moves the list and one that looks like it does nothing.

One row does not move: on the **Dashboard** the **TOTAL** row stays at the bottom
however the table is sorted, because it is the sum of the rows above it rather than
another entry in them.

**The log pane has a divider you can drag.** The line between the grid and the
activity log is a handle - the cursor turns into the vertical resize arrow on it,
drag it to give the log more or less room, and **double-click it** to go back to
the default height. The grid takes whatever is left. The newest line sits at the
bottom of the pane; rolling the wheel over the log looks back through older lines
and stops at the oldest one that fits, so the bottom of the pane is never blank,
and a new line brings it back to the bottom. On the **Settings** tab the form comes
first: its rows are drawn on the window itself, so there the pane shows only as much of
its height as is left under the last settings row - and if that is not enough room for
nineteen rows, the rows pack closer together rather than disappearing under the log, down
to a readable floor. **What still does not fit is scrolled**: roll the wheel over the tab,
or drag the narrow thumb at its right edge, or click the track above or below the thumb to
page. A field that has scrolled out of view is hidden, so nothing is half-drawn and no
switch can be clicked by accident, and the scroll returns to the top on entering the tab.
The height you set is not rewritten: the tabs that have room show all of it, and on Settings
the divider stops at the room the form leaves instead of setting a height that tab
cannot show.

**The progress bar says what it is counting.** While a job runs, the bar prints
its own state in the middle - `10.20%  -  311 of 3048 complete` - with the phase
name in front of it when there is room: `Looking up series on TVDB  -  10.20%  -
311 of 3048 complete`. The percentage is carried to two decimal places on purpose,
because on a crawl of 67,000 files a whole-number percent can sit unchanged for a
minute at a time and look like a stalled job. A job that does not yet know how
many things there are - a crawl is still counting the files under a share - fills
nothing: the bar shows pale stripes moving with the count and names what it is
doing (`Counting files under Q:\Video\On Deck`). A job that finishes closes the
bar at 100%; **a job you cancel keeps the counts it stopped at**, so a cancelled
job reads `Stopped  -  10.24%  -  312 of 3048 complete` rather than filling up.
The command line prints the same numbers, one line every half percent.

What you set up is kept. The sort and the column widths of every tab, and the
height of the log, are written to `config.json` (`grid_views` and `log_height`) as
you change them, and read back at the next start: a 4,000-row plan sorted by `to`
with a wide `file` column and a tall log comes back exactly that way. They are the
only keys the window writes apart from the dry-run switch, and deleting them from
the file just goes back to the defaults.

The **Source drives** and **Plex drives** rows under **File > Settings > Library
paths** each have a **...** button that opens a drives editor: one folder per line, click a line to load it
into the "Current entry" box (Enter or **Update Entry** applies the change),
**Add New Entry** appends what you typed, **Add From Folder...** picks a
folder from the shell tree, **Move Up / Move Down** set scan order,
**Remove Entry** deletes the selected line. Duplicates are ignored.
**OK** in that editor rewrites the row in the dialog (folders joined with `;`),
**Cancel** discards the edit, and nothing reaches `config.json` until the dialog's
own **OK** - which stores that page and nothing else.

**Test LLM**, **Test TVDB** and **Test TMDB** are in the **Connections** dialog, each
beside the key it tests. Each one
runs as a job - **Cancel** works on it and the other job buttons are disabled while it
runs - and the answer appears in the status line and the log: the TVDB test attempts the
login, the TMDB test asks the API for its genre list, because a key being filled in is
not the same as a key that works (`TMDB answered: 19 movie genre(s)`), and a failure
quotes what the service said instead of just saying "failed".

The **Data folder** row below the two drive lists has a `...` button instead of the
list editor: it opens the same shell folder-tree picker, starting
at the folder in use, and puts the folder you pick into the row. Nothing is
stored until the dialog's **OK**, and the database and job logs are only reopened at
the next start, so a move needs a restart - and the files themselves are not moved
for you.

### A share you stopped organizing

An inventory row remembers the root it was crawled from, and that outlives the
source list. Take `\\server\Media-K\Overflow` out of **Source drives** and its
rows stay: they are still counted as the library on the Dashboard, they are still
offered to **Quarantine Files**, and no scan will look at them again, because every
scan starts from the roots the source list names. That is what the Inventory tab's
**Remove Rows for Missing Sources** button is for.

Run it with **Dry run** on, as everything else here defaults to, and it changes
nothing: the log names each root it found rows for with its row count, and the grid
and a CSV/JSON report in `data\reports` list the rows themselves. Turn dry run off
and the same run deletes those rows - rows only, never files - and writes each
deletion to the actions log, with the root that made it stale. It needs the
**Forget rows for missing sources** switch under **File > Settings > Job limits** to delete
anything at all, and off it stops and says so; a config that names no source at all
makes nothing stale, so a broken source list cannot empty the library.

Two things are deliberately not treated as stale: rows the organizing jobs moved
(they are stored under the TV/Movies/Quarantine root they landed in), and rows whose
root is merely *wider* than a configured one - narrowing a source from `H:\Media` to
`H:\Media\TV` leaves the wider rows alone. And a source that is simply offline
today keeps its rows: the decision is what the source list says, not what the
network answers. Put the share back in the list and **Scan Inventory** rebuilds the
rows from scratch; what you lose in between is the app's memory of them - the parse,
the hash and anything parked in review.

### Settings dialogs (File > Settings)

**File > Settings** opens one dialog per subject, and each writes only the keys it
shows: **OK** stores that page, **Cancel** stores nothing, and there is no
**Save Settings** to press too late or forget. A dialog is as tall as its own rows,
and a page longer than the screen scrolls with the wheel or the thumb at its right
edge. The eight dialogs:

- **Library paths** - the source drive roots and the Plex library roots, each with
  the list editor described above, then the TV, Movies and quarantine destination
  folders, the data folder, and the two path and name length limits.
- **Connections** - the language model's base URL, model and key, the TVDB key and
  PIN, and the TMDB key, each key with its **Test** button beside it, and the switch
  for using the model when the name parser is unsure.
- **Encoding** - the folder the encoder lives in, the folders the Split Files tab
  crawls and where its outputs go, the seam search's numbers, the encode timeout and
  retry passes, and the switches that decide whether a file is split at all.
- **Name matching** - how a file name becomes a series, a season and an episode.
- **Job limits** - what an organizing run may do on its own: the review switch, the
  prune switch, the share-path spelling, and the cap on how much of a share the
  quarantine job may move.
- **Quarantine rules** - the five rules that find a file unwatchable, then the audio
  language rule with its exempt titles.
- **Plex library** - what a scan records for Plex rows, what the comparison may do,
  and the rules that decide which copy of a title is the better one.
- **Probe and scanning** - the allowance one ffprobe call gets, worked out from the
  file's size and the speed its source answers at.

A row whose value is a folder - a destination, the data folder, one of the drive
lists, the encoder's folder - is asked whether that folder can be used, and a row
that cannot is marked with a red badge of one or two white words at the end of its
field: `Missing` or `Unreachable` for a path that cannot be opened, `Not a folder`
for a name that turns out to be a file, `No HandBrakeCLI` for an encoder folder
with no such exe in it, and `2 bad folders` when that many entries of a list are
the problem. A folder that has simply not been made yet is not marked, since the
job filing into it makes it. The rows are asked when the dialog opens, when a
field is left, and when a folder is picked or a list edited - not on every
keystroke, because a share that is not answering takes a moment to say so and a
half-typed path is not a folder. The first marked row's whole sentence appears
under the fields, and **OK** stores the value anyway and repeats that sentence in
the activity log: a drive that is not plugged in this minute is still a real
setting, and the badge is a warning rather than a refusal.

A number row carries **-** and **+** buttons that step it by its own step, and stop
at its own limits: a typed value outside them is pulled back to the limit, and a
value that is not a number is refused with the row named while the dialog stays open.

The table below is every switch and number, under the labels used on screen. TheTVDB only answers
when asked with the *series* name, and in a real library the file name usually
says `Show - Episode Title` (or nothing useful at all) — so the name is derived
from the title and the folder chain before it is looked up. Every switch is a
plain checkbox.

| On screen | config key | Default | Effect |
|---|---|---|---|
| Split 'Show - Episode' titles | `split_titles` | on | the series guess is the part before the first ` - ` |
| Use folder name as series | `folder_series` | on | fall back to parent folder names (`Show (2001) S02 E24` → `Scrubs`); library folders such as `Unsorted` are ignored |
| Series folder levels | `folder_levels` | 2 | how many parent folders are consulted (0–5) |
| Query raw title first | `raw_title_first` | off | try the raw file-name title before the derived names |
| Duplicates key = series | `dupes_use_series` | on | group same-series/same-episode copies instead of same-file-name copies |
| Season from season folders | `parse_folder_seasons` | on | a `Show (YYYY) S01 E12` folder supplies the season (and year), so `Episode 07 - Title.mkv` resolves |
| Movie folders mean movies | `parse_movie_folders` | on | a file whose name says nothing else, sitting in `Movies`, `Film`, `Legacy Video` or `Encode HD`/`Encode HD 3`/`Encode HD Queue`, is filed as a **movie** with no year invented - the Movies job asks TMDB for the title and takes the year from the answer, and a title TMDB does not know lands in the review queue as *No metadata match* rather than *Unparseable filename*. `Video` decides nothing, because it is the root of both halves of the library |
| Loose season folder names | `loose_season_dirs` | on | when the TV job looks for the folder a season already sits in, accept `Bewitched Season 2 1080p h265`, `Show () S01 E` and `Show (2023) S01 E12 (complete)` as well as the exact `Show (2001) S02 E24` it writes itself - the season is renamed where it is instead of rebuilt under the destination root |
| Retry unmatched TV rows | `tv_retry_unmatched` | off | the TV job normally looks up a name once and never again, so this puts its own failures (`No metadata match`, `Ambiguous metadata match`) back in play after a parser change |
| Remove empty source dirs | `remove_empty_source_dirs` | on | prune source folders emptied by a move |
| Organize partial seasons | `organize_partial_seasons` | off | plan a season even when episodes are missing |
| Canonical share paths | `normalize_paths` | on | one spelling per library: the machine name of a share is lower-cased, its DNS suffix dropped, an address replaced by the name it resolves to and a mapped drive letter expanded to the share it points at; roots that name one folder are crawled once and stored rows are re-keyed to the current spelling (see *A drive on another computer*) |
| Forget rows for missing sources | `prune_missing_source_rows` | off | lets the Inventory tab's **Remove Rows for Missing Sources** delete the inventory rows of a share or folder you have taken out of the source list. Off, that button stops and says so. Dry run always only writes the list |
| Unusable files | `quarantine_unusable` | on | quarantine files ffprobe could not read |
| Unrecognized formats | `quarantine_unrecognized` | off | also quarantine `.vob`/`.rmvb`-style containers (usually ffprobe reads them fine) |
| Unparseable names | `quarantine_unparseable_names` | on | quarantine files whose name never produced a title |
| Low-confidence parses | `quarantine_low_confidence` | on | quarantine files whose title is only a weak guess |
| Re-probe a file before moving it | `verify_probe` | on | run ffprobe a second time; only move a file that fails again |
| Probe min (s) | `probe_timeout_seconds` | 180 | the least time one ffprobe is given, whatever its size: the size-and-source allowance can be longer, never shorter. A probe with too little time reports every file on a slow share as unreadable |
| Local MB/s | `probe_local_mb_per_second` | 60 | how fast a volume on this machine reads, spinning disk or solid state |
| Share MB/s | `probe_share_mb_per_second` | 30 | how fast a share delivers - a `\\server\share` path or a mapped network drive - whatever the wire says (a 10 Gbit network still answers a file request at about this rate) |
| Probe margin % | `probe_margin_percent` | 25 | added to the read time, for a slow moment on the disk or the network |
| Spin-up (s) | `probe_spinup_seconds` | 30 | added once, for a spinning disk to come up |
| Max share moved % | `quarantine_max_share_percent` | 25 | refuse an apply run that would move more than this share of the library (0 = no limit) |
| Quarantine the wrong audio language | `quarantine_wrong_audio_language` | off | quarantine files with no preferred-language audio **and** no preferred-language subtitles |
| A preferred-language subtitle counts | `language_accept_preferred_subs` | on | a subtitle track in a preferred language makes the file watchable |
| Flag audio with no language tag | `language_flag_unknown_audio` | off | also plan files whose audio streams carry no language tag |
| Untagged subtitles count as missing | `language_unknown_subs_are_missing` | on | subtitles with no language tag count as "no subtitles" |
| Fold matroska language spellings together | `language_match_alias_tags` | on | `fre`/`fra`, `ger`/`deu`, `chi`/`zho` and `en`/`eng` are the same tag |
| Exempt titles with nothing to say | `language_exempt_no_dialogue` | on | silent films and titles with no spoken language are never "wrong language" |
| Silent before (year) | `language_silent_year_before` | 1931 | a release dated before this year is treated as silent (0 turns it off) |
| No-dialogue titles | `language_no_dialogue_titles` | empty | titles you know have no dialogue; matched against the parsed title, the official title and the file name |
| Leave multi-episode files to the Split Files tab | `split_recognize_multi` | on | a file whose own name spells two episodes (`S01E29E30`) is left to the **Split Files** tab instead of being filed as its first episode; off, the TV job renames it as one episode and the second one inside it is lost to the library |
| Search for black fades between episodes | `split_detect_cuts` | on | read each split file with ffmpeg and find where its episodes meet. Off, the cut points come from the TVDB runtime proportions alone and every row is flagged |
| Steer the seam with TVDB runtimes | `split_use_tvdb_runtimes` | on | use each episode's TVDB length as a **share** of the file to aim the search and to sanity-check what was found. Never as an absolute time: for kids series TVDB lists the whole block, so a "12 minute" entry may cover two segments |
| Plan a cut even when no seam is found | `split_allow_estimated_cuts` | on | when no seam is found anywhere in the file, cut at the runtime proportions and **flag the row** for a look. Off, such a file gets no plan at all |
| Black seam (s) | `split_black_seconds` | 0.6 | the shortest run of black frames that counts as the end of one episode and the start of the next (the only field in the dialogs that takes a decimal). Too short and a single dark shot looks like a cut; too long and a real fade is missed |
| Black pixels % | `split_black_pixel_percent` | 10 | how much of a frame has to be near-black for the frame to count |
| Scan window (s) | `split_scan_window_seconds` | 240 | how much of the file each of the three scanned windows covers - head, middle, tail. A file shorter than 15 minutes is scanned whole instead |
| Scan max (s) | `split_scan_timeout_seconds` | 2400 | the allowance for one window scan; a scan that runs out of time says so and falls back rather than stalling the run |
| Max parts | `split_max_parts` | 4 | the most episodes one file is ever cut into - a name claiming more (`S01E01-E12`) is a numbering slip, not twelve episodes |
| Encode files whose cut was estimated | `split_encode_flagged` | off | encode an episode whose seam was **estimated** (proportional) rather than found as a black gap. Off, those chunks report `skipped` and wait for a look: an estimate can sit a few seconds inside an episode, and an hour of encoding is the wrong way to find that out |
| Encode max (s) | `split_encode_timeout_seconds` | 7200 | how long one episode encode may run before the encoder is stopped and that chunk is marked `failed`. A two-pass 720p half-hour episode takes several minutes; a feature film's part can take most of an hour |
| Retry passes | `split_encode_passes` | 3 | how many times the whole batch goes back over the chunks that failed. Each extra pass waits 15s and checks the output folder answers first, which is what recovers an encode that died on a share hiccup |
| Mark Plex rows curated | `plex_mark_curated` | on | files found under **Plex drives** are recorded as part of the curated library (`source_kind='plex'`); off scans them as ordinary files |
| Hash Plex files | `plex_hash_files` | on | compute the quick hash for curated files too, so byte-identical copies on both sides are recognized; off saves reading a large library and the comparison says "same size, unverified" instead |
| Re-probe rows with no codec detail | `plex_backfill_probe` | on | one-time re-probe of rows written before codec profile and per-track languages were stored, so the comparison has something to score |
| Re-probe during the comparison | `plex_compare_probe` | on | during a comparison, probe a copy whose row has no stream detail rather than scoring it as unknown |
| Let other jobs touch Plex rows | `plex_allow_jobs` | off | let the duplicates/TV/movies/quarantine jobs select curated files at all; off, because that is where finished files live |
| Codec profile | `plex_rule_codec` | on | the encode this library standardizes on. Not a trade-off: an H.264 High@4.1 copy beats a copy in another codec outright |
| Height | `plex_rule_height` | on | prefer the target height from the two number fields: exact target beats above target, beats a little below, beats well below |
| Audio language | `plex_rule_audio` | on | prefer a track in `preferred_languages`, and prefer the track a player picks by default to be one |
| Subtitles | `plex_rule_subs` | on | prefer subtitle tracks in a preferred language; no subtitle track at all costs nothing when the audio is already a language you watch, and costs points when it is not |
| Ask TMDB whether a title is animation | `plex_rule_anime` | on | ask TMDB whether a title is animation and remember the answer in `tmdb_genre_cache`; only the file's own signals (Japanese/Chinese/Korean audio, a CJK title, an Anime folder) make it *anime*, which is what triggers the signs/songs rules |
| Movie height (px) / TV height (px) | `plex_movie_height`, `plex_tv_height` | 1080 / 720 | the height a movie / a TV episode should be |

**Retrying TV lookups.** The TV job normally asks TheTVDB about a series name
once. When it fails, the row is parked in review as `No metadata match` or
`Ambiguous metadata match`, and no later TV run looks at it again - so fixing the
name parser does not help rows that are already parked. Turn on *Retry unmatched
TV rows* after a parser update to put them back in play. Expect a much longer run
(15 minutes rather than 3 on the reference library, because it re-issues some
2,000 searches) and a re-labelled review queue rather than a shorter one: 4,100
rows considered became 7,082, 255 resolved series became 640, and the plan grew
from 3,102 moves to 4,110, while 810 rows moved out of "TheTVDB knows nothing"
into "TheTVDB offered names that did not match", which you can work through by
hand.

**What the name parser reads (0.19.1).** Every one of these was a name the rules
walked past, taken from this library's own 1,557 unreadable names:

```
Slow Start Episode 01 [BDRip 1080p HEVC FLAC].mkv      episode 1  (season from the folder)
The Apothecary Diaries - Episode 25 - Maomao.mkv       episode 25
Fairy Tail 100 Years Quest - 017 - Strength To Live    episode 17  (a number between dashes)
CASTLE TOWN DANDELION - 09 (BD 1080P FLAC) [B6B9A1EF]  episode 9   (the " [hash]" tail)
Assault Lily Bouquet 01.mkv                            episode 1   (inside "… S01 E12")
Tom And Jerry 02.mkv                                   season 1940 episode 2 (folder "S1940")
Encode HD 3\The Lost Boys.mkv                          a movie, no year: TMDB supplies it
```

Measured on those 1,557 names, the rules resolved **126 of them before and 439 now**
(404 TV, 35 movies), with nothing that used to parse changing: a row the rules still
cannot read is unchanged, still `Unparseable filename`, and an episode read from a
name with no season anywhere stays unresolved rather than being filed in a guessed
season 1. The rows in your library pick the new parse up on the next **Scan
Inventory** (a re-parse only ever replaces a row with a *better* parse, never a
weaker one), and *Retry unmatched TV rows* is what sends the resulting series names
to TheTVDB.

The language rule is the one switch that is a matter of taste rather than a
fact about the file, which is why it is off until you turn it on. It uses
`preferred_languages` (top level of `config.json`, default `["en","eng"]`) - the
same list that decides the audio/subtitle bonus in the quality score - and the
inventory columns the scan already wrote, so it needs no extra probing. See
*Quarantining files that will not organize* for what each switch does to a real
library.

The same switches live in `config.json` under `"advanced"` (also
accepted at the top level, see `config.example.json`):

```json
"advanced": {
  "split_titles": true,
  "folder_series": true,
  "folder_levels": 2,
  "raw_title_first": false,
  "dupes_use_series": true,
  "parse_folder_seasons": true,
  "parse_movie_folders": true,
  "loose_season_dirs": true,
  "tv_retry_unmatched": false,

  "quarantine_unusable": true,
  "quarantine_unrecognized": false,
  "quarantine_unparseable_names": true,
  "quarantine_low_confidence": true,
  "verify_probe": true,
  "probe_timeout_seconds": 180,
  "probe_local_mb_per_second": 60,
  "probe_share_mb_per_second": 30,
  "probe_margin_percent": 25,
  "probe_spinup_seconds": 30,
  "quarantine_max_share_percent": 25,

  "quarantine_wrong_audio_language": false,
  "language_accept_preferred_subs": true,
  "language_flag_unknown_audio": false,
  "language_unknown_subs_are_missing": true,
  "language_match_alias_tags": true,

  "language_exempt_no_dialogue": true,
  "language_silent_year_before": 1931,
  "language_no_dialogue_titles": []
}
```

One switch shown above is not in that block: **Canonical share paths** is
`normalize_paths`, at the top level of `config.json` beside `max_path_length`,
because it is about paths rather than about matching names.

Up to four different names are tried per series; the log shows which one
TVDB accepted, e.g.

```
[TVDB] 'Higehiro - After Being Rejected, I Shaved and Took in a High School Runaway'
       -> Higehiro: After Being Rejected... (2021) tvdb_id=390306
       (series name derived from 'Cell Phone')
```

and a file that still cannot be resolved lists every name it tried in
`series_candidates` inside the review queue.

Recommended order after any change on disk: **Inventory → Cleanup →
Duplicates → TV → Movies**, reviewing each grid in dry-run mode, then
re-running with **Dry run** unchecked.

Cancel (toolbar) requests a stop at the next file boundary; the current
file finishes first.

### Quarantining files that will not organize

The **Quarantine** tab moves three kinds of file out of the library so they
stop cluttering the other plans:

* **unusable** - the inventory says ffprobe could not read the file
  (`File Corrupt`, `ffprobe error`, or a row with no probe data at all).
  Each one is probed **again** before it moves: only a file that fails a
  second time is quarantined, and a file that now reads fine keeps its
  place and gets its inventory row refreshed. A probe failure that looks
  like a *tool* problem (ffprobe not on `PATH`, a launch or pipe error)
  stops the run instead - ffprobe never really looked at those files.
  A probe that simply **runs out of time** is neither: it is the one file
  that cannot be read - a damaged file, or a share that answers for the
  directory listing and then stalls on the contents. That file is named in
  the log and **left exactly where it is**, counted in the run's summary as
  *could not be read*, and the other candidates are planned normally. One
  unreadable file no longer stops the whole job, and it no longer takes the run
  down at the same candidate every time either (candidates are listed in path
  order, so the same file came round in the same place every run).

  How long the probe is allowed is worked out from *that file*: its size from the
  directory listing, and whether it sits on a local volume or on a share. The
  allowance is `size / MB per second`, plus **Probe margin %** for a slow moment,
  plus **Spin-up (s)** for a spindle to come up, never less than **Probe min (s)**
  and never more than a day. A 1.4 GB file on a share at 30 MB/s gets 93 s; a
  50 GB UHD rip on the same share gets 2,164 s, and on a local disk at 60 MB/s
  1,098 s; a file with no size in the listing gets the minimum. The 180 s minimum
  is deliberate: a file that is merely *slow* still gets a real verdict - one
  measured probe took 170 s to report a corrupt file, which is a file that gets
  quarantined rather than one that is left alone - while a shorter allowance turns
  that same file into an unreadable one. The log line says which allowance ran
  out, so a "could not be read" line can be checked against the file:
  `ffprobe timed out after 93s (1470.3 MB read at 30 MB/s on a share, +25%)`.
  A mapped network drive counts as a share.
* **ambiguous** - the file may play perfectly; its *name* just never
  produced a title (`Unparseable filename`, `Low-confidence parse`).
  These land in `...\Unresolved\` where you can look at them in one place.
* **wrong language** (off by default) - the file plays, the name parses, but
  the audio is in a language you do not watch and there are no subtitles to
  rescue it. It lands in `...\Wrong language\`. The rule reads the
  `audio_langs` / `sub_langs` the scan already stored, so it costs no extra
  probing. What counts as "your" languages is the same
  `preferred_languages` list the quality score uses - by default English,
  and `en`/`eng`, `fre`/`fra`, `ger`/`deu` are all understood as the same
  tag. A file with an English dub track *or* an English subtitle track is
  left alone; only files with neither are planned. Switches for every
  judgement call in it:

  | Checkbox | config key | Default | Off/on means |
  |---|---|---|---|
  | Quarantine the wrong audio language | `quarantine_wrong_audio_language` | off | the rule runs at all |
  | A preferred-language subtitle counts | `language_accept_preferred_subs` | on | off: subtitles are ignored, only audio decides |
  | Flag audio with no language tag | `language_flag_unknown_audio` | off | on: files whose audio has no language tag are planned too |
  | Untagged subtitles count as missing | `language_unknown_subs_are_missing` | on | off: files whose subtitles carry no tags are left alone |
  | Fold matroska language spellings together | `language_match_alias_tags` | on | off: compare the tags exactly as ffprobe reported them |
  | Exempt titles with nothing to say | `language_exempt_no_dialogue` | on | off: silent films and no-dialogue titles are judged like any other file |

  **Films with nothing to say.** A file whose audio carries no speech cannot be
  in the wrong language: silent-era releases, and titles like *The Red Turtle*
  (2016), avant-garde film or most music video. With *No-dialogue exempt* on,
  any one of three signals leaves the row alone:

  * its audio is tagged `zxx` - the ISO 639-2 code for "no linguistic content",
    which some muxers write;
  * its year is known and below the *Silent year <* field (default 1931). Set
    the field to 0 to turn that test off, or lower it to about 1929 if you would
    rather the early talkies be judged;
  * its title appears in the **No-dialogue titles (;)** field - matched
    case-insensitively against the parsed title, the official title a lookup
    stored, and the file name, where `.`/`_`/`-` count as spaces, so
    `red turtle` also catches `The.Red.Turtle.2016.1080p.mkv`. A `*` works as a
    wildcard (`koyaanisq*`).

  That list starts empty because only you know which titles in a library have no
  dialogue, and the automatic signals are rare: on the reference library 10 rows
  carry a `zxx` audio tag, none of the 1,217 language rows is dated before 1931,
  and 127 of the 1,217 have no year in their name at all - those 127 are the rows
  only a title list could exempt. (Checked: they are 7 titles of foreign-dubbed
  animation, so they belong in the plan, not on the list.) The exemption is worth
  9 rows in the strictest setting (*No audio language tag* on: 1,454 → 1,445),
  because silent and music-only files usually carry untagged audio.

  On the reference library the rule plans 1,217 of 9,478 rows (12.8%) with
  the defaults, while 1,140 files are rescued by an English subtitle track
  and 893 by an English dub track. Turning *Preferred subs count* off takes
  it to 2,331 rows (24.6%, 3.2 TB) - the *Max share moved %* guard is what
  stops an apply run at that size.

Everything else is fixed: already moved/quarantined rows are skipped, as is
anything inside `quarantine_dir`, the TV/Movies destination roots or the
temp directory, so the job never works on its own output. A row that has
both a name problem and a language problem is counted once, as the name
problem.

Files land in `<quarantine_dir>\<TV|Movies|Other>\<reason>\<name>`, the row
becomes `QUARANTINED` with that reason, and a source folder emptied by a
move is pruned. To put one back, move it out of the quarantine folder and
run **Scan Inventory**: the row is found at its new path and re-parsed.

Run it dry-run first, like everything else:

```
[QUARANTINE] 90 candidate(s) from 9478 row(s).
[QUARANTINE] probe still failing: H:\...\Cinderfella - 1960 .avi (no video stream or zero duration (file corrupt?))
[QUARANTINE] Probe failed: the file was probed again before moving and still could not be read (no video stream or zero duration (file corrupt?)): H:\...\broken.mkv -> quarantine/TV\File Corrupt
[QUARANTINE] Unrecognized format: the extension .rmvb is on the unrecognized-format list, so the scan never probed it: H:\...\old.rmvb -> quarantine/UNKNOWN\Not a recognized file format
DRY RUN: 90 file(s) would be quarantined, nothing was moved.
```

With the language rule switched on the same library plans far more:

```
[QUARANTINE] 1307 candidate(s) from 9478 row(s).
[QUARANTINE] Wrong audio language: the audio is tagged [jpn], and neither the audio nor the subtitles (none) carry a preferred language: H:\...\Anti-Magic Academy - S01E01 ... [JA]-YURI.mkv -> quarantine/TV\Wrong language
DRY RUN: 1307 file(s) would be quarantined, nothing was moved.
```

That sentence is also what the grid shows. The tab's table is the same seven
columns before and after the button - **id | file | size | media type | action |
quarantine reason | to** - whether it is holding the report a dry run wrote or the
plan an apply run staged, because for this job both halves are about the same list
of files. `quarantine reason` is the rule's whole sentence, in one cell: the rule
that fired, then what it saw.

| Row reads | which rule, and what it found |
|---|---|
| `Probe failed: the scan's probe of this file failed` | the row carries ffprobe's own error (`ffprobe error`) |
| `Probe failed: the scan marked this file unreadable` | the row's stored verdict (`File Corrupt`), not re-probed in this run |
| `Probe failed: the scan read no picture, no sound and no length from this file` | a probe that returned a stream-less file |
| `Probe failed: the file was probed again before moving and still could not be read (no video stream or zero duration (file corrupt?))` | the re-probe this run did, with what ffprobe said |
| `Unrecognized format: the extension .rmvb is on the unrecognized-format list, so the scan never probed it` | the extension, so the settings list can be checked against it |
| `Unparseable filename: the name gives no title and no season or episode to file this by` | a name the parsers never resolved |
| `Low-confidence parse: the name was read as "Big Bang" on a guess of 42%` | what was guessed, and how sure the guess was |
| `Wrong audio language: the audio is tagged [jpn], and neither the audio nor the subtitles (none) carry a preferred language` | the tags that decided it, audio and subtitles |
| `Junk file: temp/partial/backup extension (.tmp)` | the same table on the **Cleanup** tab: the junk rule and what it matched |

`to` names the folder the file will actually be filed under -
`<quarantine dir>\<TV\|Movies\|UNKNOWN>\<reason folder>\<name>` - rather than
the quarantine root alone, so the plan shows where each row is going. A plan
staged by an older version has no media type recorded for its rows and shows the
root until the job is run again.

Before applying, check the **quarantine reason** column. If a run looks too aggressive
- `Unrecognized formats` and the audio language rule are the usual suspects,
both off by default for a reason - turn that checkbox off, or leave the *Max
share moved %* at 25: an apply plan that would move more than that share of
the library is refused with nothing moved.

## Comparing against a curated Plex library

Some of the library is already finished: the folders a Plex server serves are
sorted, named and encoded the way you want them. The rest is the inbox. The
**Plex** tab answers one question about the files that are *not* in Plex: for a
title you already have in the curated library, which copy is the better one?

Setup, in order:

1. **File > Settings > Library paths** → **Plex drives**: add the folders the Plex
   library serves (the same list editor as **Source drives**, which is the row above
   it), then **OK**.
2. **Scan Inventory** on the Inventory tab. Files under
   those roots go into the same inventory but are marked `source_kind='plex'`
   (*Mark Plex rows curated*), and they carry the stream detail the comparison
   needs: codec profile and level, HDR tag, pixel format, and one entry per audio
   and subtitle track with its language and whether a player would pick it by
   default. Expect the scan to be probe-bound: the 57,987-file Plex library here
   took 155 minutes for the whole scan (0.14 s per file, including the one-time
    re-probe of rows written by an earlier scan), and a scan afterwards that finds
    nothing changed takes a minute.
3. **Plex → Compare with Plex** (or `--cli plex`). It pairs each uncurated row
   with the curated copy of the same title - same show/season/episode, or same
   title and year - scores both copies and writes a report. Nothing is moved, in
   either mode; there is no apply path for this job.

What "better" means here is the preferences you would state out loud, each one a
checkbox:

- **H.264 High profile at level 4.1** is the encode this library standardizes on.
  It is not weighed against the other rules: if one copy is that encode and the
  other is not H.264 at all, that decides the pair. A 1080p HEVC copy with better
  subtitles still loses.
- **Size**: 1080p for movies, 720p for TV (both editable). Exact target beats
  above target, beats a little below, beats well below.
- **Audio**: a track in `preferred_languages` is preferred, and so is having that
  track be the one a player selects by default.
- **Subtitles**: preferred-language subtitle tracks are preferred. A copy with no
  subtitle tracks at all is *not* penalized when its default audio is already a
  language you watch - most store-bought m4v is in exactly that shape - and is
  penalized when it is not.
- **Anime** gets the extra rules: a second English subtitle track for on-screen
  signs and songs is wanted, and the subtitle that switches itself on should be
  the dialogue track when the audio is the original language, or the signs/songs
  track when the audio is an English dub. A title counts as anime only when the
  file says so (Japanese/Chinese/Korean audio, a CJK title, or an Anime folder);
  TMDB's *Animation* genre alone does not trigger those rules, which is why a
  Charlie Brown special is not scored as if it were anime. TMDB answers are
  cached in `tmdb_genre_cache` so a second run costs nothing.

Two things the rules deliberately do not score:

- **Colour.** Whether a conversion threw away HDR, or introduced banding while
  "standardising" it, is something only a viewer can judge. When the two copies
  differ in HDR tag or pixel format the report says `check by eye: ...` and
  leaves the decision there.
- **Which file to keep on disk.** This job reports; it never plans a move. The
  duplicates job is the one that quarantines copies, and it leaves curated files
  alone unless *Jobs may move Plex rows* is switched on.

A measured dry run against this library (57,987 curated files scanned, of which
57,159 parsed; 9,601 uncurated files):

```
[PLEX] 57159 curated row(s) of 66296 considered.
[PLEX] 422 title(s) exist on both sides.
[PLEX] 12 Angry Men (MOVIE 12 Angry Men / 1957): keep Plex - Plex 159.0 vs new 131.0
422 title(s) compared: Plex copy better in 256, uncurated copy better in 140,
identical 0, tied 26 (0 re-probed). Nothing was moved.
```

The report is `data\reports\plex_compare_comparison_<stamp>.csv` (and `.json`),
one row per title: both paths, both video encodes, both audio and subtitle track
lists, both scores, the verdict and the notes that made it differ. Of those 422
pairs, 93 were decided by the H.264 High 4.1 rule and 83 carry a
"check by eye" colour note. The verdicts are only as good as the pairing: a title
that the parser could not read on one side simply does not appear, so scanning
and parsing the uncurated files first is what makes the report complete.

## Files that hold two episodes in one file

Some releases are not one episode per file. `SuperKitties.S01E29E30.Cat.Tree.Caper.-.
Showstopper.1080p.DSNP.WEB-DL.DDP5.1.H.264-LAZY.mkv` is one file with two episodes
in it: the show's intro, episode 29, a bumper, episode 30, credit bumpers. A release
label that spells two episode numbers - `E29E30`, `E01-E02`, `E01.E02`, three with
`E01-E03` - is how these files say what they are.

They are the one thing the TV job cannot file. Read as a normal file that name is
just episode 29, so the job would rename it after episode 29 and the second episode
would be invisible: not in the library, not in the counts, and the file named as
though it were something it is not. So when *Split files to tab* is on (it is), the
TV job leaves such a file where it is and says how many it left. The **Split Files**
tab deals with them.

**What the tab does.** Name **Detect Split Files** and the job crawls the folders in
**Split-encode folders** under **File > Settings > Encoding** (it has the same list
editor as the two drive lists). For every file whose name spells two or three
episodes it works out, in seconds, which part of the file each episode is, and plans
one output file per episode:

```
S05E02-E03 One Crazy Summoner Guess What's Coming To Dinner.mkv   22:54  2 parts
  cut points   32.00, 654.58, 1336.67      part lengths  622.6, 682.1     ok
```

Those cut points mean: the show's intro ends at 32 s, the two episodes meet at
654.58 s, and the episode content ends at 1336.67 s - the last 38 seconds are credit
bumpers, left out of both outputs. The numbers come from the file itself, from
ffmpeg looking for the black frames that separate one episode from the next; the
scan covers the first four minutes, the middle four and the last four, plus a scan
of the whole file when it is short.

**The plan is kept.** Unlike the other report tabs, what this one finds is written
to the program's own tables, so opening the tab the next day still shows what is
waiting. The grid has two views of the same plan: one row per source file (above),
or one row per planned episode file with **Show each episode** -

```
S05E02  1  One Crazy Summoner          32.00 → 654.58   622.6 s
        The Grim Adventures of Billy and Mandy S05 - Output\The Grim Adventures of
        Billy and Mandy S05\The.Grim.Adventures.of.Billy.&.Mandy.S05E02-One.Crazy.
        Summoner.mp4                                                    planned
```

**Making the files: Encode Episodes.** Once a plan is staged, **Encode Episodes** runs
the encoder over it - HandBrakeCLI, using one of the presets from your own HandBrake
GUI (**TV Encode preset** under **File > Settings > Encoding**, `BHP-720p` by
default). The same dialog holds a **Movie Encode preset** as well (`BHP-1080p`): it is
edited and stored now, for the day the encode pass tells a movie part from an episode
part, and nothing encodes with it today. The encoder is already
installed here at `C:\Program Files\HandBrake\HandBrakeCLI.exe` - the official CLI build
of the same 1.11.2 as the HandBrake GUI - so **HandBrakeCLI folder** can stay empty and
the program finds it. Leave *Dry run* on the first time and it answers the two questions
worth asking before an afternoon of encoding: how many files, and how many minutes of
media.

```
2 episode file(s) staged, 2 would be encoded (4 minutes of media). Dry run: nothing
encoded. Report: split_encode_encode_plan_2026-12-17_10-07-18.csv
```

Switch *Dry run* off and it encodes. Each output is written as `<name>.part.mp4`
first, measured with ffprobe, and only renamed to its planned name if the length
matches what the plan asked for - so an interrupted run leaves a `.part.mp4` beside
the finished files rather than a half-episode wearing a real name, and the next run
finishes that part instead of encoding it again. The grid then shows the run's own
report, which **Show encode run** brings back afterwards:

```
episode  part  start    stop      length  output file                     status  encode
S01E29   1     24.500   152.500   128.000 Sample Show.S01E01.mp4          done    4s
S01E02   2     152.500  283.500   131.000 Sample Show.S01E02.mp4          done    4s
```

`done` means the encoder ran **and** the output's length was checked against the
plan. The other statuses, and what happens to the file:

| Status | What it means |
|---|---|
| `done` | encoded, measured, published under the planned name. `already on disk` in the notes means the file was there already and nothing was re-encoded |
| `failed` | the encoder stopped, ran out of time, wrote nothing, or wrote something whose length does not match the plan. The bad part file is deleted; the chunk's log under `<data>\logs\split_encode\` has the encoder's own words, starting with the command that was run |
| `skipped` | its cut points are estimated and *Encode estimated cuts* is off, so the row waits for a look rather than for an encoder |
| `cancelled` | you pressed Cancel while it was encoding, or it never got reached. Its part file stays where it is for the next run to check and publish |

A batch that runs for hours on a network share assumes trouble: a folder that cannot
be created waits up to 15 minutes for the share to answer, a rename that a locked
file refuses is tried eight times, and the batch goes over its failures again
(*Retry passes*, 3 by default) after a pause. **Cancel** stops the encode that is
running within a couple of seconds instead of waiting for it to finish; everything
still queued keeps its place, so the next run starts there.

**Flagged rows are not encoded by default.** A `flag` source means its seam was
estimated rather than measured, and an estimate can sit a few seconds inside an
episode. Those chunks report `skipped` until you either improve the plan (point
*Scan window (s)* or *Black pixels (%)* at the fade, or check the file by eye) or
switch on *Encode estimated cuts* and accept the risk.

**The source is never touched.** No split file is renamed, moved or re-written by
this job: the outputs are new files. So an encode you do not like can simply be
deleted and re-run, and if something else filed the outputs into the library
meanwhile, the plan still reads `done`.

Nothing is written to the library by this job: **Detect Split Files** plans, **Encode
Episodes** writes the output folder, and moving those finished files into the library
is still the TV job's (or your) decision.

**What can go wrong, and what it says.** A cut point is a guess about a picture, so
the tab never hides one. A row whose status is `flag` needs a look, and its notes
say what was guessed and why:

| Note | What it means |
|---|---|
| `no blacks found in the scanned windows` + `even split at the runtime proportions` | no black frame anywhere in the scanned windows was black enough to be a cut, so the file is cut where the episode lengths say the meeting point should be. Most streaming-service kids masters (SuperKitties, Paw Patrol, Daniel Tiger, Spidey, PJ Masks) cut on a soft fade or not at all. Usually within a few seconds; watch the seam once |
| `content taken from file start` | nothing that looks like an intro was found at the front, so part 1 keeps whatever is there rather than cutting something that might be the show |
| `content taken to file end` | same at the back: the credits stay in the last part |
| `intro found by soft scan` / `end found by soft scan` / `seams found by soft fade scan` | the first look (only truly black frames) found nothing, so those points came from a second, looser look for a fade to near-black |
| `credits edge dropped: too close to the intro black` | the only black in the tail window sat so close behind the intro that no episode could fit between them, so it is treated as an internal seam instead of the credits and the part runs to the end of the file. Common on a file under eight minutes: the intro search reaches 260 s into the file and the tail search starts 250 s before the end, so they overlap |
| `intro edge dropped: too close to the credits black` | the same collision the other way round - the front of the file is kept |
| `one black is both the first and the last: cut there` | the file has exactly one black gap and both searches found it. One gap is one seam, so the cut is made through its middle and both ends of the file are kept |
| `part 2 off proportion` | the parts are a long way from the lengths the episode list implies, so one of the numbers is probably wrong |
| `part lengths differ a lot: 622,1275` | two episodes of very unlike length - usually a real problem with the plan rather than with the show |
| `no seam found, and estimated cuts are switched off` (status `error`) | you turned off *Estimated cuts allowed*, so this file has no plan at all |
| `content span too short to split: 148.0 s of content, 160 s needed for the edge padding at each end` (status `error`) | the file, or what is left of it between the intro and the credits, is shorter than the padding needs to place cuts. The message gives both numbers, which is what you change to see a plan anyway: *Scan window (s)*, *Black pixels (%)*, or the edge padding in the code's defaults |

The other thing that can differ from what the file's name says is the numbering, and
the tab follows TheTVDB rather than the release: a release labelled `S05E14E15`
whose titles are the ones TVDB lists as E15 and E16 is planned as **E15 and E16**,
with a note saying it was renumbered. That happens because release groups get the
numbering of a season wrong more often than not, while the episode *titles* they
print are usually right. If TVDB does not know the episode names, the output is
named from the release's own titles instead.

**Where the outputs go.** Beside the source, in a sibling folder named
`<the split folder> - Output`, with the source's path under that folder mirrored
inside it. One batch of encodes therefore sits next to the folder it came from, and a
re-run finds what it already made instead of making it again. Set **Split encode
output folder** in Settings to put them somewhere else instead; the relative path is still
mirrored.

One thing about that path is worth knowing: HandBrakeCLI cannot open a path longer
than about 260 characters, even though ffprobe reads the same file without complaint -
and a deep share folder full of long release names gets there easily. The job works
around it on its own: it shortens the paths it hands the encoder through a mapped
drive, reusing a mapping the machine already has and otherwise mapping the deepest
folder it can (`net use W: \\server\share`, a letter chosen from the ones Explorer
shows), then unmapping everything it mapped when the run finishes. A path that still
cannot be shortened is reported with its length in the note, because that is the one
thing you can do something about.

**Cost.** Reading a file is the slow part of the detect pass: about 20 seconds per file
for the three scan windows of a 1080p half-hour encode on a share. A folder of 24 split
files is a ten-minute run. A scan that runs out of its time (*Scan max*) says so in the
notes and falls back; it does not stop the run.

The encode pass is slower again, and deliberately so: `BHP-720p` is a two-pass x264
encode at the `slower` preset, several minutes per half-hour episode and roughly an
afternoon for a folder of 24 split files. That is what *Dry run* is for, and what the
resumable plan is for: an interrupted batch continues where it stopped, and a chunk
that is already `done` is never encoded twice.

## Using the CLI

Same engines, for scripting:

```
MediaOrganizer.exe --cli scan [--refresh]
MediaOrganizer.exe --cli cleanup
MediaOrganizer.exe --cli duplicates
MediaOrganizer.exe --cli tv
MediaOrganizer.exe --cli movies
MediaOrganizer.exe --cli review
MediaOrganizer.exe --cli apply
MediaOrganizer.exe --cli quarantine
MediaOrganizer.exe --cli plex       # compare uncurated files with the curated Plex copies
MediaOrganizer.exe --cli prune-rows # rows left behind by a source the config no longer names (needs the switch)
MediaOrganizer.exe --cli split      # files holding two or three episodes: cut points + one output planned per episode
MediaOrganizer.exe --cli split-encode # encode those planned episode files with HandBrakeCLI
MediaOrganizer.exe --cli plan [--script=tv] [--clear]
MediaOrganizer.exe --cli apply-plan [--script=cleanup]
MediaOrganizer.exe --cli exclude --action=QUARANTINE --path=Q:\Video\Thumbs.db
MediaOrganizer.exe --cli restore --action=QUARANTINE --path=Q:\Video\Thumbs.db
MediaOrganizer.exe --cli paths      # where the config, database, logs and reports are, and how many rows are in the database
```

Options: `--apply` (really move files), `--dry-run` (force plan-only),
`--no-review` (make the changes at once, skipping the review step - see
*Reviewing the changes before they happen*), `--refresh` (re-probe files already
in the database), `--debug` (verbose
logs). `--help` prints this list. Exit code 0 = success, 2 = job
failure, 3 = config/DB problem.

The last four commands are the review step: `plan` lists what is waiting and
what you excluded, `apply-plan` is what changes files, and `exclude` / `restore`
withdraw one change for good or put it back. `--script=` takes the short name
(`cleanup`, `duplicates`, `tv`, `movies`, `quarantine`). `--clear` throws the
waiting plan away without changing anything; your exclusions are kept.

## Reviewing the changes before they happen

A job run in apply mode no longer touches the library: it writes its plan report
and then **stages** the changes it wants to make. Look at them on the job's tab -
Cleanup, Duplicates, TV, Movies, Quarantine - and each row is one proposed
change: what kind, the file it acts on, where it would go, and why. Above the
grid a summary line counts what is waiting and how much data it is, a chip shows
each kind of change, and a bar shows how many bytes would land in each
destination folder.

**A dry run stages no plan.** It changes nothing, so there is nothing to release: what
the tab shows after one is that run's **report** - the same rows as the CSV and JSON in
`data\reports` - with the band above the grid saying the run reported those changes and
staged nothing, and telling you the switch to turn off to get them here as rows you can
withdraw and release one at a time. Plans an apply run already staged are untouched by
the switch: they stay listed, and **Dry run** is what disables the release buttons.

**The report and the staged plan are the same table on the Cleanup and Quarantine
tabs**, because both halves of those jobs are about the same list of files: **id |
file | size | media type | action | quarantine reason | to**, spelled the same way
before you press the button as after. The explanation of a row is one cell - the rule
that fired and what it saw - not a column that repeats itself, and `to` names the
reason folder the file will be filed under. On the **Duplicates**, **TV** and **Movies**
tabs the two tables are genuinely different things: a report row describes a duplicate
group or a whole series, a staged row describes one file change (`action | file | to |
why`). Both tables are kept, and the band says which one you are looking at -
*"The grid is the staged plan, one row per change; that job's report was one row per
duplicate group, not per file."* - so a header change is explained rather than left to
be noticed.

**A run that stopped with an error is described as an error.** The band then reads
*"The last run stopped with an error: it staged nothing."* with the failure itself
underneath - not advice to switch **Dry run** off, which would only send you back to
the button that just failed. If the run got as far as deciding some changes before it
stopped, the grid still lists what it had decided, and the band says so.

A plan of four thousand rows is only reviewable if you can move through it, so the
grid sorts on a click of its header: **file** walks the plan in path order, **to**
brings together everything that would land in one folder, **action** puts the
season-directory renames next to each other, **why** and **quarantine reason** group
the reasons. Click the
header again for the reverse order, and drag the header borders - or double-click
one - when a path is cut off. Rows beyond what fits get a scroll bar down the grid's
right edge: drag its thumb, click the track above or below it to page, or roll the
wheel. Sorting changes what you see, never what a release
would do: the check box still withdraws the change drawn on that row.

Then decide:

- **Release Selected** (or **Apply All** on the Dashboard) makes the change
  happen. One row at a time, or everything that is waiting; a release is what
  moves a file, and each one is written to the job log and the action history.
  A change that fails stays listed, in red, with the reason.
- The check box on a row, or **Exclude Selected**, withdraws the change. A
  withdrawn row is struck through, hidden until you turn **Show excluded** on,
  and is not proposed again by any later run of any job - it is a decision, not a
  temporary filter. Clear the check box to change your mind.
- A plan is per job: staging the Cleanup plan does not disturb the TV plan, and
  **Apply All** releases all of them, in the order the changes were planned (a
  season folder is renamed before the files inside it are moved).

**Dry run** still decides whether anything can be released at all: with it on,
the plan is still staged and reviewed, and the release buttons are disabled. The
one exception is the delete proposal, which is never released from a plan -
deletions stay on the Apply Decisions tab, where they have to be confirmed.

If you would rather have the old behaviour, **File > Settings > Job limits** has
**Review plan before applying**; switched off, an apply run makes the changes it just planned
(the CLI says `--no-review` for a single run). The plan is still written, so the
reports and logs say the same thing either way.

## Output files

Everything lands in the `data\` folder of the program's home
(`%APPDATA%\MediaOrganizer\data`, or `data_dir` if that is set - see *The
program's own files*):

- `media_inventory.db` — SQLite database (safe to delete; rescan rebuilds)
- `logs\<job>-<timestamp>.log` — one log per job run
- `logs\split_encode\<episode>-part<n>.log` — one per encoded episode file, starting
  with the HandBrakeCLI command line that was run: where to look when a chunk reads
  `failed`
- `reports\<plan>_<timestamp>.csv/.json` — machine-readable plans for
  cleanup/duplicates/tv/movies, the split-file plan (`split_detect_split_plan_*`) and
  the encode run (`split_encode_encode_plan_*`)
- `review_queue.json` / `.md` — files needing human attention
- `decisions.json` — you author this; `apply` executes it

## Safety model

- Dry run is the default everywhere.
- An apply run stages its changes first: nothing on disk moves until you release
  the row (or the whole plan) from a plan tab / the Dashboard / `--cli apply-plan`.
- A change you exclude is remembered: it is not proposed again by a later run,
  and it is only planned again if you restore it.
- Quarantine is a move to `quarantine_dir` with the reason in the
  database and the destination folder name — files are deleted only if
  you delete them yourself.
- Deletions are never part of a released plan; they wait on the Apply Decisions
  tab, where each one is confirmed.
- Every real move/copy is written to `actions_log` in the database.
- Name collisions never overwrite: the mover adds a suffix instead.
- The encode pass writes **new files only**: a split source is never renamed, moved or
  re-written, and an output is given its planned name only after `ffprobe` has confirmed
  its length against the plan (within `max(6 s, 3%)`). A part that fails that check is
  deleted.

## Troubleshooting

- **`TheTVDB login failed`** — key/PIN wrong or missing; keys come from
  env vars or `config_local.json`, not `config.json`.
- **The inventory looks empty** — the database is part of the home folder
  (`%APPDATA%\MediaOrganizer\data`), not the folder the exe was built into, so a
  new build sees the same library. Run `--cli paths`: it names the home, the
  database and how many rows are in it. A different `MEDIAORGANIZER_HOME` or
  `data_dir` is a different inventory, and the log line `Database: …` at startup
  says which one is open.
- **Nothing found on a drive** — `source_drives` entries must exist;
  trailing backslashes are trimmed automatically.
- **`HandBrakeCLI.exe was not found`** - the encode pass stops with that one message and
  touches nothing. The CLI build of HandBrake 1.11.2 is installed at
  `C:\Program Files\HandBrake\HandBrakeCLI.exe`, which is one of the places an empty
  **HandBrakeCLI folder** looks in, so this means that install has moved or gone: either
  put it back, or name the folder holding the exe you want (**File > Settings >
  Encoding**, and its `...` button picks a folder anywhere). The other places an empty
  row looks are `PATH` and `Program Files (x86)\HandBrake`. A named folder is the only
  place tried then - the message quotes the folder it could not use, and the job will not
  settle for a different build than the one you named. Clear the row to go back to the
  installed one. The Encoding dialog says the same thing before a batch starts: a folder
  that is missing, a folder that is really a file, and a folder with no
  `HandBrakeCLI.exe` in it each get their own red badge on that row.
- **An encode reads `failed` with no output** — the chunk's own log under
  `data\logs\split_encode\` has the encoder's words, and the first lines are the command
  that was run, so the same command can be tried by hand. A part whose length does not
  match the plan is deleted rather than published, which is what catches an encoder that
  ignored the range arguments and re-encoded the whole file.
- **A cancelled encode leaves a `<name>.part.mp4` in the output folder** — that is
  deliberate. The next run measures it, and if its length matches the plan it is renamed
  into place rather than encoded again.
- **The encoder says `unrecognized file type` or `0 valid titles`** on a file ffprobe
  reads happily — the path is past the 260 characters that tool handles. The job maps a
  drive letter to shorten it and reports the length in the note when it cannot; the
  message says so.
- **Very long paths** — the tool auto-prefixes `\\?\` when a path exceeds
  the limit; set `max_path_length` higher (e.g. 1024) if your
  destinations allow it.
- **Wrong title guesses** - add the file to the review workflow:
  run Review, fix the source name, rescan that file with `--refresh`.
- **`[PATH]` lines in the log** - the run found a library written more than one
  way. `A source root names a folder that is already crawled` means two roots point
  at one folder, and only the first is crawled; `One file was inventoried under two
  spellings` means an older row was describing the same file as another one, and the
  row with less state was deleted; `Inventory keyed to one spelling: N row(s)
  re-written` is the one-time re-keying of stored paths to the way they are crawled
  now. All of it stops if **Canonical share paths** is switched off.
