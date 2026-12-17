# Data Model

The reference store is SQLite (`data/media_inventory.db`); any local
relational store satisfying the same DDL works for a port. All text is
UTF-8 in storage; the engine maps to wide strings in memory.

## `media_files`

| Column | Type | Notes |
|---|---|---|
| `id` | INTEGER PK AUTOINCREMENT | stable inventory id (used by `decisions.json`) |
| `drive_root` | TEXT | the `source_drives` entry this file was found under |
| `file_path` | TEXT UNIQUE | absolute path |
| `file_size` | INTEGER | bytes |
| `file_mtime` | REAL | unix seconds |
| `media_type` | TEXT | `TV` \| `MOVIE` \| `UNKNOWN` |
| `parsed_title` | TEXT | from filename parse |
| `season`, `episode`, `year` | INTEGER | nullable |
| `video_height` | INTEGER | px, from ffprobe |
| `bitrate` | INTEGER | bits/s overall |
| `duration` | REAL | seconds |
| `video_codec` | TEXT | |
| `audio_langs` | TEXT | comma-joined ISO codes |
| `sub_langs` | TEXT | comma-joined ISO codes |
| `quality_score` | REAL | see core-algorithms |
| `quick_hash` | TEXT | SHA-256 hex of full file (computed during scan for probed files ≥ `min_valid_file_size`) |
| `parse_source` | TEXT | `RULE` \| `LLM` \| `LLM-CACHE` \| `NONE` |
| `parse_confidence` | REAL | 0..1 |
| `tvdb_id`, `tmdb_id` | INTEGER | API ids once looked up |
| `official_name` | TEXT | series/movie title from API |
| `official_year` | INTEGER | |
| `episode_name` | TEXT | episode title from TVDB |
| `status` | TEXT | see lifecycle below; default `SCANNED` |
| `target_path` | TEXT | planned destination once planned |
| `quarantine_reason` | TEXT | one of configured reasons |
| `review_reason` | TEXT | why it is in the review queue |
| `source_kind` | TEXT | `source` \| `plex`: which drive list the scan found it under, so the curated library can be told apart from the files still to organize. Once a path is recorded as `plex` it stays `plex` |
| `video_profile` | TEXT | codec profile from ffprobe (`High`, `Main 10`, …); `-` when probed and none was reported |
| `video_level` | INTEGER | ffprobe's raw level number (h264 `41` = 4.1, hevc `120` = 4.0) |
| `video_hdr` | TEXT | `HDR10` \| `HLG` \| `BT2020` \| empty for standard colour |
| `audio_tracks` | TEXT | `lang\|codec\|default;…` per audio stream (see `Ffprobe.h`) |
| `sub_tracks` | TEXT | `lang\|title\|default\|forced;…` per subtitle stream |
| `video_pix_fmt` | TEXT | `yuv420p` (8-bit), `yuv420p10le` (10-bit), … |
| `updated_at` | TEXT | ISO-8601 local |

Indexes on `status`, `media_type`, `file_path`, `source_kind`.

The seven columns above arrived with 0.5.0. `initSchema()` adds any missing
column by comparing against `PRAGMA table_info`, so an inventory written by an
older build upgrades in place on first open - no version counter, and existing
rows keep their data with `source_kind` filled in as `source`.

## Status lifecycle

```
SCANNED ──parse ok──> PARSED ──plan──> PLANNED ──apply──> MOVED
   │                    │
   └─parse fail─> NEEDS_REVIEW        (any) ──quarantine──> QUARANTINED
                        │ planned-but-failed ────────────> FAILED
                        └─user decision applied─────────> RESOLVED
```

## Caches

- `llm_cache(filename PK, result_json, created_at)` — LLM parse
  results; failed parse caches `{}`.
- `tvdb_ep_cache(episode_id PK, eng_name, created_at)`
- `tvdb_series_eng_cache(series_id PK, eng_name, eng_aliases, created_at)`
  — `eng_aliases` is a JSON array string.

## `actions_log` (append-only audit)

