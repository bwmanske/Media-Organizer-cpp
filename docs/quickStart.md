# Quick Start

Fifteen minutes from a clean checkout to a plan you can read, and an honest
answer to "what will this do to my files?". Every step below is the one the
program actually performs; nothing here changes a file until you say so.

## What you need

- Windows, x64. This is a Win32 program; there is no other port.
- `ffprobe.exe` (part of ffmpeg) on `PATH`. Without it no file can be probed,
  and every file looks broken. Check with `ffprobe -version` in a console.
- `ffmpeg.exe` too, if you want the Split Files job to find where one episode ends
  and the next begins: that scan reads frames, not metadata. Without it every cut
  point is estimated and flagged.
- `HandBrakeCLI.exe`, if you want those planned episode files actually encoded. The CLI
  build of HandBrake 1.11.2 is installed at
  `C:\Program Files\HandBrake\HandBrakeCLI.exe`, which the program finds on its own, so
  nothing needs setting up; a different build is pointed at from
  **File > Settings > Encoding** → **HandBrakeCLI folder** - and a folder set there is
  the only one tried, so the field
  chooses a build rather than covering a missing one. Without an encoder the encode pass
  stops with one message and writes nothing.
- To build: Visual Studio (Community is enough) with the *Desktop development
  with C++* workload, and CMake 3.21 or newer.
- Optional, and all of them genuinely optional: a TVDB v4 API key and PIN (the
  TV job needs them), a TMDB key (movie matching), an OpenRouter key (the name
  fallback for filenames the parser cannot read). Without them the program runs
  and puts what it could not resolve in the review queue.

## 1. Build

```
cmake -S . -B build
cmake --build build --config Debug
ctest --test-dir build -C Debug
```

