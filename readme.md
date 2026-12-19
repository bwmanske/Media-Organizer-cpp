# Media Organizer (C++)

A Windows desktop tool that inventories, cleans, deduplicates, and
renames personal video libraries into a conventional TV/movie layout.
It is a C++17 port of a Python toolset, with the same database schema,
safety model, and workflows — plus a native Win32 + GDI+ interface and
a scriptable CLI.

- **Safe by default** — everything runs in dry-run mode; destructive
  steps plan, report (CSV + JSON), and require `dry_run: false` /
  `--apply` to act. Every real change is logged to an actions table.
- **Reviewed before it happens** — an apply run only *stages* what it wants to
  change: the Cleanup / Duplicates / TV / Movies / Quarantine tabs show one row
  per proposed change with a summary of how much data would move where, a row can
  be excluded for good, and nothing on disk changes until it is released - one at
  a time, or all of it from the Dashboard. A dry run cannot release anything, and
  a delete never leaves a plan. (Settings → Advanced can turn the review step off.)
- **Smart parsing** — rule-based release-name parser that derives the TV
  series name from the `Show - Episode` split and the folder chain
  (switchable under Settings → Advanced), optional LLM fallback
  (OpenAI-compatible), and a human review queue for everything else. The
  season/episode rules cover the spellings real names use: `S01E02`, `1x02`,
  `S01EP11`, a 4-digit season that is really the year that season first aired
  (`S1950E01`, how cartoon shorts get catalogued), an episode spelled out with no
  season word (`Show Episode 01`), a number between dashes
  (`Show - 07 - Episode Title`) or at the end of a name inside a season folder
  (`Assault Lily Bouquet 01`), and a movie type that comes from the folder
  (`Encode HD\The Lost Boys.mkv`) with the year left for TMDB to supply.
- **Real data** - ffprobe quality metadata, SHA-256 duplicate
  detection with quality-ranked keep decisions, TVDB v4 and TMDB
  lookups with persistent caches.
- **A file that holds two episodes** - a release labelled `S01E29E30` is one file with
  two episodes in it, which no organizing job can file as one episode without hiding the
  second. The **Split Files** tab recognizes those files, reads the media to find where
  one episode ends and the next begins (ffmpeg's `blackdetect`, a softer second pass for
  a fade that never reaches black, and the episode lengths from TVDB as a *share* of the
  file), plans one output file per episode beside the source, and then **makes them**:
  HandBrakeCLI, using a preset from your own HandBrake GUI, writing each output as a part
  file and publishing it only after `ffprobe` confirms its length against the plan. A cut
  point that had to be estimated is listed as `flag` with its reason, never hidden, and is
  not encoded until you say so; a batch that stops halfway resumes where it stopped.
- **Any folder, anywhere** - source and Plex roots may be local folders, mapped
  drives or shares on another machine (`\\server\share\Video`); files deeper than
  the platform's path limit are inventoried and organized like any other, and an
  offline share is reported and skipped instead of failing the run. A library has
  one name - the share under its machine's name - so the same folder written by
  address, by DNS-suffixed name or by a mapped drive letter is inventoried once
  rather than as copies of itself (switchable under Settings → Advanced).
- **A source you stop organizing** — every row remembers the root it was crawled
  from, so a share taken out of `source_drives` keeps being counted as the library
  and offered to Quarantine while no scan reaches it again. **Remove Rows for
  Missing Sources** (Inventory tab) lists those rows in a dry run and forgets them
  in an apply run - rows only, never files, each deletion logged - and is off until
  you switch it on under Settings → Advanced.
- **Quarantine** - a switch per category: files ffprobe cannot read (each
  confirmed by a second probe, each given the time its own size and source
  warrant; a file whose read never comes back is named in
  the log and left where it is, instead of taking the whole run down with it),
  files whose names could never be worked out,
  and - off by default, with its own switches - files whose audio is in a
  language outside your `preferred_languages` with no subtitle to fall back on,
  silent and no-dialogue titles excepted. All of it moves to reason folders under
  `quarantine_dir`, with an apply-time cap on how much of the library one run
  may move.
- **Curated vs uncurated** - a second source list (`plex_drives`) marks the
  folders an already-curated library lives in, keeps them out of the organizing
  jobs, and lets a report-only job compare every uncurated title against its
  curated copy: encode, resolution, audio and subtitle tracks (including the
  anime rules about signs/songs subtitles and which track is the default), with
  colour differences flagged for the eye rather than scored.
