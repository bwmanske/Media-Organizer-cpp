# Workflows (Jobs)

Shared context for every job: config, database, logger (line sink +
file), mode (`DRY_RUN`/`APPLY`), cancel flag, progress callback, and an
output `PlanTable` (columns + string rows) that the GUI renders and the
report writer serializes. Every job returns `(ok, summary)`.

In `DRY_RUN` no job creates, moves, renames, or deletes anything on
disk; it still writes plan reports and logs. In `APPLY` each file-level
change is recorded in `actions_log` and the database is updated.
Cancellation stops at the next file boundary.

## scan (inventory)

1. For each `source_drives` root: recursive walk; consider files whose
   extension ∈ video ∪ unrecognized media extensions.
2. Upsert row by path. Skip probe/parse when size+mtime unchanged and
   the row already has a useful parse (unless `--refresh`).
3. Unrecognized media extensions: store `UNKNOWN` + quarantine reason
   `Not a recognized file format`, no probe/hash.
4. ffprobe → metadata + quality score + SHA-256 (probed files only);
   probe failure sets quarantine reason `ffprobe error` (or
   `File Corrupt` when the probe error is not environmental);
   too-small media files set `File Corrupt`.
5. Parse pipeline (core-algorithms §1) → status
   `PARSED`/`NEEDS_REVIEW` (review reasons: `Unparseable filename`,
   `Low-confidence parse`), `parse_source`, confidence.
6. Summary: processed / skipped / per type+status counts.

Plan/report: per-file outcome lines; dashboard table is refreshed from
`media_files` GROUP BY media_type, status.

## cleanup (junk)

Crawl roots, classify with junk rules (core-algorithms §4); for hits
prefer a quarantine reason already stored by a previous scan.
Plan columns: `file_path, size, media_type, reason, action,
quarantine_reason`. APPLY: quarantine (reason `Unnecessary file`
unless overridden), then remove emptied source dirs.

## duplicates

Consider PARSED/PLANNED non-UNKNOWN rows on disk. Build groups
(core-algorithms §3). Plan columns: `group, key, keep, keep_score,
quarantine (pipe-joined paths), quarantine_count, media_type`.
APPLY: quarantine losers (reason `Duplicate`), failures marked `FAILED`.

## tv

1. Rows: TV + (`PARSED`/`PLANNED`, or `NEEDS_REVIEW` whose review reason this
   job can resolve — `No TVDB API key`, and with `tv_retry_unmatched` also the
   two metadata failures, which are otherwise never looked at twice).
2. Group by show + season. Skip incomplete seasons unless
   `organize_partial_seasons`.
3. TVDB: login (required — job fails loudly if credentials missing);
   series lookup with strict title match using cached English name +
   aliases; episode list for official episode names (`tvdb_ep_cache`).
4. Target season dir from `tv_season_dir_template` under
   `tv_destination_root/<Show>`; file names from
   `tv_episode_file_template` with official (or `unknown_episode_name`)
   episode titles. Already-organized files are recognized by the season
   dir regex and only renamed in place if needed. How strictly an existing
   season directory is recognized is `loose_season_dirs`: off, only this
   job's own `Show (2001) S02 E24` shape counts; on, folders with a missing
   year or episode count, a trailing `(complete)` note, a spelled-out
   `Season 2`, or trailing encode markers count too, so the season is
   renamed where it sits instead of rebuilt under `tv_destination_root`.
5. APPLY: mkdirs, moves (no-clobber suffixing), set `target_path`,
   `PLANNED → MOVED`, prune empty source dirs.

## movies

Rows: MOVIE + PARSED/PLANNED (or fixable NEEDS_REVIEW). TMDB search by
title/year, validate with strict match; unmatched → warning + review
queue. Target `movie_destination_root/<movie_dir_template>/` +
`movie_file_template`. APPLY as for TV.

## review (queue generation)

No disk changes. Dump all `NEEDS_REVIEW` rows to
`review_queue.json` (array of objects: id, path, size, type, title,
season, episode, year, parse_source, review_reason) and
`review_queue.md` (human table).

## apply (decisions)

Read `decisions.json` (data-model). For each decision: resolve the
inventory id, validate the action ∈ {rename, move, quarantine, delete,
keep}; `delete` additionally requires `confirm: true`. Execute with the
same safe file operations; update status (`RESOLVED` for keep/applied)
and log. Missing ids and invalid entries are skipped with warnings.

## quarantine (unusable, ambiguous, wrong language)

The only job that moves files *out* of the library without a metadata match.
Switch-driven (configuration §10), dry run by default:

1. Select candidates from the inventory: rows with a probe failure
   (`File Corrupt`, `ffprobe error`, or no probe data), optionally
   `Not a recognized file format`, `NEEDS_REVIEW` rows with review reason
   `Unparseable filename` and/or `Low-confidence parse`, and - off by default -
   rows whose stored stream languages show no preferred-language audio and no
   preferred-language subtitle. Finished rows (`MOVED`, `QUARANTINED`,
   `RESOLVED`) and anything already under the quarantine, destination or temp
   roots are skipped. The language check is a pure lookup of the `audio_langs` /
   `sub_langs` columns the scan wrote, so it costs no probing.
2. Re-probe the unusable ones (unless `verify_probe` is off). The file is only
   a candidate if ffprobe fails again *for a file reason*; a tool-side failure
   (missing/unrunnable ffprobe, timeout) aborts the run. A file that now
   probes cleanly stays where it is and its row is refreshed.
3. Plan columns: `id, file_path, size, media_type, reason, action,
   quarantine_reason, to`.
4. Guard rail: in apply mode, refuse the run when the plan exceeds
   `quarantine_max_share_percent` of the inventory. With the language rule on,
   this is the switch that matters most: on the reference library the rule alone
   plans 1,217 of 9,478 rows (12.8%), and its strict variants reach 24.6%.
5. Apply: move to `<quarantine_dir>\<TV|Movies|Other>\<reason>\<name>`, set
   status `QUARANTINED`, keep the reason, clear `review_reason`, and prune
   source directories that the move emptied.

## Recommended run order

scan → cleanup → duplicates → tv → movies → review → (human edits
decisions.json) → apply → quarantine. All first passes in dry run.