The program is `build\Debug\MediaOrganizer.exe`. Everything it creates - the
SQLite database, logs, reports - lives in its own folder in your user profile,
`%APPDATA%\MediaOrganizer` (config and keys, plus a `data\` folder), and none of it
is in git. That is why a rebuild, or a second build in `build\Release`, still sees
the library you already inventoried. Deleting `data\media_inventory.db` is safe: the
next scan rebuilds it.

## 2. Configure once

Copy `config.example.json` to `config.json` **in `%APPDATA%\MediaOrganizer`** and
set the four paths that matter. If you already had a `config.json` beside an older
exe, the first run of this one copies it - and the old `data\` folder - into that
folder for you, and says so in the log. `MediaOrganizer.exe --cli paths` prints the
whole map, including how many rows the database it finds holds.

| key | what it is |
|---|---|
| `source_drives` | the folders that hold your unorganized videos (the inbox) |
| `tv_destination_root` | where TV shows should end up |
| `movie_destination_root` | where movies should end up |
| `quarantine_dir` | where files that will not organize are moved to |
| `data_dir` | optional: the folder for the database, logs and reports instead of `%APPDATA%\MediaOrganizer\data` |

The same settings live in the GUI under **File > Settings > Library paths**:
**Source drives**, **TV destination**, **Movies destination** and **Quarantine
folder** - a field holds several folders separated by `;`, and the **...** button
beside a drives row opens a list editor, so folders are added from the shell tree
rather than typed. That dialog's **OK** writes its own settings and nothing else;
**Cancel** writes nothing at all.

The **Data folder** row, under the two drive lists, is where the program keeps its
own files: the inventory database, the job logs, the reports and the queues. It shows
the folder in use (`%APPDATA%\MediaOrganizer\data` unless you change it); the status
line at the bottom and the **Open Data Folder** button name the same place, and the
`...` button beside the field picks a folder from the shell tree instead of making
you type it. Change it and the change takes effect the next time you start the
program, because the database and the log files are opened at startup - and nothing
is copied for you, so move `media_inventory.db` into the new folder first.

A source folder may live on another computer. Write it by machine name -
`\\Media-PC\Video\Inbox` - rather than by drive letter or IP address: letters
belong to one machine and addresses get reassigned, while the name does not
change. Whatever you type, the tool stores and compares one canonical spelling
(0.6.0), so the same library cannot be inventoried twice; **File > Settings > Job
limits** → **Canonical share paths** switches that off. See *A drive on another
computer* in the user guide.

Keys go in environment variables (`TVDB_API_KEY`, `TVDB_PIN`, `TMDB_API_KEY`,
`OPENROUTER_API_KEY`) or in a git-ignored `config_local.json` in that same folder.
The GUI deliberately never writes a key into `config.json`: the four keys are typed
into **File > Settings > Connections**, which stores them in that local file.

Then press **OK** in the dialog if you edited in the GUI - that is what stores the
page you were looking at.

## 3. Open it and look around

One window. Along the top: the menu - **File**, **UseCase**, **Help**, with the
settings dialogs under **File > Settings** - then the tabs, the job buttons for the
current tab, and a **Dry run** checkbox. Below: a grid with the job's plan and a log
panel. At the bottom a status line that always tells you where you stand:

```
Mode: DRY RUN (no writes)   Files: 9601   Last job: scan_inventory - Scan complete: ...
```

The **Dashboard** tab counts your inventory by type and status
(`TV / PARSED`, `MOVIE / NEEDS_REVIEW`, ...). Leave **Dry run** ticked for your
first pass through everything: in that mode each job writes a report and changes
nothing.

The grid answers to its header: **click a column header to sort by it, click it
again to reverse**, drag the border between two headers to widen a column, and
double-click a border to fit a column to its content. A column may be wider than the
window: hold its border at the right edge of the grid and the view scrolls with it,
and a bar along the bottom of the grid then moves the columns back - drag its thumb,
click the track beside it, or use a tilt wheel or **Shift** + wheel. The check column
keeps its own strip at the left while that happens: a column that has scrolled past
it is cut off there, so it never lands on top of the boxes. More rows than
fit get the same bar down the grid's right edge: drag its thumb, click the track
above or below it to page most of a screen, or roll the wheel. Each tab keeps
its own sort and its own widths, and the Dashboard's **TOTAL** row stays last however
the table is sorted. The line between the grid and the log is a handle too: **drag
it** to make the log taller or shorter, **double-click it** to go back to the
default. The sorts, the widths and the log height are saved in `config.json`, so the
window opens the way you left it.

## 4. Run the jobs in order

Each tab has one button. Click through them in this order, still in dry run:

1. **Inventory → Scan Inventory.** Crawls `source_drives`, asks ffprobe what
   each file is, reads the filename, fills the database. This is the slow one:
   it is probe-bound, measured at 0.14 s per file, so expect roughly 25 minutes
   for 10,000 files and considerably longer on a USB drive that has gone to
   sleep. A second scan costs seconds, because files whose size and modification
   time are unchanged are skipped; tick *Re-scan existing rows* to force a full
   re-probe.
2. **Cleanup → Clean Junk.** Junk extensions and junk filenames (`.tmp`,
   `Thumbs.db`), `SAMPLE` files, tiny media files, fake extensions - each hit
   listed with its reason.
3. **Duplicates → Find Duplicates.** Hashes files, groups exact duplicates and
   same-series/same-episode candidates, and shows which copy is kept and why.
4. **TV → Organize TV** and **Movies → Organize Movies.** The renames, using
   TVDB and TMDB.
5. **Review → Build Review Queue.** Everything the parsers could not resolve,
   in a file you can read and fix.
6. **Quarantine → Quarantine Files.** Files ffprobe cannot read (each confirmed
   by a second probe; a probe that runs out of the time the file's size and source
   allow names that file in the log and leaves it exactly where it is) and names
   that can never be worked out. Every row says which rule fired and what it
   saw - `Low-confidence parse: the name was read as "Big Bang" on a guess of 42%`,
   `Unrecognized format: the extension .rmvb is on the unrecognized-format list, so
   the scan never probed it` - and which folder it would be filed under. Two further
   categories - exotic containers, and audio in a language outside your
   `preferred_languages` - are off until you switch them on under
   **File > Settings > Quarantine rules**.
7. **Split Files → Detect Split Files** - only if some of your files hold two
   episodes in one file (`S01E29E30`). It crawls the folders listed under
   **File > Settings > Encoding** → **Split-encode folders** rather than the source
   drives, reads each
   of those files to find where one episode ends and the next begins, and lists one
   output file per episode, with the cut points in seconds. Reading media is the
   slow part (about 20 s per file), and this job writes no media: the source file
   stays exactly where it is. A file whose cut point could not be found is listed
   with a status of `flag` and the reason, not left out - and since 0.19.1 that
   includes the short ones: a five-minute file with one black gap is cut through the
   middle of that gap (and flagged), rather than reported as unplannable.
8. **Split Files → Encode Episodes** - the same tab's second button, and the only
   pass in the program that writes media. It runs HandBrakeCLI
   (**File > Settings > Encoding** → **HandBrakeCLI folder**, quality from your own
   HandBrake GUI preset in **Encode
   preset**) over the staged plan and writes one file per episode into the output
   folder. Dry run first: it answers how many files and how many minutes of media
   before you commit an afternoon to it. Nothing is published until `ffprobe` has
   confirmed the encode's length against the plan, and a chunk that is already `done`
   is never encoded again, so an interrupted batch just continues.

Each job fills its tab's grid with the plan and writes a CSV and JSON report of
the same thing. Reading those reports is the point of the dry run. From 0.8 the
grid on those tabs stays useful afterwards: it lists the changes the job wants to
make, one row each, and the strip above it counts them - see *6. Making it real*.

## 5. Where the output goes

Under the `data\` folder of the program's home - by default
`%APPDATA%\MediaOrganizer\data`, or whatever **Data folder** says under
**File > Settings > Library paths**. The
**Open Data Folder** button on the Dashboard opens it, and `--cli paths` prints the
whole map.

| path | what it is |
|---|---|
| `media_inventory.db` | the SQLite inventory; delete it to start over |
| `logs\<job>-<timestamp>.log` | one log per run; the first place to look when a job surprises you |
| `logs\split_encode\<episode>-part<n>.log` | one per encoded episode file, the encoder's own words after the command line it was given |
| `reports\<plan>_<timestamp>.csv`, `.json` | the plan: one row per file, what would happen to it |
| `review_queue.md` / `.json` | files that need your judgement |
| `decisions.json` | *you* write this; **Apply Decisions** executes it |

## 6. Making it real

Once the reports look right: untick **Dry run** (or pass `--apply` on the
command line) and run the job again. That still does not touch the library: an
apply run **stages** what it wants to change, and the job's tab then shows the
plan one row per change - on the Cleanup and Quarantine tabs, the file's id, path,
size, media type, the action, the rule's own sentence and the folder it would be
filed under; on the others, what kind, the file, where it would go, why - with a
count of what is waiting, how much data it is, and a bar of how much would land
in each destination folder. Nothing moves until you say so:

- **Release Selected** on the job's tab makes that one change happen; **Apply
  All** on the Dashboard releases everything waiting, in the order the changes
  were planned (a season folder is renamed before the files inside it move).
- The check box on a row, or **Exclude Selected**, withdraws the change: it is
  struck through, and no later run of any job proposes it again until you clear
  the check box. That is how you keep one file out of an otherwise good plan.
- A change that fails stays listed, in red, with the reason.

What protects you then:

- Nothing is deleted. Quarantine is a *move* into `quarantine_dir`, into a
  folder named after the reason. Deletions are never released from a plan; they
  wait on the **Apply Decisions** tab, where each one is confirmed.
- A name collision never overwrites: the mover adds a suffix.
- Every real move and copy is recorded in the `actions_log` table.
- **Quarantine Files** refuses an apply run that would move more than *Max share
  moved %* (default 25) of the inventory, in case a bad rule would clear a
  drive.
- With **Dry run** ticked the plan is still staged and reviewed, but no release
  is possible at all.

**File > Settings > Job limits** has **Review plan before applying**; switched off,
a job makes the changes it just planned, which is how it behaved before 0.8.

There is no undo button. Your safety net is the plan, the report and the
`actions_log`, so keep them.

## 7. The same thing without the GUI

`--cli` must be the **first** argument, otherwise the program opens the window
and it looks like a hang.

```
MediaOrganizer.exe --cli scan
MediaOrganizer.exe --cli cleanup
MediaOrganizer.exe --cli duplicates
MediaOrganizer.exe --cli tv
MediaOrganizer.exe --cli movies
MediaOrganizer.exe --cli review
MediaOrganizer.exe --cli quarantine
MediaOrganizer.exe --cli apply      # executes data\decisions.json
MediaOrganizer.exe --cli plex       # report only, see below
MediaOrganizer.exe --cli prune-rows # rows left behind by a source you removed (rows only)
MediaOrganizer.exe --cli split      # files holding two or three episodes: cut points, one output per episode
MediaOrganizer.exe --cli split-encode # encode the staged episode files with HandBrakeCLI
MediaOrganizer.exe --cli plan       # what is staged for review, and what you excluded
MediaOrganizer.exe --cli apply-plan # release it: this is what changes files
MediaOrganizer.exe --cli exclude --action=QUARANTINE --path=Q:\Video\Thumbs.db
MediaOrganizer.exe --cli restore --action=QUARANTINE --path=Q:\Video\Thumbs.db
MediaOrganizer.exe --cli paths      # where the config, database, logs and reports are
```

Options: `--dry-run` forces plan-only for one run, `--apply` overrides a
`dry_run: true` config, `--no-review` lets one apply run make its changes at
once, `--refresh` re-probes rows the scan already knows, `--debug` makes the
logging verbose. `--script=tv` limits `plan` / `apply-plan` to one job (short
names: `cleanup`, `duplicates`, `tv`, `movies`, `quarantine`), and
`--cli plan --clear` throws the waiting plan away without changing anything.

## 8. Optional: a library that is already organized

If part of your collection is already curated - the folders a Plex server
serves, say - add those roots under **File > Settings > Library paths** as
**Plex drives**. The scan
records which rows came from them, every organizing job leaves those files
alone, and **Plex → Compare with Plex** pairs each of your unorganized files
with the curated copy of the same title and says which one is the better copy -
encode, resolution, audio and subtitle tracks. That job is a report only; it
never moves anything. Expect the scan of a large curated library to be the
expensive part (57,987 files took 155 minutes here). The comparison over them
took 2.3 minutes the first time and 10 seconds on every run afterwards, because
the scan had already recorded everything the comparison reads.

## If something looks wrong

| symptom | cause |
|---|---|
| every file is called unusable, or the scan is oddly fast | ffprobe is not on `PATH` |
| the window opens when you meant to run a job | `--cli` has to be the first argument |
| `TheTVDB login failed` | key or PIN missing: environment or `config_local.json`, not `config.json` |
| a drive is silently empty | the `source_drives` entry must exist; check the spelling |
| the inventory is empty when it was full yesterday | the database belongs to `%APPDATA%\MediaOrganizer\data`, not the build folder - run `--cli paths` to see which file is open and how many rows it has; a `MEDIAORGANIZER_HOME` or `data_dir` left set points at a different inventory |
| many files land in the review queue | normal on a first run: fix the names, or add the LLM key, and scan again |
| a job moved files you did not expect | read the log in `data\logs\` and the report in `data\reports\`, then switch dry run back on |

For the details behind any of this: `docs/userGuide.md` (every switch),
`docs/engineEvaluation.md` (measured behaviour on a real library),
`specs/` (what the program is specified to do).