`(id, timestamp, script, mode, action, file_path, detail, success)`
where `script` is the job name, `mode` is `DRY_RUN`/`APPLY`, `action` is
`move`/`copy`/`quarantine`/`delete`/`mkdir`/`rename` (plus `*_FAILED` variants for
what went wrong), `detail` carries
source→target or reason. Two actions change no file at all: `DROP_ROW` is the
prune job forgetting one inventory row (`detail` names the root that made it
stale), and `REPORT` records that a run wrote a list without deleting anything.
DRY_RUN actions are logged too, with
`success=1`, so plans are diffable across runs.

## `plan_actions` (staged proposals, 0.8)

One row per proposed file-system change, written by a planning job in apply mode
and executed only when it is released (workflows §Review before applying):

| Column | Notes |
|---|---|
| `id` | INTEGER PK AUTOINCREMENT; release order follows it, so a season rename precedes the moves that depend on it |
| `script` | the job that proposed it (`cleanup_unnecessary`, `find_duplicates`, `organize_tv`, `organize_movies`, `quarantine_low_quality`, `apply_decisions`) |
| `action` | `MOVE` \| `QUARANTINE` \| `RENAME_DIR` \| `DELETE_FILE` |
| `source_path` | the file or directory the change acts on |
| `file_id` | `media_files.id`, 0 when the change has no inventory row |
| `bytes` | size of that file, for the summary counts |
| `dest_dir`, `new_name` | where it goes (`RENAME_DIR` stores the directory's new full path in `dest_dir`) |
| `reason`, `group_key` | why, plus a job-specific key (quarantine reason folder, duplicate group) |
| `media_type` | `TV` \| `MOVIE` \| `UNKNOWN` as the job classified the file (0.19). The quarantine mover needs it to name the destination folder, and the GUI needs it to show the same row the job's report showed |
| `finding` | the sentence the job's rule produced for this file - which rule fired and what it saw (0.19), i.e. the report's `quarantine_reason` cell, kept so the staged plan can repeat it |
| `status` | `pending` \| `done` \| `failed` |
| `detail` | what went wrong, for a failed row |
| `staged_at`, `applied_at` | ISO-8601 local |
| `fields_json` | JSON object of `media_files` column → value that this change decided (e.g. `{"official_name": …, "season": 1}`), written back through an allow-list when the row is released |

`replacePlanActions(script, …)` rewrites one job's plan: the rows for that script
are dropped and the new ones inserted, except that a row already `done` for the
same `(action, source_path)` stays `done` - a released change is not put back on
the waiting list - and a row matching an exclusion is dropped. Released rows are
deleted from `plan_actions` when they succeed; failures keep their row with
`detail`. Indexes: `(script, status)`, `(source_path)`.

The 0.19 pair (`media_type`, `finding`) is added by the same one-column-per-step
`ALTER TABLE … ADD COLUMN` path the other additions use: an existing database
opens unchanged and gains the two columns as empty text, which is how the GUI
tells a plan staged before 0.19 from one that carries them. `PlanAction` reads
them by position through `kPlanActionColumns`, the one list the INSERT, the
SELECT and `readPlanActions` all follow, so a new column is one entry there
rather than three edits that can disagree.

## `plan_exclusions` (durable, 0.8)

`(action, source_path, script, note, created_at)` with
`PRIMARY KEY (action, source_path)`. The user withdrew this change, so a planning
pass must not stage it - in any job, which is why the key has no `script`.
Exclusions outlive every plan: `--cli restore` (or clearing the row's check box)
is what removes one.

## `split_sources` (0.17)

One row per file the Split Files job read that holds two or three episodes - the
plan, in the order it is read: the source path is the key, so a re-run updates the
same row.

| Column | Meaning |
|---|---|
| `source_path` | TEXT PK - the file holding several episodes |
| `file_id` | `media_files.id` when the inventory happens to know the file, 0 when it does not (a `split_roots` folder is not a source drive, so most rows have 0) |
| `series_query`, `prefix`, `year` | what the name said: the series to ask TVDB about (year removed), the release prefix the output names are built from, and the year when one sat inside the prefix |
| `tvdb_series`, `tvdb_id` | the series TVDB was resolved to, as `name#id` - a key into `tvdb_cache`, and proof the lookup happened |
| `out_dir` | where this file's episode files go |
| `season`, `ep_first`, `ep_last`, `parts` | what the name claimed, after any TVDB renumbering |
| `duration` | ffprobe seconds |
| `bounds` | the cut points as text: `parts + 1` times, two decimals, the start of part 1, each seam, the end of the last part |
| `lengths` | the part lengths as text, same order |
| `detect_status` | `ok` (every seam came from the file), `flag` (the plan needs a look: estimated or something odd) or `error` (nothing could be planned) |
| `notes` | the reasons, `;`-joined: where each number came from and what looks wrong |
| `planned_at`, `updated_at` | ISO-8601 local |

## `split_chunks` (0.17)

One row per **planned output file**, which is what an encode pass picks up and what
resumes after an interrupted one.

| Column | Meaning |
|---|---|
| `id` | INTEGER PK AUTOINCREMENT |
| `source_path`, `which` | the source file and which part of it this is (1-based); `UNIQUE (source_path, which)` |
| `season`, `episode`, `title`, `name_from` | the episode this part is (`TVDB` or `filename` for where the title came from) |
| `out_path` | the file planned for it, already made unique |
| `status` | `planned` \| `done` \| `failed` \| `skipped` \| `cancelled` - as the encode pass left it. `done` means encoded **and** measured, or already on disk and believed; `skipped` is a flagged cut with *Encode estimated cuts* off; `cancelled` was stopped by Cancel or never reached |
| `note`, `log_path` | what was estimated or went wrong; the chunk's own encode log (`<data>/logs/split_encode/<episode>-part<n>.log`, whose first line is the command that was run) |
| `start_sec`, `stop_sec`, `length_sec` | the part's place in the source file, seconds |
| `measured` | the length the output actually has, once measured (`NULL` until then) - the number that decided `done` |
| `encode_seconds` | how long an encode of it took |
| `planned_at`, `updated_at` | ISO-8601 local |

`replaceSplitChunks` rewrites one source's whole list, but **keeps rows already
`done`** - matched first by `which`, then by `out_path`, because a TVDB renumbering
changes which episode a part is without changing the file it writes. A chunk whose
planned output is already on disk (≥ 20 MB, and `ffprobe` within 3 s of the planned
length) is recorded as `done` without being made again.

`setSplitChunkOutcome` is how the encode pass writes a result back: status, note, log
path, measured length and encode seconds, each written only when the pass has a value
for it (`encode_seconds = CASE WHEN ? = 0 THEN encode_seconds ELSE ? END`), so a
re-run that only measures an existing file does not erase the time the original encode
took. This is what makes the plan resumable across a restart: the encode pass selects
the rows that are not `done` out of this table, so a batch that stopped halfway - or a
program that was closed - continues where it stopped and a finished plan costs one
query.

## Output files (under `data/`)

- `logs/<script>-<YYYY-MM-DD_HH-MM-SS-ffffff>.log` — one per job run;
  line format `YYYY-MM-DD HH:MM:SS [LEVEL] message`.
- `logs/split_encode/<episode>-part<n>.log` — one per encoded episode file
  (`split_encode` runs); first line `REM <command line>`, then the encoder's own
  output.
- `reports/<script>_<kind>_<timestamp>.csv` and `.json` — the plan
  table of the run (columns per job, see workflows).
- `review_queue.json` / `review_queue.md` — generated by the review
  job (id, path, size, type, title, S/E/Y, parse source, reason).
- `decisions.json` — input for apply (below).

## `decisions.json`

Top-level object with a `"decisions"` array (a bare array is also
accepted). Each element:

| Field | Meaning |
|---|---|
| `id` | `media_files.id` (required) |
| `action` | `rename` \| `move` \| `quarantine` \| `delete` \| `keep` (required) |
| `new_title`, `season`, `episode`, `year`, `media_type` | overrides used to derive the new name |
| `target_path` | explicit destination for `move` |
| `quarantine_reason` | for `quarantine` |
| `confirm` | must be `true` for `delete` to execute |
| `note` | free text, logged |

Derived names: TV → `Title S01E02.ext`; MOVIE → `Title (2010).ext`;
otherwise `Title.ext`; then sanitized. `keep` marks the row `RESOLVED`.
