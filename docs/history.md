# Version History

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
