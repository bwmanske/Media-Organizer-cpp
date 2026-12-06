# Version History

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
