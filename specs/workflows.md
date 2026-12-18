# Workflows (Jobs)

Before any job runs, the program resolves where its own files are: the home
folder (`%APPDATA%\MediaOrganizer`, or `MEDIAORGANIZER_HOME`), the data folder
(`data_dir`, else `<home>\data`) and the anchors derived from it - database, logs,
reports, review queue, decisions file. `--cli paths` prints that map with the row
count of the database it opens. When the home folder has to be created and the
folder the executable runs from holds a `config.json`, that folder's config,
secrets and `data\` tree are copied in first (nothing there is deleted, and an
existing home is never refilled).

Shared context for every job: config, database, logger (line sink +
file), mode (`DRY_RUN`/`APPLY`), cancel flag, progress callback, and an
output `PlanTable` (columns + string rows) that the GUI renders and the
report writer serializes. Every job returns `(ok, summary)`.

In `DRY_RUN` no job creates, moves, renames, or deletes anything on
disk; it still writes plan reports and logs. In `APPLY` each file-level
change is recorded in `actions_log` and the database is updated.
Cancellation stops at the next file boundary.

## Review before applying (0.8)

An `APPLY` run of a planning job - `cleanup`, `duplicates`, `tv`, `movies`,
`quarantine` - no longer changes the library. It writes its plan report, then
**stages** one row per proposed change in `plan_actions`: `script`, `action`
(`MOVE` / `QUARANTINE` / `RENAME_DIR`), `source_path`, `dest_dir`, `new_name`,
`bytes`, `reason`, `group_key`, `status` (`pending` / `done` / `failed`),
`detail`, and `fields_json` - the `media_files` columns that change decided, so
the row can be written back the same way the job used to write it. A dry run
plans and stages nothing.

Nothing is on disk until a staged action is **released**:

- one row at a time from the GUI (**Release Selected**), or everything waiting
  from the Dashboard (**Apply All**) or `--cli apply-plan`;
- releases run in `plan_actions.id` order, so a season-directory rename happens
  before the moves that follow it, and later moves read the rebased inventory row
  (`rebasePaths` rewrites `file_path` and `drive_root` under the new prefix);
- a released row is deleted from `plan_actions` and its outcome goes to
  `actions_log`; a failed one stays, with `detail` explaining why;
- a staged `DELETE_FILE` is never released from a plan - a delete has to be
  confirmed on the Apply Decisions tab;
- releasing in `DRY_RUN` is refused, both per row and for the whole plan.

A row can be **excluded** instead, from the GUI (its check box, or **Exclude
Selected**) or `--cli exclude`. The exclusion is stored in `plan_exclusions`,
keyed by `(action, source_path)` and independent of the job that proposed it, so
it is durable: the change is dropped from every job's plan now, and no later run
proposes it again until `--cli restore` (or clearing the check box) removes it.

`review_planned_changes` (the Job limits dialog's **Review plan before applying**,
configuration §2) is the escape hatch: switched off, a job releases the plan it
just staged, which is the behaviour before 0.8. A dry run still writes nothing,
and a staged delete is still refused.

## scan (inventory)

0. Before any root is crawled, the roots are canonicalized and the stored rows are
   re-keyed to match (`normalize_paths`, configuration §5, overview NFR2c): a remote
   root written as a mapped drive letter becomes the share it points at, a numeric
   host becomes the name it resolves to, the host is lower-cased and its local DNS
   suffix dropped, a root naming a folder an earlier root already names is dropped,
   and a folder listed as both source and Plex is read as Plex. Stored paths are
   rewritten to that spelling, and rows that turn out to name one file twice are
   merged in favour of the row holding more state, each deletion logged.
1. For each `source_drives` root, then each `plex_drives` root: recursive walk;
   consider files whose extension ∈ video ∪ unrecognized media extensions. A root
   that cannot be reached — missing path, offline machine, wrong share name — is
   logged as a warning and skipped, never fatal.
   Rows found under the Plex roots are stored with `source_kind='plex'`
   (`plex_mark_curated`) — the same table, one extra column, so the curated
   library can be reported on without ever being organized (configuration §12).
   Plex rows are skipped by every other job unless `plex_allow_jobs`.
2. Upsert row by path. Skip probe/parse when size+mtime unchanged and
   the row already has a useful parse (unless `--refresh`). Size and mtime are
   read through the platform's long-path form, so a file whose path is deeper
   than the platform limit is inventoried like any other rather than skipped.
   With
   `plex_backfill_probe`, a row that predates the codec-profile and per-track
   language columns is probed once anyway so the `plex` job has something to
   score. A row whose path moves from a Plex root to a source root is re-stamped
   `source`; the other direction is sticky, because an organized file that lands
   back in the curated library is curated.
3. Unrecognized media extensions: store `UNKNOWN` + quarantine reason
   `Not a recognized file format`, no probe/hash.
4. ffprobe → metadata + quality score + SHA-256 (probed files only), plus the
   detail the `plex` job scores: video profile/level, HDR tag, pixel format, and
   one line per audio and subtitle track (`tag|language|default|title`);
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
Plan columns: `id, file_path, size, media_type, action, quarantine_reason, to`
— `core/ReportColumns.h`, the same seven the quarantine job writes and the same
seven the GUI shows before and after the button (gui §Grid). A hit with no
inventory row (a `.txt.tmp` the scan never looked at) leaves `id` blank.
`quarantine_reason` is `Junk file: ` followed by the classifier's own sentence
(`temp/partial/backup extension (.tmp)`, `media file smaller than 1024 bytes`,
…), so the one column says both which rule fired and what it saw; the earlier
`reason` column, which repeated it, is gone. `to` is the folder the move will
land in, `<quarantine_dir>\<type>\Unnecessary file`. One database lookup per hit
supplies the id, media type and stored reason, which is also what makes the
staged plan's rows look like the report's. APPLY: quarantine (reason
`Unnecessary file` unless overridden), then remove emptied source dirs.

## duplicates

Consider PARSED/PLANNED non-UNKNOWN rows on disk. Build groups
(core-algorithms §3). Plan columns: `group, key, keep, keep_score,
quarantine (pipe-joined paths), quarantine_count, media_type`.
APPLY: quarantine losers (reason `Duplicate`), failures marked `FAILED`.

## tv

1. Rows: TV + (`PARSED`/`PLANNED`, or `NEEDS_REVIEW` whose review reason this
   job can resolve - `No TVDB API key`, and with `tv_retry_unmatched` also the
   two metadata failures, which are otherwise never looked at twice). A row whose
   own name spells two episodes (`S01E29E30`) is left out while
   `split_recognize_multi` is on: filed as one episode it would be named after its
   first episode and the second one inside it would disappear from the library, so
   it belongs to the `split` job (see below) and the run says how many it left.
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
2. Re-probe the unusable ones (unless `verify_probe` is off), each probe given the
   time its size and source work out (`probe_local_mb_per_second` or
   `probe_share_mb_per_second`, floored at `probe_timeout_seconds`, see
   Configuration). The file is only a candidate if ffprobe fails again
   *for a file reason*. A tool-side failure (missing or unrunnable ffprobe)
   aborts the run; a probe that ran out of time, or whose output could not be
   read, says nothing about the file - it is named in the log with the allowance
   that ran out, counted, and left
   where it is while the rest of the run continues. A file that now probes
   cleanly stays where it is and its row is refreshed.
3. Plan columns: `id, file_path, size, media_type, action, quarantine_reason,
   to` (`core/ReportColumns.h`, shared with the junk crawl). `reason` is not a
   column of its own: the category and what the rule saw are one sentence in
   `quarantine_reason` - `<category>: <finding>`, e.g. `Probe failed: the file
   was probed again before moving and still could not be read (no video stream or
   zero duration (file corrupt?))`, `Unrecognized format: the extension .rmvb is
   on the unrecognized-format list, so the scan never probed it`, `Unparseable
   filename: the name gives no title and no season or episode to file this by`,
   `Low-confidence parse: the name was read as "Big Bang" on a guess of 42%`,
   `Wrong audio language: the audio is tagged [jpn], and neither the audio nor the
   subtitles (none) carry a preferred language`. A rule with nothing further to
   say still names itself, so the cell is never blank. The re-probe step refreshes
   the sentence when a second probe changes the verdict. That sentence, plus
   `media_type`, also travels into the staged `plan_actions` row
   (data-model §plan_actions), which is what lets the Quarantine tab show one table
   for both halves of the job instead of a report of seven columns beside a plan
   of four.
4. Guard rail: in apply mode, refuse the run when the plan exceeds
   `quarantine_max_share_percent` of the inventory. With the language rule on,
   this is the switch that matters most: on the reference library the rule alone
   plans 1,217 of 9,478 rows (12.8%), and its strict variants reach 24.6%.
5. Apply: move to `<quarantine_dir>\<TV|Movies|Other>\<reason>\<name>`, set
   status `QUARANTINED`, keep the reason, clear `review_reason`, and prune
   source directories that the move emptied.

## plex (which copy of a title is better)

Report-only: this job never moves or renames anything, in either mode. It answers
one question for every title that exists both in the curated Plex library
(`source_kind='plex'`) and among the uncurated files: which copy does this
library rather keep, according to the rules in configuration §12.

1. Select PARSED/PLANNED non-UNKNOWN rows of both kinds. If no Plex row exists,
   the job stops with the instruction to set `plex_drives` and scan.
2. Pair rows through the duplicates job's grouping (`TITLE+YEAR`, or
   `SHOW+SEASON+EPISODE`), keeping the best-ranked row of each group, and keep
   only groups that have one row from each side.
3. A side whose row has no codec profile / track languages (an inventory from an
   earlier version) is re-probed once, unless `plex_compare_probe` is off.
4. Decide what kind of title this is: anime from local evidence only (CJK audio,
   CJK title, or an "anime" folder segment); otherwise TMDB's genre list, cached
   in `tmdb_genre_cache`, may say "animation". Only *anime* triggers the
   signs/songs subtitle rules, so a Charlie Brown special is not scored as if it
   were anime.
5. Score each copy with the switches on: encode (H.264 High@4.1 best, HEVC
   second), height against `plex_movie_height` / `plex_tv_height`, preferred
   audio and which audio plays by default, preferred subtitles and which subtitle
   is default, and for anime the extra English signs/songs track plus the default
   rule that goes with the audio language. "H.264 High@4.1" is an override, not a
   weight: if one copy is that encode and the other is not H.264 at all, that
   decides the pair. A copy with no subtitle tracks is not penalized when its
   default audio is already a preferred language — most of the curated library is
   store-bought m4v in exactly that shape.
6. Verdict per title: `identical copy` (same quick hash), `keep Plex`,
   `keep uncurated`, or `tie`. `why` lists the notes that differ between the two
   sides, plus anything the rules deliberately do not score: an HDR tag or pixel
   format that differs is reported as "check by eye", because whether a
   conversion threw away colour or introduced banding is a judgement only a
   viewer makes.
7. Plan columns: `group, anime, plex_id, plex_path, plex_video, plex_audio,
   plex_subs, plex_score, new_id, new_path, new_video, new_audio, new_subs,
   new_score, verdict, why`; report `plex_compare_comparison_*.{csv,json}`.

## prune-rows (rows for a source the config no longer names)

Neither a planning job nor a file job: it deletes **inventory rows** and never
touches a file, so it stages nothing for review in either mode.

1. Needs `prune_missing_source_rows` (off). Switch off: the job fails with the
   instruction to change it, in both modes.
2. Known roots = `source_drives` + `plex_drives` + `tv_destination_root` +
   `movie_destination_root` + `quarantine_dir` + `tmp_work_dir`. Empty: the job
   fails, because with nothing configured every row would look stale.
3. Read every row's `id, file_path, drive_root, status, file_size`; a row is
   stale when the root it stores (its `drive_root`, or the parent folder of its
   path when none is stored) is neither inside a known root nor an ancestor of
   one - a config narrowed from `H:\Media` to `H:\Media\TV` keeps the wider rows.
   Path/root comparison is the quarantine job's (`pathUnderAny`). See
   [core-algorithms.md](core-algorithms.md) section 9.
4. Plan columns: `id, file_path, drive_root, status, size`; report
   `prune_stale_rows_stale_*.{csv,json}`, written in both modes. The log names
   each stale root with its row count and bytes.
5. DRY RUN: no row is deleted; one `actions_log` row (`REPORT`) records the run.
   APPLY: delete per stale id inside one transaction, each deletion logged as
   `DROP_ROW` with the root that made it stale; Cancel stops after the current
   row and the summary says how many are left. The plan table goes to the
   Inventory grid for display, it is not staged for review.

## split (files that hold two or three episodes)

Neither a planning job nor a file job: it reads media and writes the program's own plan
tables. No media file is created, moved or renamed - that is `split-encode`, below.

1. Crawls `split_roots` only (not `source_drives`): a split-file folder is not a source,
   because its files stay where they are and episode files are copied *out of* them. A
   multi-episode file found on a source drive is still recognized by name, and the tv job
   leaves it alone while `split_recognize_multi` is on.
2. A candidate is a media-extension file whose name spells two or more episodes
   (`S01E29E30`, `S01E01-E02`, `S01E01.E02`); `split_max_parts` bounds what one file may
   be cut into.
3. Series name, season and episode numbers come from the name, then TheTVDB: when the
   release's own titles are the titles TVDB lists for *other* numbers of that season, the
   TVDB numbers win and the row is noted as renumbered. See section 10 of
   [core-algorithms.md](core-algorithms.md) for the matching rule and the
   [configuration.md](configuration.md) split section for the thresholds.
4. The cut points come from the file: a frame-blackness scan of a head, middle and tail
   window (whole file under 15 minutes), intervals merged across a short gap, the content
   span taken from the first intro black and the last tail black - chosen *together*, each
   kept only if it leaves room for the parts, so one gap on a short file is one seam rather
   than both ends of the content (0.19.1) - and the seams as midpoints
   nearest the targets the episode-length proportions imply. A softer second scan looks for
   a fade that never reaches black. Failing both, the split is proportional - and with
   `split_allow_estimated_cuts` off, such a file gets no plan instead.
5. Outputs: one file per episode, under `<split root> - Output\<path under the root>` (or
   `split_output_root` + that relative path), named `<release prefix>.SxxExx-<Episode.Title>.mp4`.
   Two parts never share one output path.
6. Plan columns: `series, season, episodes, source file, duration, parts, cut points,
   part lengths, output folder, status, notes`; report `split_detect_split_plan_*.{csv,json}`.
   APPLY also stages `split_sources` (one row per source) and `split_chunks` (one row per
   planned output) so the plan survives a restart, a re-run reuses a cut plan instead of
   scanning again, and an interrupted encode pass resumes. A chunk whose output already
   exists on disk and measures within 3 s of the planned length counts as `done` without
   being made. The tab's second view has one row per chunk.

## split-encode (turning that plan into one file per episode)

The pass that writes media. It changes nothing about the sources: every output is a new
file in the output folder, and a source is never renamed, moved or re-encoded in place.

1. Reads the staged plan out of `split_chunks` joined to `split_sources`, and works on
   the chunks that are not `done`. That is the whole resume story: a batch interrupted
   halfway, or a program closed and reopened, continues where it stopped, and a plan
   that is already encoded costs one query (*nothing to encode: all N planned episode
   file(s) are already done*).
2. Resolves the encoder once. `split_handbrake_dir` is a decision, not a hint: when it
   is set, the `HandBrakeCLI.exe` inside that folder is the encoder, and a folder that is
   not there or holds no such file means no encoder - no `PATH`, no install folder, no
   substitute build. Only an empty field searches (`PATH`, then
   `Program Files[(x86)]\HandBrake`). Not found: the job stops with one message naming
   what it looked for, and encodes nothing.
3. **DRY RUN** counts what would be encoded, in files and in minutes of media, says how
   many chunks are flagged and how many are already done, writes the report, and touches
   no file and no chunk row. This is the step that answers "what will this cost" before
   an afternoon of encoding starts.
4. **APPLY**, per chunk: make the output folder (waiting up to 900 s for the share to
   answer); if the planned output is already there and believed, record `done`; else if a
   `<name>.part.mp4` was left by a stopped run, measure it and publish it if it matches;
   else run

   ```
   HandBrakeCLI -i <source> -o <name>.part.mp4 --start-at seconds:<start>
       --stop-at seconds:<length> --preset-import-gui --preset <preset>
   ```

   logging to `logs/split_encode/<episode>-part<n>.log`. `--stop-at` is a **duration
   counted from** `--start-at`, and both need the `seconds:` prefix - without it
   HandBrakeCLI ignores the range silently and encodes the whole file.
5. Then `ffprobe` that part, and rename it to the planned name only if the measured
   length is within `max(6 s, 3%)` of the plan. A part that fails is deleted; a part
   interrupted by Cancel is kept for the next run to measure. The rename is tried eight
   times, because a just-written file on a share is often still held by something.
6. A source path at or past 260 characters - which HandBrakeCLI cannot open, though
   ffprobe reads the same file - is routed through a mapped drive: the machine's existing
   mappings first, otherwise the deepest root holding the file is mapped with
   `WNetAddConnection2W` and unmapped when the run ends.
7. Flagged chunks (estimated cut, source status `flag`) are reported `skipped` and not
   encoded unless `split_encode_flagged` is on.
8. Failures are retried in whole-batch passes (`split_encode_passes`, 15 s and a share
   check between them). **Cancel** stops the running encoder within about 2 s: that chunk
   is `cancelled` with its part file kept, and the chunks that were never reached are
   counted separately from the ones that failed.
9. Plan columns: `episode, part, source file, start, stop, length, output file, status,
   encode, notes`; report `split_encode_encode_plan_*.{csv,json}`. APPLY writes each
   result back onto its `split_chunks` row (status, `measured`, `encode_seconds`,
   `log_path`), which is what the per-episode view shows afterwards. The tab's third
   view is this run report.

## Recommended run order

scan (source drives, then Plex drives) → cleanup → duplicates → tv → movies →
review → (human edits decisions.json) → apply → quarantine, with
`plex` any time after both kinds of scan have finished. All first passes in dry
run. `prune-rows` belongs right after a source list changes: dry run it first and
read the list, because what it forgets for those files is the parse, the hash and
any review entry. `split` belongs before `tv`: it is the job that says which files are
not one episode, and while it does not file anything itself, it is the reason the tv job
can safely leave those files where they are. `split-encode` comes after `split` has
staged a plan and is the one pass that writes media, so it is dry run first for the
cost, not for the safety of the sources: its outputs are new files in the output folder
and the encode of any one of them can be deleted and done again.
