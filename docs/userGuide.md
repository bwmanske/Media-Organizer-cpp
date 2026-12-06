# User Guide

## What it does

Media Organizer inventories the video files on your drives, identifies
what each one is (TV episode vs. movie, show/season/episode, movie
title/year), quarantines junk and duplicates, and renames/moves the rest
into a clean library layout. Everything plans in **dry run** first;
nothing moves until you explicitly apply.

## Getting started

1. Build (or copy) `MediaOrganizer.exe`. Runtime data lives next to the
   executable in `data\` (database, logs, reports, review queue).
2. Copy `config.example.json` to `config.json` **next to the exe** and
   edit at least:
   - `source_drives` — folders to crawl
   - `tv_destination_root`, `movie_destination_root`, `quarantine_dir`
3. API keys (optional but recommended). The GUI never writes keys to
   `config.json`. Provide them either way, environment variables win:
   - environment: `TVDB_API_KEY`, `TVDB_PIN`, `TMDB_API_KEY`,
     `OPENROUTER_API_KEY`
   - or `config_local.json` next to the exe (git-ignored)
4. Make sure `ffprobe.exe` (from ffmpeg) is on `PATH`.

Without a TVDB key the TV job fails with a clear log line; without TMDB
the movie job still runs but unmatched files go to the review queue;
without an LLM key the fallback parser is simply skipped.

Turning the LLM fallback on does not require a full re-scan: the next
**Scan Inventory** pass re-parses the entries that never parsed
(reusing their stored probe data) and leaves everything else alone.

## Using the GUI

Start `MediaOrganizer.exe`. The tab strip picks a tab; each tab shows
its action buttons in the toolbar, its result table in the grid, and the
shared log + progress bar at the bottom. The **Dry run** checkbox is
global and persists immediately.

| Tab | Purpose |
|---|---|
| Dashboard | inventory summary counts by type/status; **Refresh** re-reads the database |
| Inventory | **Scan Inventory** crawls source drives (probe + parse); files unchanged since the last scan are skipped; grid lists every file |
| Cleanup | finds junk (`.tmp`, samples, `thumbs.db`, tiny files, fake extensions); grid lists each hit + reason |
| Duplicates | hashes files, groups exact duplicates and same-title/season/episode candidates; shows which copy is kept and why |
| TV | plans (and optionally applies) renames of parsed TV episodes using TVDB |
| Movies | plans/applies movie renames using TMDB |
| Review | regenerates `data\review_queue.json` / `.md` for files the parsers couldn't resolve — fix names or add manual entries |
| Apply | executes `data\decisions.json` (your manual decisions file) |
| Settings | edits `config.json` (paths, extensions, scoring weights, templates); secrets are not shown or saved here |

The **Source drives** field on Settings has a pencil button that opens a
drives editor: one folder per line, click a line to load it into the
"Current entry" box (Enter or **Update Entry** applies the change),
**Add New Entry** appends what you typed, **Add From Folder...** picks a
folder from the shell tree, **Move Up / Move Down** set scan order,
**Remove Entry** deletes the selected line. Duplicates are ignored.
**OK** rewrites the field (folders joined with `;`), **Cancel** discards;
press **Save Settings** afterwards to persist.

Recommended order after any change on disk: **Inventory → Cleanup →
Duplicates → TV → Movies**, reviewing each grid in dry-run mode, then
re-running with **Dry run** unchecked.

Cancel (toolbar) requests a stop at the next file boundary; the current
file finishes first.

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
```

Options: `--apply` (really move files), `--dry-run` (force plan-only),
`--refresh` (re-probe files already in the database), `--debug` (verbose
logs). `--help` prints this list. Exit code 0 = success, 2 = job
failure, 3 = config/DB problem.

## Output files

Everything lands under `data\` next to the exe:

- `media_inventory.db` — SQLite database (safe to delete; rescan rebuilds)
- `logs\<job>-<timestamp>.log` — one log per job run
- `reports\<plan>_<timestamp>.csv/.json` — machine-readable plans for
  cleanup/duplicates/tv/movies
- `review_queue.json` / `.md` — files needing human attention
- `decisions.json` — you author this; `apply` executes it

## Safety model

- Dry run is the default everywhere.
- Quarantine is a move to `quarantine_dir` with the reason in the
  database and the destination folder name — files are deleted only if
  you delete them yourself.
- Every real move/copy is written to `actions_log` in the database.
- Name collisions never overwrite: the mover adds a suffix instead.

## Troubleshooting

- **`TheTVDB login failed`** — key/PIN wrong or missing; keys come from
  env vars or `config_local.json`, not `config.json`.
- **Nothing found on a drive** — `source_drives` entries must exist;
  trailing backslashes are trimmed automatically.
- **Very long paths** — the tool auto-prefixes `\\?\` when a path exceeds
  the limit; set `max_path_length` higher (e.g. 1024) if your
  destinations allow it.
- **Wrong title guesses** — add the file to the review workflow:
  run Review, fix the source name, rescan that file with `--refresh`.