- **Native GUI** — single window, menu bar, dark theme, custom-drawn grid/log/
  progress, jobs on a worker thread. Grid headers are controls: click one to
  sort by that column (again to reverse), drag its border to resize,
  double-click the border to fit it to the content. A column can be wider than
  the window — the grid scrolls sideways for it (thumb along its bottom edge,
  track click, tilt wheel or **Shift** + wheel), so a long path reads in one
  piece, and a plan longer than the grid scrolls its rows the same way (thumb
  down its right edge, drag it or click the track beside it to page). The progress bar prints what
  it is counting - `Looking up series on TVDB  -  10.20%  -  311 of 3048
  complete` - and a tree crawl counts the files first so the percent is real.
  Sorts, column widths and
  the log pane's height (its divider drags) are remembered per tab in
   `config.json`, the Dashboard's **TOTAL** row stays last in any sort, and what was
   the Settings tab is now one dialog per subject under **File > Settings**, each as
   tall as its own page and scrolling when the page is longer than the screen, so
   every switch is reachable without a giant window.

## Build

Requires Visual Studio (Community is fine) with the "Desktop
development with C++" workload, and CMake ≥ 3.21.

```
cmake -S . -B build
cmake --build build --config Debug
ctest --test-dir build -C Debug        # unit tests
```

Open `build/MediaOrganizer.sln` in Visual Studio to debug.
`-DMO_BUILD_GUI=OFF` builds just the core library + tests.
Runtime requirements: `ffprobe.exe` (ffmpeg) on `PATH` for the scan,
`ffmpeg.exe` as well for the Split Files job, which reads a file's frames to find
where one episode ends and the next begins, and `HandBrakeCLI.exe` for the Encode
Episodes pass - the CLI build of the HandBrake release you already have, found in
`Program Files\HandBrake` or named by folder from **File > Settings > Encoding** →
**HandBrakeCLI folder**.

## Quick start

The full first-run walkthrough, including the GUI, is
[`docs/quickStart.md`](docs/quickStart.md). The short version:

1. Copy `config.example.json` → `config.json` in
   `%APPDATA%\MediaOrganizer` (the program creates the folder and copies an older
   `config.json` and `data\` folder into it on the first run) and edit your paths.
2. Set API keys as environment variables (`TVDB_API_KEY`, `TVDB_PIN`,
   `TMDB_API_KEY`, `OPENROUTER_API_KEY`) or put them in
   `config_local.json` (git-ignored). All integrations are optional
   except ffprobe; TVDB is needed for the TV job.
3. Launch `MediaOrganizer.exe`, or run jobs from the console:

```
MediaOrganizer.exe --cli scan
MediaOrganizer.exe --cli cleanup
MediaOrganizer.exe --cli duplicates
MediaOrganizer.exe --cli tv
MediaOrganizer.exe --cli movies
MediaOrganizer.exe --cli review
MediaOrganizer.exe --cli apply      # executes data\decisions.json
MediaOrganizer.exe --cli quarantine # unusable, unnameable (+ wrong-language, if switched on)
MediaOrganizer.exe --cli plex       # compare uncurated files with the curated copies (report only)
MediaOrganizer.exe --cli prune-rows # rows left by a source you removed (needs the Job limits switch; rows only)
MediaOrganizer.exe --cli split      # files holding two or three episodes: cut points + one output per episode
MediaOrganizer.exe --cli split-encode # encode those planned episode files with HandBrakeCLI
MediaOrganizer.exe --cli plan       # what the jobs staged for review, and what you excluded
MediaOrganizer.exe --cli apply-plan # release the staged changes: this is what moves files
MediaOrganizer.exe --cli paths      # where the config, database, logs and reports are
```

Add `--apply` to actually move files, `--dry-run` to force plan-only,
`--no-review` to skip the review step for one run, `--refresh` to re-probe,
`--debug` for verbose logs.

The program's own files — `config.json`, `config_local.json` and the `data\`
folder with the SQLite DB, logs, reports and review queue — live in
`%APPDATA%\MediaOrganizer`, so they belong to the user rather than to whichever
build folder the exe was started from. the **Data folder** row of the Library paths dialog
moves the working files, and `MEDIAORGANIZER_HOME` moves the whole home for a
scratch run. None of it is in git.

## Documentation

- `docs/quickStart.md` - fifteen minutes from checkout to a first plan
- `docs/userGuide.md` — how to use it
- `docs/implementation.md` — architecture and build internals
- `docs/tests.md` — test suite
- `docs/engineEvaluation.md` - measured behaviour on a real library (9,601
  unorganized files plus a 57,987-file curated Plex library, dry runs)
- `docs/history.md` - version history (current: **0.21.1**)
- `specs/` — platform-independent specifications (porting target)

## Repository layout

```
src/core/    portable engine (mo_core static library)
src/gui/     Win32 + GDI+ interface
src/main.cpp GUI + --cli entry point
tests/       unit tests (CTest)
assets/      the program's own artwork and the script that makes it
third_party/ SQLite amalgamation, nlohmann/json
Starter Files/  original Python scripts (reference)
```
