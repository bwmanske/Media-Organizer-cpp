# Implementation Notes

## Layout and build

```
CMakeLists.txt          CMake >= 3.21, C++17, MSVC on Windows
src/core/               mo_core static library: all portable logic, no GUI
src/gui/                Win32 + GDI+ interface (MainWindow, Widgets, Theme, JobRunner,
                        AppMenu, SettingsDialog / SettingsPages / SettingsForm,
                        AboutDialog, DrivesDialog)
src/main.cpp            wWinMain: GUI startup, --cli mode, GDI+ init/shutdown
tests/                  mo_tests console executable (CTest) + probe_network.cpp
                        (mo_probe_network: manual live-endpoint check, not in CTest)
third_party/sqlite3/    SQLite amalgamation (compiled into mo_core)
third_party/nlohmann/   nlohmann/json single header
Starter Files/          original Python scripts (behavioral reference only)
```

Configure and build:

```
cmake -S . -B build
cmake --build build --config Debug
ctest --test-dir build -C Debug
```

`MO_BUILD_GUI=ON` is the default; `-DMO_BUILD_GUI=OFF` builds only
`mo_core` + `mo_tests` (useful on headless machines). External
dependencies: ffprobe on `PATH` (invoked as a subprocess), WinHTTP
(system), Win32/GDI+ (system).

## Layering

`mo_core` never includes any GUI header. Every long-running operation is
exposed as a `job*` function taking a `JobContext`
(`src/core/Jobs.h`) that carries the config, an open `Database`, a
`Logger` (line callback + log file), the dry-run mode, an atomic cancel
flag, a progress callback, and a `PlanTable` the job fills with rows for
the UI grid. The GUI runs a job on one worker thread (`JobRunner`) and
marshals results back with `PostMessage` (`WM_APP+1` log lines,
`WM_APP+2` a `JobProgress` - counts, not a bare percent - as a
`PostedProgress*`, `WM_APP+3` completion). The CLI creates the
same `JobContext` and calls the same functions synchronously, so both
front ends share behavior exactly.

## Key core modules

| Module | Role |
|---|---|
| `common` | UTF-8 ↔ UTF-16 conversion, exe directory, timestamp stamps, natural (numeric-aware) text compare for the grid's column sort |
| `Config` | `config.json` + `config_local.json` load/save; env-var secrets; the home folder (default, override, first-run copy) and every derived path |
| `Database` | SQLite wrapper, schema, upserts, caches, actions log |
| `Ffprobe` | `ffprobe -print_format json` subprocess + stream parsing; stdout is drained on a helper thread while the process is awaited, because a multi-stream probe JSON (30-100 KB) overflows the default pipe buffer and would otherwise deadlock until the timeout. The probe is bounded by an allowance worked out from the file itself: `probeBudgetSeconds` divides the size taken from the directory listing by `advanced.probe_local_mb_per_second` or `probe_share_mb_per_second` - chosen by `pathOnShare`, which calls a UNC path, a `\\?\UNC\` path or a volume Windows reports as `DRIVE_REMOTE` (a mapped network drive) a share - adds `probe_margin_percent` and `probe_spinup_seconds`, floors at `probe_timeout_seconds` and caps at one day, all five under **File > Settings > Probe and scanning**. Giving up on that allowance is allowed to *finish*: the process is killed, the reader's pending read is cancelled, and the reader owns its own handle and string so the job thread never waits on a file that cannot be read. The failure text quotes its own arithmetic (`ffprobe timed out after 93s (1470.3 MB read at 30 MB/s on a share, +25%)`) so a log line can be checked against the file it came from. Call sites pass the `Config` (`ffprobeInspect(path, cfg)`); `ffprobeInspectSeconds` stays for tests |
| `Hashing` | SHA-256 over files (hand-written, no OpenSSL) |
| `Http` | minimal WinHTTP GET/POST with header/auth support |
| `TvdbClient` / `TmdbClient` | TVDB v4 login/series/episode, TMDB search; both cache responses in SQLite |
| `LlmClient` | OpenAI-compatible chat completions + `llm_cache` table |
| `NameParse` | rule-based release-name parser plus the TV series-name derivation used for metadata lookups (see deviations and *Series-name derivation* below) |
| `TextMatch` | title normalization/similarity used by TMDB matching and duplicate title grouping |
| `PathSafety` | illegal-character sanitizing, template rendering, length shortening, long-path (`\\?\`) prefixing |
| `PathIdentity` | one canonical spelling per library path: host lower-cased, DNS suffix dropped, address resolved to a name, mapped letter expanded to its share, duplicate roots dropped, stored rows re-keyed (see *One spelling per library* below) |
| `FileOps` | safe move/copy with collision suffixes, quarantine, empty-dir removal |
| `PlanActions` | the review step: stage a job's proposed changes in `plan_actions`, withdraw them (`plan_exclusions`), release one or all - the only path from a plan to the file system |
| `Reports` | per-run CSV + JSON plan reports under `data/reports/` |
| `ReportColumns` | the column names a job's report writes, in one header (`quarantinedFileColumns()` for the quarantine and junk tables), so the CSV, the job and the GUI's grid cannot name the same table three different ways |
| `Jobs` | the seven jobs ported from Python, and their plan tables |
| `Quarantine` | the eighth job (no Python counterpart): selects unusable/ambiguous inventory rows, re-probes them, applies the share cap, moves them aside |
| `PlexCompare` | the ninth job (no Python counterpart): pairs uncurated rows with the curated Plex copy of the same title and scores both against the copy preferences; report-only |
| `StaleRows` | the tenth job (no Python counterpart): the inventory rows whose stored root no configured root covers. `libraryRoots` (sources + Plex roots + the three write roots), `stalePathRows`, `staleRootCounts`, and `jobPruneStaleRows`, which names them in a dry run and deletes rows - never files - in an apply run |
| `RunTool` | the general external-tool runner: `CreateProcessW` with the command line built by `quoteArg` (the MSVCargv rules in reverse), stdout+stderr merged and drained on a helper thread, an optional timeout that kills the child and returns what was read so far, `started`/`timedOut`/`exitCode`/`error` in the result, and an optional log file written with the command line first so a run can be replayed by hand. `findTool(name)` resolves a tool with `SearchPathW` and then a walk of `PATH`; `findTool(name, configuredPath)` first takes the configured path itself (a configured path that does not exist is a reported failure, not a cue to search elsewhere), and treats a configured value with no separator in it as another name to look for. A missing tool has to be reported as a missing tool rather than as a file with no black frames in it. The timeout is waited in 2 s pieces and an optional `cancelled` predicate is polled between them, so **Cancel stops a running encode** rather than waiting for it and reporting `ToolRun::cancelled`. `ffprobe` deliberately keeps its own runner (`Ffprobe`) with its size-based allowance; `RunTool` exists for the tools that have no such budget to compute |
| `SplitFiles` | the eleventh job (the port of the user's completed Python split pipeline): recognizes files that hold two or three episodes, reconciles them with TVDB, finds in seconds where each episode starts and ends, and stages one output file per episode. See *Split-file encodes* below |
| `SplitEncode` | the twelfth job (no Python counterpart in C++ yet; a port of the same pipeline's encode step): runs HandBrakeCLI over the staged plan, one output per episode, measuring every result before publishing it and resuming where an earlier batch stopped. See *Turning that plan into files* below |

Paths in C++ are UTF-16 (`std::wstring`) end to end; JSON, HTTP payloads
and the database use UTF-8. This mirrors the Python original's Unicode
handling and keeps non-ASCII file names safe on Windows ANSI boundaries.

### Scan: incremental behaviour

`scan` walks the configured source drives and upserts one row per file.
A row whose `file_size` and `file_mtime` are unchanged is not probed or
hashed again, but its **name is re-parsed on every scan**: that is pure
string work, and it is how parser fixes and the LLM fallback reach an
inventory of 9,478 rows without `--refresh`. Two guards matter:

- `--refresh` (or `--cli scan --refresh`) re-probes everything, which is
  still what a ffprobe/hash change needs.
- A row is skipped only when the new parse agrees with the stored one *and* the
  stored parse was already decisive: `parseIsStale` calls a row stale when its type
  is `UNKNOWN`, its `parse_source` is `NONE` or its confidence is under 0.5. That is
  what lets a parser change reach the rows it can now resolve - on the live library,
  2,382 rows sit at `NONE` - without rewriting the 79,114 that are already right.
- Only rows in `SCANNED`, `PARSED` or `NEEDS_REVIEW` may be re-parsed.
  Re-parsing a `PLANNED`/`MOVED`/`QUARANTINED` row would push a file that
  already went through a plan/apply cycle back into the queue, so those
  rows keep their recorded parse.
- A re-parse may never *lose* what a row already knows
  (`adoptReparse`, ranked by known type → episode numbers resolved → not
  flagged for review → year present). Without that guard, switching the
  LLM fallback back off re-parsed the 620 rows the fallback had resolved
  and dropped 481 of them to `UNKNOWN`/`NONE` - files that used to
  organize went back to the review queue. Pinned by
  `t_adopt_reparse` in `tests/test_scoring.cpp`.

### Series-name derivation

The TV job asks TheTVDB for a *series*; a real file name is usually
`Show - Episode Title`, an anime release name, or an episode title with
the show only in the folder. Measured on the real library
(`docs/engineEvaluation.md`), looking up the whole parsed title matched
TVDB for 38 of 719 `Show - Episode` rows (5.3%) and for 0 of the 25 rows
whose title ends in a scene `- vN` suffix, while 1,860 of the 3,089
unmatched TV rows sat in a folder that states the series.

`src/core/NameParse.cpp` therefore derives the query name:

- `splitShowAndEpisode(title)` - `Futurama - The Series Has Landed` →
  (`Futurama`, `The Series Has Landed`); `trimTitleEdges` first drops a
  separator glued to the first token (`-And You Thought ...`, 134 rows)
  and a trailing `- v3` version tag.
- `folderHints(filePath, levels)` - parent directories are cleaned
  (`Scrubs (2001) S02 E24` → series `Scrubs`, year 2001, season 2, 24
  episodes); library layout words (`Unsorted`, `TV`, `Anime Series`) are
  never treated as a series name.
- `seriesNameCandidates(filePath, title, opt)` - the ordered guess list:
  split title, then the nearest plausible folder, then the raw title
  (raw first when `raw_title_first` is on). The order and both sources
  are the `advanced` config switches, mirrored as Settings checkboxes;
  `parse_folder_seasons` additionally fills a missing season/year from a
  `Show (YYYY) S01 E12` directory, which is what turns `Episode 07 -
  Title.mkv` into a parsed episode.
- **0.19.1 widened what the two steps accept**, measured by running all 1,557
  names the library could not read through the rules offline (126 resolved, then
  439 - see `docs/engineEvaluation.md`):
  - the episode word alone (`Slow Start Episode 01`) fills `episode`, no longer
    requiring a `Season N` word next to it;
  - the trailing bracket group list is space-tolerant, so the `[hash]` tail this
    library's download manager writes no longer hides an anime-style `- 09`;
  - a number between two dashes (`Show - 001 - Episode Title`) is an episode
    number, with the dash on both sides required so `Apollo 13 - The True Story`
    stays a movie;
  - a title's dangling bracket half (`[BDRip 1080p HEVC]` cut at `1080p` leaves
    `[BDRip`) is dropped with the release tags;
  - a trailing bare number is the episode inside a season directory
    (`Assault Lily Bouquet 01` in `… S01 E12`), which needs `hasLetter` on what
    precedes it so the rule cannot invent episode 13 for a film called
    `Apollo 13`;
  - `applyMovieFolder` (the `parse_movie_folders` switch, Settings → Advanced)
    types a name with no season, episode or year as `MOVIE` at 0.7 when the
    closest layout folder says *movies*. `isMovieLayoutFolder` normalizes the
    folder name by dropping resolution tokens and digit-only tokens, which is
    what makes `Encode HD`, `Encode HD 3` and `Encode HD 720p` one family;
    `Video` is deliberately not in the list - it is the root of both halves of
    this library, and counting it typed 134 anime episodes as movies. Those
    names also stop becoming *series* names, because `isGenericFolder` now
    consults both layout lists.
  Every one of those fills only what the name left empty, so the change is
  visible only as rows moving out of `Unparseable filename`: nothing that used to
  parse parses differently (checked by re-running the whole corpus and diffing the
  126 previously-resolved rows: 0 changed, 0 lost).

`jobOrganizeTv` groups rows by `(first candidate, year)`, tries at most
**4 distinct names per group** (a name that matches ends the loop) and
reuses one `TvdbSeriesInfo` for every row in the group - different file
names that resolve to the same show now share a lookup and end up in the
same `(tvdb_id, season)` plan. `buildDuplicateGroups` keys TV rows on the
same derived series name when `dupes_use_series` is on (26 TV groups
before, 265 after on this library). Because the derivation is done at job
time from `parsed_title` + path, no schema change or re-scan is needed.

Before moving a season the job asks whether the files already sit in a
season directory, so it can rename that directory instead of building a
second one under the destination root. `parseSeasonDirName`
(`src/core/PathSafety.cpp`) recognizes only the exact shape the job writes,
`Show (2001) S02 E24`; since 0.19.1 the season inside that shape is
`\d{1,2}` **or** `(19|20)\d{2}`, the same two spellings the file-name rule has
read since 0.15 - a library that already files its cartoon shorts as
`Tom And Jerry (1950) S1950 E14` was previously not recognized as that season at
all, so the job built a second folder beside it. `cleanFolderSeries`, which is
what reads a season out of a folder for the *hints*, was widened the same way
(`folderHints` on `… S1940 1080p BluRay …` now finds season 1940); the spelled-out
`Season 1999` is still not a season, because that is a year note. `parseSeasonDirNameLoose` (`src/core/NameParse.cpp`,
`loose_season_dirs`) also accepts a missing year or episode count, a
trailing `(complete)`-style note, empty `()` brackets, a spelled-out
`Season 2`, encode markers after the season and a year behind it, and
returns an empty `show` for a bare `Season 3` so the caller can match it on
the season number alone. Both fill the same `SeasonDirName` struct, so the
job's decision code is one ternary. Measured on the reference library: of
the 236 directories holding TV rows, 46 match strictly and 218 loosely; the
dry run plans the same 3,102 file moves either way, but with the switch on
1,790 of them stay inside the tree they are in (521 with it off), 47 seasons
are verified in place instead of 24, and 35 directories are renamed rather
than 2.

`tvRowSelection(retryUnmatched)` is the tv job's row query, exposed so a test
can run it against a temp database: a row in review is only considered when the
job can fix the reason it got there, and `tv_retry_unmatched` decides whether
the job's own two metadata failures count as fixable. Without it a name is
looked up exactly once per library, which is why 2,982 unresolved TV rows on
the reference library are untouched by every later run.

### Quarantine: what may leave the library

`src/core/Quarantine.cpp` is a job, not a policy: the *what* lives in fourteen
`advanced` config switches (mirrored as Settings checkboxes and fields), the
*how* is fixed. Split into pieces that can be tested without touching a disk:

- `selectQuarantineCandidates(rows, cfg)` - pure selection. Probe-failure
  rows (`quarantine_reason` `File Corrupt` / `ffprobe error`, or no probe
  data at all) and, when switched on, `Not a recognized file format`;
  `NEEDS_REVIEW` rows with review reason `Unparseable filename` /
  `Low-confidence parse`; and, when switched on, the language rule below.
  Each row matches at most one category, in that order (unusable wins,
  because a broken file makes the review reason irrelevant; the language
  question is last, because a file that cannot be named cannot be filed
  whatever language it is in) and the result is sorted by path, so two runs
  produce the same plan. Each candidate also carries a `finding`: what *that* rule
  saw, in words the report and the grid can show - the extension for the
  unrecognized rule, the parsed title and `parse_confidence` for the
  low-confidence one, the audio and subtitle tags for the language rule, which scan
  verdict for the unusable one. `quarantineFinding(c)` renders it as
  `<category>: <finding>`, or the bare category when a rule has nothing to add, so
  the explanation is never blank and never a second column repeating the category.
  The re-probe step overwrites it when the second probe is what changed the verdict.
- `classifyProbeFailure(probe)` - `ProbeVerdict::Usable` / `Unusable` /
  `Unverified` / `ToolUnavailable`. Only a *file* failure may justify a move:
  `ffprobe not found on PATH`, `CreatePipe failed` and `ffprobe launch failed`
  are tool problems, so one of them aborts the whole run instead of quarantining
  thousands of healthy files. A probe that ran out of time - or whose output
  could not be read off the pipe - is `Unverified`: it proves nothing about the
  file, so the file is left where it is, named in the log, counted in the
  summary, and the run goes on. Treating a timeout as a tool failure let one
  unreadable file abort an entire quarantine run, at the same candidate every
  time, because the candidate list is sorted by path.
- `classifyLanguages(row, cfg)` - `LanguageVerdict::Usable` / `Unusable` /
  `Unknown`, reading only the `audio_langs` / `sub_langs` columns the scan
  wrote (no probing, so a whole-library decision is one query). `Unknown` is
  a first-class answer: a row whose audio carries only `und`, or one that has
  no probe data at all, is not evidence about language and is never moved.
  `normalizeLanguage` / `parseLanguageList` / `isUnknownLanguage` are the
  shared tag handling: ISO 639-1 expanded, ISO 639-2/B folded into 639-2/T,
  `eng-GB` cut to `eng`. Both sides of the comparison are normalized, so a
  `preferred_languages` of `["en","eng"]` matches a tag of `eng` either way.
- `noDialogueException(row, audioTags, cfg)` / `titleMatchesAny(title, patterns)` -
  the "nothing to say" exemption. A file with no spoken language cannot be in
  the wrong one, so `zxx` audio, a year below `language_silent_year_before`, or
  a title on `language_no_dialogue_titles` makes the row usable. Title matching
  folds `.`, `_` and `-` to spaces on both sides, so a pattern of `red turtle`
  catches `The.Red.Turtle.2016.1080p.mkv`; `*` is a wildcard. The list starts
  empty because that knowledge belongs to the user - the automatic signals cover
  9 rows of 9,478, and 127 of the language rows have no year to test at all.
- `pathUnderAny(path, roots)` - case- and separator-insensitive, ignores the
  `\\?\` prefix; used to skip `quarantine_dir`, both destination roots and
  `tmp_work_dir`, so the job never re-processes its own output.
- `shareCapExceeded(moving, totalRows, maxSharePercent)` - the guard rail.
  Checked in apply mode only (a dry-run plan is still worth reading) and
  before anything moves.

`jobQuarantine` then re-probes every `verify` candidate unless
`verify_probe` is off: a file that probes cleanly now is left in place and,
in apply mode, its inventory row is rewritten from the fresh probe
(`restoreRescuedRow`), which is what turns a scan that ran without ffprobe
into correct data rather than a wrong move. A candidate whose probe runs out of
time is left alone, named in the log and counted (`not verified in time, left
alone`), because the probe proved nothing either way. Everything else moves through
`FileOps::moveToQuarantine` (`<quarantine_dir>\<TV|Movies|Other>\<reason>\`),
gets status `QUARANTINED`, keeps its reason, and loses `review_reason` so it
leaves the review queue. `probeContextJson` was un-static'd in `Jobs.cpp`
and declared in `Jobs.h` so the refreshed row records the same probe JSON as
a scan does. Because `moveToQuarantine` refuses a reason that is not in
`quarantine_reasons`, a deployment that trimmed that list still gets
language-rule files moved - they just land under `Unresolved`.

Measured on the 9,478-row library with defaults: 90 candidates - 6 unusable
(14.6 GB, all still failing on re-probe, 0 rescued) + 84 ambiguous
(154.9 GB) - i.e. 0.95% of the inventory, inside the default 25% cap. With
the language rule on: 1,307 candidates, 1,217 of them language rows
(823 GB), and the 90 unchanged. Turning on `language_flag_unknown_audio`
instead takes the language rows to 1,454, of which the no-dialogue exemption
rescues 9 (10 `zxx` rows and 36 silent-era rows, most of which the rule was
not flagging anyway).

### The review step: staging, exclusions, release

Before 0.8 an apply run did the work inside the job: `cleanup_unnecessary`
quarantined, `organize_tv` moved, and the only brake was `dry_run`. Reviewing
that much movement after the fact is not reviewing. Now a planning job stops one
step earlier - it writes its report, then **stages** its changes as rows in
`plan_actions` (one per change, `MOVE` / `QUARANTINE` / `RENAME_DIR` /
`DELETE_FILE`), and nothing is touched until a release is asked for. Since 0.19 a
staged row also carries `media_type` and `finding` - what the job decided the file
is, and the sentence its rule produced about it - which is what lets the review
grid show the same row the job's report showed instead of a narrower one.

`core/PlanActions.{h,cpp}` is the whole engine, and the GUI and the CLI are thin
wrappers over it:

- `stagePlanActions(db, script, actions, &suppressed, &err)` replaces that job's
  plan. Two things survive the replace: a row already `done` for the same
  `(action, source_path)` stays `done` (a released change is not put back on the
  waiting list), and a row that matches an exclusion is not staged at all.
  `stageJobActions` in `Jobs.cpp` wraps it with the log line that says how much
  was staged and how much was suppressed.
- `executePlanAction(...)` releases one action, by id, by `(script, source_path)`
  or given a `PlanAction`. It re-runs the same file operations the job used to do
  (`safeMove`, `moveToQuarantine`, `renameDirectory`), then writes the row back
  with the columns the change decided. Those came across as `fields_json`, a JSON
  object of `media_files` column → value, and are applied through an allow-list
  (`kWritableColumns`) - a staged plan cannot write arbitrary columns. After a
  move or quarantine the row's `drive_root` follows the configured root it landed
  under (`planRootForDestination`), which is what the scan would have recorded and
  what the Inventory tab groups by.
- `applyStagedPlan(ctx, scriptFilter)` walks the waiting rows in `id` order, which
  is the order the job staged them in: the TV job stages the season-directory
  rename before the moves inside it, so the rename rebases the inventory
  (`rebasePaths` rewrites `file_path` **and** `drive_root` under the new prefix)
  and the following moves find their file at the new path. The GUI calls it
  through `runJob(L"apply_plan", ...)`, so a release runs on the worker thread
  like any other job.
- `excludePlanAction` / `restorePlanAction` keep `plan_exclusions`. The key is
  `(action, source_path)` with no script, so withdrawing a change drops it from
  **every** job's plan (that is what `deletePlanActionByKey` is for) and no later
  run proposes it again.

Three refusals are enforced in the core, not in the GUI, so the CLI cannot talk
its way past them: releasing anything in `DRY_RUN` is refused; a `DELETE_FILE`
staged in a plan is never released (deletions still need the Apply Decisions
tab's confirmation); and an unknown action is refused rather than ignored. A
release that succeeds deletes its row - the outcome lives in `actions_log`; a
failure leaves the row with `status=failed` and the reason in `detail` so it is
still visible.

`review_planned_changes` (**File > Settings > Job limits**) is the escape hatch: with it off,
`releasePlanWithoutReview` makes a job release the plan it just staged, which is
the pre-0.8 behaviour. It is one call at the end of each of the five planning
jobs, so there is only ever one path from a plan to the file system.

The GUI shows the plan instead of the job's last report on those five tabs, one
row per change (action / file / to / why, except Cleanup and Quarantine, whose
staged rows carry the same seven columns as their report) with a check box
meaning *withdrawn*,
and a summary band above the grid: counts, one chip per action kind, and a bar of
the waiting bytes per destination root. `Theme::kPlanSummaryHeight` (92 px) is
carved out of the client area in `layoutWidgets`, and `drawPlanSummary` paints
it. Chip widths are measured with a wide layout box (`MeasureString` against
`(0,0)` reports the *tightest* box it can squeeze the text into, which wraps).

The toolbar flow is one running `x` over `buttons_`, wrapping at
`W - sharedChecks`. A checkbox that belongs *between* two buttons - Inventory's
**Re-scan existing rows**, which follows **Scan Inventory** - has to be measured in
that same loop, because a button laid out at `x` after it would otherwise be drawn
over the label: the first cut of the Inventory **Remove Rows for Missing Sources**
button did exactly that, and the checkbox disappeared without a trace in the screenshot.
Its width is therefore taken out of `x` after the button it follows, and it wraps to the
next row with the buttons (`layoutWidgets`, `flowCheckW`/`flowCheckRc`).

A **dry run stages nothing** - `stageJobActions` returns before writing, because the
staged plan is what **Release Selected** and **Exclude Selected** act on and a preview
row must not be releasable - but the run still builds its report table (`ctx.plan`,
the same rows as the CSV and JSON it writes), and that table is what the tab shows:
`applyJobPlan` puts it in `plans_[tab]` and marks the tab with `reportScript_[tab]`,
`showsRunReport` says when a plan tab is showing a report rather than a staged plan,
and `buildPlanTable` then refuses to rebuild the table from the empty plan - which is
what used to erase a couple of thousand proposal rows the moment the job finished. The
one thing that early return still does (0.19) is reset `planSummary_[tab]` and
`planVisible_[tab]`: both describe the staged table, and carrying their old values into
a report view left the band counting a plan that had been cleared away and a report row
mapped to a staged action that no longer existed. The band says which of the two is on
screen, quoting the job's own outcome message,
and on the tabs where a report row and a staged row are about different things -
`reportRowSubject` - it says what a report row stands for (*"one row per duplicate
group, not per file"*). `PostedDone` carries the mode the job ran in so the wording
describes that run rather than wherever the **Dry run** switch sits now. A report
table has no `planVisible_`
behind it, so a header click sorts it directly. The column names a job writes are its
report names; `plans_[tab]` is stored with them translated for the screen by
`displayColumnName` (`gui/ColumnTitles.h`), which is why a report header and a staged
header on the same tab read identically.

### Long-path gotcha

MSVC's `<filesystem>` and its stream opens refuse any path of 260 characters or
more unless it carries the `\\?\` prefix - quietly, through the `error_code`
overload. The count is one less than the number quoted in the documentation,
because `MAX_PATH` includes the terminating NUL: 259 characters is the longest
path accepted unprefixed, and 260 already needs the prefix. The organizer never
noticed, because every path it *builds* goes through `toLongPath()` with the
configured `max_path_length`; the read side did not, so `fileSizeOf` returned
nothing for a deep file, the scan logged "Cannot stat" and left it out of the
inventory (123 files in the reference library, 261-395 characters, and 4 more on
a share at exactly 260). `apiPath()` in `PathSafety.cpp` applies the API's own
259-character trigger and is used by every file helper there, by `quickHash`, and
by `removeEmptyDirs` - the configured length limit stays a policy about what may
be created, not what may be read.

A path for a share needs the other form of the prefix, `\\?\UNC\host\share\...`;
prefixing a UNC path with plain `\\?\` is rejected by the API with error 123.
`toLongPath()` picks the form by looking at the leading `\\`.

Two related processes do *not* see this limit and one case still does not work:

- `python.exe` declares `longPathAware` in its manifest, so a script stat'ing a
  260-character path succeeds while this exe fails - which is how the off-by-one
  hid for two releases. A C++ exe built without that manifest declaration gets
  the strict limit.
- ffprobe takes the path as an argument and does its own long-path handling, so
  probing a 395-character path succeeds either way.
- The scan's `recursive_directory_iterator` yields children of a directory that
  is itself under 260 characters fine (MSVC answers `is_regular_file` from the
  cached `WIN32_FIND_DATA`), which is why those 123 files were enumerated at all.
  A *directory* deeper than 260 is still not descended into, because opening it
  requires the prefix the iterator does not add; no folder in the reference
  library reaches that depth (deepest 144).

### One spelling per library (identity)

An inventory row is found again by `SELECT id FROM media_files WHERE file_path = ?`,
so the row *is* its path string, and one library can be spelled at least four ways:
mapped letter, `\\host\share`, `\\address\share`, `\\host.dns-suffix\share`, in any
mixture of cases. Two spellings produce two rows, and the duplicates job then wants
to quarantine a file against itself (measured in 0.5.2: 12 rows and six planned
moves for six files). Neither of the two names a user might pick is durable here -
letters are per-machine and run out, addresses are handed out by DHCP - so the
engine canonicalizes instead of asking the user to be consistent:

- `canonicalPath()` (`PathIdentity.cpp`) reduces the `\\?\` / `\\?\UNC\` prefix,
  collapses separators, lower-cases the host only, strips a DNS suffix of the local
  machine, and replaces a numeric host with the name it resolves to. A local volume
  is left alone: a bare letter is meaningful on one machine, and each machine keeps
  its own inventory in its own user profile.
- `remoteRootAsUnc()` expands a remote root written as a letter. `WNetGetConnectionW`
  wants the device as `Z:`, **not** `Z:\` - with the backslash it returns nothing,
  which is how the first version quietly did nothing at all. The unit test that
  walks every remote letter on the machine is what caught it.
- `canonicalizeRoots()` rewrites `source_drives` / `plex_drives` in memory (the
  config file is never rewritten behind the user), drops a root that names a folder
  an earlier root already names, and resolves a root that is listed as both source
  and Plex in favour of Plex - provenance is sticky in that direction everywhere
  else.
- `rekeyStoredPaths()` rewrites each row to the spelling the scan will produce now:
  the configured root is the prefix (below it, the folders came from a directory
  listing and already carry the server's case), and a row under no configured root
  keeps its stored root rather than having one inferred from its parent folder.
  Rows that collapse onto one file are merged in favour of the row holding more
  state - `MOVED`/`PLANNED` before `PARSED` before a row with a hash - and every
  deletion names both paths in the log. No other table references a media row, and
  `actions_log.file_path` is history, so it is deliberately left as written.
- Both run from `applyPathIdentity()`, called once in `src/main.cpp` (CLI) and
  `JobRunner::run` (GUI) after the database is open and before any job touches a
  path. It reads the roots and rows of a whole library (67,588 rows: ~0.2 s), which
  is why the re-key is a single `BEGIN`/`COMMIT` and why a no-op pass is cheap.
- Needs `ws2_32` (`getnameinfo`), `iphlpapi` (`GetAdaptersAddresses`, for the DNS
  suffix each adapter was handed) and `mpr` (`WNetGetConnection`); `mo_core` links
  them. `getnameinfo` is the ANSI entry point here because the target does not
  define `UNICODE`, like the rest of the explicit-`W` calls in this codebase.
- `PathIdentity` carries injectable resolvers (`hostResolver`,
  `mappedRootResolver`) and the local DNS suffixes, so the rules are unit-testable
  with no network and no particular machine.

The switch is `normalize_paths` (default on, shown as **Canonical share paths** in
the Job limits dialog). Off, both passes return immediately and the log says so, which
restores the 0.5.2 behaviour exactly.

### Rows a retired source leaves behind

The scan writes the root it crawled a file from into `drive_root`, and nothing ever
re-guesses it (see *One spelling per library*: inventing provenance is worse than an
old spelling). That is why the inventory outlives the source list. Measured on the
live library: taking one share out of `source_drives` left 5,678 rows behind, and the
next quarantine run offered 342 of them for moving - rows no crawl will ever reach
again, because every crawl starts from the roots the config names.

`src/core/StaleRows.cpp` answers "which rows belong to nothing you pointed the app
at". The row set comes from `Database::allPathRows()` (id, path, root, status, size -
light enough for a whole library), and a row is stale when its root matches no known
root. The known set is `libraryRoots(cfg)`: `sourceDrives` **plus** `plexDrives`
**plus** the roots the jobs write to (`tvDestinationRoot`, `movieDestinationRoot`,
`quarantineDir`, `tmpWorkDir`) - a moved row is stored under where it went, so
leaving the write roots out would call every organized file stale. The comparison is
Quarantine's `pathUnderAny` (case-insensitive, `/` and `\` equal, `\\?\` prefix and a
trailing separator ignored) applied in **both** directions: a stored root inside a
configured root is live, and a configured root *deeper* than the stored root is live
too, because a config narrowed from `H:\Media` to `H:\Media\TV` still reaches those
files. A row with no root stored is judged by the folder its own path names. Roots
are decided once each and cached in a map, so the per-row cost is a lookup, not a
string walk.

Three guards. `advanced.prune_missing_source_rows` is off by default and the job
refuses when it is. With no root configured at all, `stalePathRows` returns nothing -
a broken config must not empty the library. And only `media_files` rows are deleted,
never a file: `deleteFileRow` per row inside one `BEGIN`/`COMMIT`, each deletion
written to `actions_log` as `DROP_ROW` with the root that made it stale, so a wrong
row can be found again by path. Both modes write the list first (`Reports::writePlan`,
`prune_stale_rows_stale_<stamp>.csv/.json`); a dry run deletes nothing.

Wired as a job, not a menu: `jobPruneStaleRows`, `ID_PRUNE_ROWS` on the Inventory tab
(danger-styled, disabled while any job runs), the **Forget rows for missing sources**
checkbox in the first Advanced column (`ID_ADV_PRUNE_ROWS`, which `advColumn` keeps in
column 0 by id range), and `prune-rows` in `--cli`. Its `PlanTable` goes to the
Inventory grid through `applyJobPlan` - the tab is not a plan tab, so nothing waits to
be released there, the grid just shows what the run named.

### Split-file encodes: where one episode ends and the next begins

`src/core/SplitFiles.{h,cpp}`. A release like

```
SuperKitties.S01E29E30.Cat.Tree.Caper.-.Showstopper.1080p.DSNP.WEB-DL.DDP5.1.H.264-LAZY.mkv
Daniel.Tiger's.Neighborhood.S01E01-E02-Daniel's.Birthday.AND.Picnic.1080p.WEB-DL.mkv
```

is **one file holding two (or three) episodes** concatenated: a show intro at the
front, sometimes an interstitial bumper between the episodes, credit bumpers at the
end. The TV organize job cannot file it. It parses as the *first* episode only, so
the second episode is invisible and the file is renamed as though it were one
episode - which is why `jobOrganizeTv` now skips such rows when
`advanced.split_recognize_multi` is on and says how many it left to the Split Files
tab. Nothing else in the program looks inside a file for a second episode.

This is a port of the user's completed Python pipeline (907 sources → 1,669 output
files, final audit `good=1669 wrong=0 missing=0`), whose contracts are kept here
deliberately:

| Contract | Why it is the rule |
|---|---|
| TVDB's names and numbers beat the release label | the label is off by one more often than not: of 800 sources, 31 name episodes TVDB numbers differently, and matching the release's own titles is what finds that |
| TVDB runtimes are **ratios only**, never absolute cut times | for kids series TVDB lists the length of the whole block - a "12 minute" entry may cover two segments - so an absolute target built from it cuts the middle of an episode |
| an estimated cut is **flagged**, never skipped | a proportional cut wrong by a few seconds is worth more than no output, and the flag says spot-check this one |
| one output path per episode | TVDB does list one episode name under two numbers; two encodes writing one file leaves one survivor |

**1. The name** (`parseSplitName`). Everything from the first resolution token
(`\b\d{3,4}p\b`) on is release chatter and is cut away first, so `1080p`, `DDP5.1`
and `H.264-LAZY` reach neither the series query nor the episode titles. Then
`S(\d{1,2})[\s._-]*E(\d{1,3})(?:[\s._-]*E(\d{1,3}))?` gives the season, the first
episode and - when present - the last: `E29E30`, `E01-E02`, `E01 - E02` and `E01.E02`
all match, and a bare second number with no `E` in front of it does not (across 800
real split files that spelling never appeared). The text before the token is the
release prefix the output names are built from; when it is empty the **folder**
carries the series name, and its year, its own resolution chatter and its own
`Sxx` token are stripped off first. A year inside the prefix (`Aquaman.1967`) is
kept for naming and pulled out of the TVDB query, because TVDB has an *Aquaman* from
1967 and one from 2021.

**2. TheTVDB** (`TvdbClient::allEpisodes`). The paginated
`/series/{id}/episodes/default?page=N` list is what the plan reads: it is the one
known to be complete and the only one carrying every episode's `runtime`, and it is
cached in memory per run (400 ms between pages, since the API rate-limits bursts).
`matchSplitEpisodes` then reconciles the label with what TVDB lists, in this order:

1. TVDB episode names are looked for **in the release's title region**, flattened to
   letters and digits (`normalizeTitle`, the same folding `TextMatch` uses). Exact
   substrings first, longest at the same position winning, then a fuzzy fill: a
   sliding window the needle's length is scored by an LCS ratio
   (`2·LCS / (|a|+|b|)`, the shape Python's `SequenceMatcher.ratio` produces) and
   accepted at **0.85**, pre-filtered on shared characters so a window that cannot
   match is never scored. Placements may not overlap, which is what stops two
   episode titles matching the same stretch of the release name.
2. If as many episodes matched as the name claims, **those** are the episodes -
   renumbered, with a note saying so. That is how `S05E14E15` becomes TVDB E15 and
   E16.
3. Otherwise the label's numbering stands, provided TVDB lists all of it.
4. Otherwise the label's numbering stands anyway and the names come from splitting
   the release's own title region at ` - `, ` & `, ` - ` or `AND`.

The fuzzy fill is capped at **two** hits because that is what the audited pipeline
did: a three-episode file therefore keeps the numbering its name spells and gets its
names from TVDB by number. Changing the cap changes 1,669 audited results, so it is
a decision, not a detail.

**3. The file itself** (`scanBlackFrames` via `RunTool`). One ffmpeg pass per window:

```
ffmpeg -hide_banner -copyts [-ss START] -t LEN -i FILE \
       -vf scale=160:-2,fps=12,blackdetect=d=0.600:pix_th=0.10 -an -f null NUL
```

`-copyts` keeps the reported `black_start`/`black_end` absolute to the file rather
than relative to the window, so the three windows' results merge into one timeline.
The 160 px / 12 fps pre-filter is what makes it affordable: blackdetect is a
per-pixel test, and decoding a 45-minute 1080p file at full rate takes longer than
the encode it is guiding. Files under 900 s are scanned in one window instead of
three. The windows are head (`0..240`), middle (`D/2±240`) and tail (`D-240..D`):
the intro and the credits are at the ends and a two-episode seam has to be near the
middle, so scanning all 45 minutes costs about ten times this and finds nothing else.
Results are parsed with `black_start:([0-9.]+)\s+black_end:([0-9.]+)` and intervals
whose gap is ≤ 2 s are merged - a fade out and the fade in after it are one seam.

**4. The bounds** (`planCutBounds`, pure: no ffmpeg, no database, so every rule
below is unit-tested).

- **Where the content starts**: the *end* of the first black that starts 5-200 s in
  and ends by 260 s. Not found → a softer rescan of `0..330` (`d=1.0`, `pix_th=0.25`,
  a run of 10-320 s); still nothing → **0**, keeping the front of the file, because
  an intro that was not found should stay in part 1 rather than be cut off.
- **Where the content ends**: the *start* of the **last** black in `D-250..D-3` -
  the last, because a credit bumper inside that window would otherwise cut the final
  episode short of its own ending. Same soft-rescan fallback (`D-280..D`), then `D`.
- **The two edges are chosen together** (0.19.1). Both searches keep their
  candidates instead of taking the first/last answer on the spot, because the head
  window reaches 260 s into the file and the tail window starts 250 s before the end:
  on a file under about eight minutes **one gap answers both**, and the span from that
  gap to itself is negative - which is exactly how the short samples came back as
  `content span too short to split`, the limitation 0.18 left written down.
  An edge is kept only if it leaves `2 × edgePadding` (160 s) of content, and the
  ladder is: earliest intro that pairs with a late enough credits edge; else the intro
  edge alone (cutting a real intro is worth more than trimming credits, which then
  stay in the last part); else the credits edge alone; else both ends of the file,
  with that one gap's midpoint left in the seam pool below so it is cut *there*. Each
  step notes what it did, so the row is `flag` rather than silently planned, and the
  error only survives when the file itself is shorter than the padding needs - with
  the message now quoting the span it found and what it needed.
- **The seams between**: the midpoints of the merged blacks inside
  `spanStart+80 .. spanEnd-80`, assigned greedily in episode order to the
  proportional targets - nearest first, never out of order, at least
  `max(100, span/(8·n))` apart. A pool that only fits by landing further than
  **0.30·span** from a target describes bumpers, not seams, and is rejected.
- **Soft fade pass**: re-scan `±min(130, span/2n)` around each target at the looser
  thresholds and take the nearest midpoint. Every target must find one or the whole
  pass is refused - a half-soft plan is not a plan.
- **Proportional fallback**: the targets themselves, with a note. Switched off by
  `advanced.split_allow_estimated_cuts`, and then the file is reported as unplannable
  rather than cut where nothing says it should be cut.
- Two sanity notes, neither of which changes the plan: a part more than
  `0.30·content/n` away from its runtime proportion, and part lengths that differ by
  more than 55% of the longest. Any note at all makes the row's status `flag`.

The streaming masters have no black seam at any threshold - SuperKitties, Paw
Patrol, Daniel Tiger, Spidey, PJ Masks cut on a soft fade or not at all - so they
arrive at the last two rules, and they are the majority of the flagged rows.

**5. The outputs** (`splitOutputDir`, `buildChunks`). Under
`<split root> - Output\<the source's path under that root>`, or under
`split_output_root` when that is set, still mirroring the relative path. Names are
`<release prefix>.S01E29-<Episode.Title>.mp4`, the episode title sanitized to the
dot form (`sanitizeEpisodeTitle`) and the whole path made unique, because the same
name planned twice would mean one encode overwriting the other.

**6. What is staged** (`split_sources`, `split_chunks` in the database; the
`split_plan-<stamp>.csv/.json` report). One source row per file - the plan's numbers
as text (`bounds` = parts+1 times, two decimals), its status and its notes - and one
chunk row per planned output: which part, the episode it is, the output path, and
`start`/`stop`/`length` in seconds. `replaceSplitChunks` rewrites a source's whole
chunk list **except rows already `done`**, matched first by `which` and then by
output path (a TVDB renumber changes which episode `which` names, not the file it
writes), so re-running after an interrupted pass costs nothing. A planned output
that is already on disk - ≥20 MB and `ffprobe` within 3 s of the planned length - is
recorded as `done` on the spot.

### Turning that plan into files: the encode pass

`src/core/SplitEncode.{h,cpp}`, job script `split_encode`, CLI verb `split-encode`,
the **Encode Episodes** button on the Split Files tab. It takes the staged plan and
writes one file per episode. This is the first pass in the program that writes media
into the library, so its whole shape comes from the two ways the audited Python
pipeline went wrong and from the 1,669 outputs that eventually came right.

**1. The command** (`handBrakeArgs`). One form, and it is not a stylistic choice:

```
HandBrakeCLI.exe -i "<source>" -o "<out>\<name>.part.mp4"
    --start-at seconds:24.500 --stop-at seconds:128.000
    --preset-import-gui --preset "BHP-720p"
```

`--start-at`/`--stop-at` take a **unit prefix**. A bare number parses without error,
is **silently ignored**, and the whole file is encoded - the failure is invisible in
the exit code and in the log. And `--stop-at` is a **duration counted from
`--start-at`**, not an end position: passing the planned `stop` cuts the part short by
the length of the intro. Both were verified on HandBrakeCLI 1.9.2 and 1.11.2 and are
pinned in the tests. The preset comes from the user's own HandBrake GUI preset list,
which is what `--preset-import-gui` reads (`%APPDATA%\HandBrake\presets.json`), so
whatever quality they chose in the GUI is what the batch uses.

**2. Nothing is trusted until it is measured** (`classifyEncode`,
`encodeToleranceSeconds`). The encoder writes `<name>.part.mp4`; `ffprobe` reads that
file's duration; the planned name is reached **only** by renaming a part whose length
is within `max(6 s, 3% of the part)` of what was asked. The floor is not slack: a
keyframe interval and a container's rounding cost more than that on a short part,
while anything larger than it means the encoder did not honour the range. This single
check is what catches the silent range-argument bug and anything similar. A part that
fails is deleted, so the next pass is never handed a file that looks like a partial
output; a part interrupted by Cancel is **kept**, because the next run measures it,
publishes it if it matches, and saves re-encoding ten minutes of work.

An output this program did not just write is held tighter
(`outputLooksDone`, `existingOutputToleranceSeconds`): **≥ 20 MB and within 3 s** of
the plan. A file we did not write has had no second chance, so only an exact match is
believed.

**3. Long paths go through a drive letter** (`tooLongForEncoder`, `rootsToMap`,
`shortSourceFor`, `mapForPath`, `mapDrive`). HandBrakeCLI will not open a path of 260
characters or more: it reports `unrecognized file type` / `0 valid titles` for a file
`ffprobe` reads without complaint, and a deep share folder of long release names
reaches that length easily. `\\?\` prefixing does not help - the tool is not
wide-aware - so the path is rewritten through a mapping instead: the machine's
existing mappings are reused (`remoteRootAsUnc` gives their UNC side), otherwise the
**deepest** root that holds the file is mapped (the folder, then the share), skipping
the letters Q-T that the shell reserves and any letter already in use.
`WNetAddConnection2W` is the call `net use` makes; `subst` cannot be used because it
refuses a UNC target. The mapping is not persistent and everything the run created is
unmapped when it finishes. `shortSourceFor` is pure and never returns a path longer
than it was given, which is what makes the arithmetic testable; a path that cannot be
shortened is reported with its length in the note, because that is the actionable
fact.

**4. One chunk** (`encodeChunk`). Create the output folder - waiting up to
`shareWaitSeconds` (900 s) for a share that is not answering, because a batch this
long will see one blink; is the output already there and believed (`done`, `how =
existing`); is there a `.part.mp4` from a killed run (measure it, publish or re-encode
it); otherwise run the encoder with `advanced.split_encode_timeout_seconds` as its
allowance, writing the tool's own output to
`<data>\logs\split_encode\<episode>-part<n>.log`, whose first line is the command
line that was run. Then measure, and rename into place - trying eight times, because
the encoder's own process, antivirus and the media server all hold a just-written
file. Nothing throws: whatever went wrong ends up in `note`.

**5. The batch** (`encodeBatch`). Only chunks that are not already `done`, in a stable
order, with progress ticks per chunk so the bar and **Cancel** stay honest. It makes
`advanced.split_encode_passes` passes (3) over its failures, pausing
`retryPauseMs` (15 s) and checking the output folder answers between them - which is
what recovers a chunk that died on a share hiccup rather than a bad plan. A chunk
stopped by Cancel is `cancelled`, its part file kept, and the chunks that were never
reached are counted separately in the summary, so a stopped batch does not read like a
failing one.

**6. Cancel reaches a running encode** (`src/core/RunTool.{h,cpp}`). `runTool` grew a
`cancelled` predicate polled on a two-second pulse: it waits for the child in 2 s
pieces instead of one long wait, kills it when the predicate turns true, and reports
`ToolRun::cancelled`. Before this, pressing Cancel during a five-minute encode waited
for the encode to finish.

**7. Flagged cuts are a decision, not an encode** (`skipFlaggedChunk`). A chunk whose
source row is `flag` - the seam was proportional, not measured - is reported
`skipped` and left alone unless `advanced.split_encode_flagged` is on. Burning half an
hour of encoding on a seam that may sit several seconds inside an episode is the wrong
order: the row says what to change (*Scan window (s)*, *Black pixels (%)*, or look at
the file) and the switch says when to accept the risk.

**8. The job** (`jobSplitEncode`). Reads the plan back out of `split_chunks` joined to
`split_sources` - which is what makes a batch resumable across a restart, and what
makes a re-run after a finished batch cost nothing: *nothing to encode: all N planned
episode file(s) are already done*. `encoderPath` resolves the tool once through
`checkEncoderFolder`, the one question the Encoding dialog's badge and the job both
ask: a configured `split_handbrake_dir` is the whole answer (a named folder with no
build in it is reported, not searched around - encoding the batch with a different
encoder than the one named on the Encoding dialog is the failure mode worth refusing),
and an empty one means `PATH`, then `Program Files[(x86)]\HandBrake`. An empty answer
stops the job with one message naming what was looked for, and touches nothing.
**Dry run** reports
the count, the minutes of media, the flagged count and the already-done count, writes
the same `split_encode_encode_plan_<stamp>.csv/.json` report the apply run writes, and
encodes nothing - it does not touch a chunk row or a file. **Apply** writes each
result back onto its chunk row (`setSplitChunkOutcome`: status, measured length,
encode seconds, log path) and hands the grid the run report, so **Show each episode**
says what happened to every planned file long after the run.

The GUI's third view on the tab is that run report (episode, part, source, start,
stop, length, output file, status, encode, notes), reachable afterwards through
**Show encode run**, which only appears in the toolbar once a run has reported.

End-to-end against the real encoder, on a five-minute sample with an intro black, a
seam black and a credits black: planned `24.50,152.50,283.50` (status `ok`), the
`BHP-720p` preset published `Sample Show.S01E01.mp4` at **128.011 s** and
`.S01E02.mp4` at **131.019 s** against planned 128.000 and 131.000, both `.part.mp4`
files were gone, both rows read `done`, and the next run reported nothing to encode.

And on the two samples that expose the short-file edge (0.19.1), generated with
ffmpeg as 300 s files and run through the real `split` job in a scratch home:

- one black gap at `148-152` and nothing else: **`0.00,150.00,300.00`**, status
  `flag`, notes *"one black is both the first and the last: cut there; content taken
  from file start; content taken to file end"*. That row was `content span too short
  to split` before, and the message now says the span it found and what it needed.
- an intro black at `20-26` plus that same gap: **`26.00,150.00,300.00`**, status
  `flag`, notes *"credits edge dropped: too close to the intro black"*, i.e. the
  intro is still cut off and the gap is used as the seam rather than as credits.

### The program's own files: home folder and data folder

Until 0.7.0 the program read `config.json` and wrote `data\` beside the executable,
so an inventory belonged to a build folder: a rebuild into `build\Release`, or
copying the exe to another machine, started from an empty library. `ConfigManager`
resolves a **home** instead.

- `defaultHomeDir()`: `MEDIAORGANIZER_HOME` if set, otherwise
  `SHGetFolderPathW(CSIDL_APPDATA)` + `\MediaOrganizer`. The shell folder API rather
  than the `APPDATA` variable, so an unusual profile path stays correct. If that
  folder cannot be created - a service context, a roaming profile that is not
  mounted yet - the exe folder is used and the reason is logged instead of the
  program failing to start.
- `prepareHome()` runs before any configuration is read. It creates the folder, and
  only when the folder did not exist *and* the folder the exe runs from holds a
  `config.json` does it call `copyUserFiles()`, which copies `config.json`,
  `config_local.json` and every regular file under `data\` - including a `-wal`
  journal, so a journal is never orphaned. Nothing beside the exe is deleted.
  Order matters in both places that call it: the CLI calls it before constructing
  its `ConfigManager`, and in `MainWindow` the member `homeSetup_` is declared
  before `cfgMgr_` so initialization order gives the same result.
- Two guards on that copy, both exercised: an existing home is never refilled, so a
  `config.json` deleted on purpose stays deleted, and `copyUserFiles()` answers 0
  when there is nothing to bring over.
- `finalize()` is the only place that derives `dataDir`, `dbPath`, `logDirectory`,
  `reportsDir` and the two queue paths, so one `data_dir` setting moves all of them.
  `cleanDir`/`joinDir` keep the path arithmetic honest: no doubled separator, a
  volume root keeps its trailing separator (`C:\` is not the same as `C:`), and a
  `data_dir` of blanks or separators alone falls back to `<home>\data`.
- The GUI opens the database and the job logs at startup, so a data-folder change
  takes effect at the next start. `MainWindow` therefore keeps `dataDir_` = the
  folder the *open* database belongs to: the status line and **Open Data Folder**
  use it, while the **Data folder** row in the Library paths dialog shows the
  configured value, so the interface
  cannot claim a folder it is not writing to.
- `--cli paths` prints the resolved map together with the row count of the database
  it opens, and `mo_probe_network.exe` reads the same home. A scratch run sets
  `MEDIAORGANIZER_HOME`, which is how the measurements in `docs/engineEvaluation.md`
  are taken without touching a real inventory.

`prepareHome`'s copy is deliberately not a unit test: it reads the folder the test
binary runs from, and here that is a real 67,588-row inventory. `copyUserFiles()` is
the part with logic and is tested between two temp folders; the migration itself is
checked by running the program (0.7.0 in `docs/history.md`).

### WinHTTP gotcha


`WinHttpQueryHeaders` takes its buffer size *by value* on input. Passing
`0` makes the status-code query fail, and because `HttpResponse::ok()`
requires a 2xx status that single mistake disables TVDB login, TMDB
matching and LLM reachability at once. `statusSize` must be initialised
to `sizeof(status)`; the unit tests cannot see this, so the regression
test is the live-endpoint probe described in `docs/tests.md`.

### TVDB v4 payload gotcha

The v4 `/search` payload serialises ids as **strings**: `"tvdb_id":
"73871"` and `"id": "series-73871"` (`objectID`/`id` are the Algolia
record keys). Reading `tvdb_id` only when it is a JSON number left every
matched series with `tvdb_id = 0` while the name match still looked
correct in the logs. Consequence: `/series/0/extended` is a 404, so
season counts, the `(season, episode) -> episode` map and official
episode names were all empty, `tvdb_id = 0` was written to inventory
rows, and the per-series episode cache key collapsed to `(0, season)`.
Ids are therefore read from `tvdb_id` **or** `id`, accepting a number or
a numeric string (`parseTvdbSearchResults`, pinned by
`tests/test_tvdb.cpp` against a captured live payload), and a candidate
without a usable id is skipped rather than matched.

## The Plex library: provenance, and which copy is better

Nothing in the program asks "did this come from Plex". The scan answers that
question once, and every later job reads the answer out of the database.

- `plex_drives` is a second list of roots crawled by the same scan loop. A row
  found under one of them is written with `source_kind='plex'`; the other root
  list writes `'source'`. That single column decides which files the organizing
  jobs may touch: `plexRowFilter` (in `Quarantine.cpp`, used by the duplicates,
  tv, movies and quarantine jobs) adds `source_kind <> 'plex' OR ?` with the flag
  `plex_allow_jobs` as the parameter, so the curated library is protected in one
  place rather than in four.
- Provenance is **sticky toward `plex`**: a row whose path moves from a Plex root
  to a source root is re-stamped `source`, but a `plex` row that turns up under a
  source root keeps `plex`. An organized file that ends up back in the curated
  library is curated; the reverse would silently un-curate a finished file.
- The probe now records what the comparison needs: video profile and level
  (`High` + 41  ->4.1), the HDR tag from `color_transfer`, `pix_fmt`, and one
  line per audio and subtitle track as `tag|language|default|title`. Storing that
  text rather than the whole probe JSON keeps the row readable in a SQLite
  client and costs about 40 bytes per track.
- Rows written before those columns existed have no detail to score, so
  `hasProbeDetail()` makes the scan re-probe them once
  (`plex_backfill_probe`), and the comparison re-probes a pair on the fly
  (`plex_compare_probe`) rather than scoring an empty row.
- `jobComparePlex` (`PlexCompare.cpp`) pairs rows with `buildDuplicateGroups` -
  the duplicates job's keying, deliberately, because "the same title" has to mean
  the same thing in both reports - and keeps only groups holding one `plex` row
  and one other row. Each side is scored by `CopyRules::score`: encode (rank x
  24), height against the movie/TV target, preferred audio plus which audio is
  the default, preferred subtitles plus which subtitle is the default, and the
  anime rules. Colour is never scored: an HDR tag or pixel format that differs
  produces a `check by eye:` note instead, because judging a bad conversion needs
  a viewer.
- `isPreferredH264` / `codecRuleWins` encode the one preference stated without a
  trade-off. It is *not* a weight: if one copy is H.264 High@4.1 and the other is
  not H.264 at all, the pair is decided there, since "prefer H.264 v4.1" would
  otherwise lose to a bigger file or more subtitle tracks. Between two H.264
  encodes the score's profile/level ranking still applies.
- Two library facts shaped the scoring. `disposition.default` is absent from most
  Matroska files here, so "the default track" falls back to the first track of
  that kind - what Plex itself does. And 272 of the 278 originally paired curated
  copies are store-bought m4v with **no subtitle tracks at all**; scoring that as
  a loss made the rules prefer a rip, so a copy whose default audio is already a
  preferred language is not penalized for having nothing to subtitle.
- Anime is decided by the file, not by TMDB: CJK audio, a CJK title, or an
  `Anime` folder segment (`localTitleKind`). TMDB only adds "this is animation"
   (`plex_rule_anime`, cached in `tmdb_genre_cache` under a `SHOW|title|year` key),
  which is deliberately *not* enough to demand a signs/songs subtitle track -
  Charlie Brown specials are animation, and the rule that wants on-screen-text
  subtitles is an anime rule.

Measured on the reference library as configured now (57,987 curated rows crawled
in 155 min, 9,601 uncurated rows, dry run): 422 titles exist on both sides - 256
where the curated copy is better, 140 where the uncurated one is, 26 ties, 93
pairs decided by the codec rule and 83 carrying a colour note; 0 re-probes and 2.3
minutes, because the scan had already stored everything the rules read. Two rule
changes were measured rather than guessed: before them the first 414-pair run said
62 / 197 / 19, and the 197 were mostly HEVC rips winning over the store-bought m4v
the library is curated with.

## Status lifecycle (database)

Status strings are identical to the Python implementation: `SCANNED`
(in inventory, parse pending), `PARSED` (usable parse), `NEEDS_REVIEW`
(with a `review_reason`), `PLANNED` (a move is planned), `MOVED` (the
move was applied), `QUARANTINED`, `RESOLVED`, `FAILED`. Scan sets
`SCANNED`/`PARSED`/`NEEDS_REVIEW` depending on parse outcome; organizer
jobs act on `PARSED`/`PLANNED` rows (plus `NEEDS_REVIEW` rows whose
review reason they can fix); apply sets `PLANNED → MOVED`. Quarantine
sets `QUARANTINED` and records the reason (`Duplicate`, `File Corrupt`,
`ffprobe error`, `Not a recognized file format`, `Unnecessary file`,
`Unresolved`, `Name too long`). Every real move/copy appends to
`actions_log`, so apply runs are auditable.

## GUI

One top-level window, with a real Win32 menu bar over it (`CreateMenu` /
`AppendMenuW` / `SetMenu` in `gui/AppMenu.cpp`): its entries carry command ids, its
mnemonics and keyboard navigation come from the window manager, and its clicks
arrive as ordinary `WM_COMMAND` messages beside the toolbar's - which is also how
they had to be added, since `MainWindow::handleMessage` had no `WM_COMMAND` case
until the menu needed one. Settings are no longer inside that window: each page
under **File > Settings** opens a window of its own (`gui/SettingsDialog.cpp`), as
do Help > **About Media Organizer** (`gui/AboutDialog.cpp`) and a drive or folder
list edit (`gui/DrivesDialog.cpp`). A dialog disables the main window and runs its
own `GetMessageW` / `IsDialogMessageW` loop, so Tab and Enter move through it the
way they should in a dialog, while no job can be started from the window behind it.

A settings window is drawn from a table rather than from code.
`gui/SettingsPages.cpp` holds the eight page tables: `SettingItem` rows, each
naming its setting through a `Config` member pointer, so a page reads as a list of
settings and there is no second list of field names to keep in step.
`gui/SettingsForm.h` / `.cpp` holds what a page needs in order to be drawn and
stored, with no window in it - `rowHeight`, `contentHeight`, `itemText` /
`applyItemText`, the list join and split, a row's buttons (`rowButtonsFor`,
`rowButtonLabel`) and the scroll arithmetic (`settingsMaxScroll`, `settingsThumb`,
`kSettingsWheelStep`) - which is what makes all of it testable head first
(`tests/test_settings_pages.cpp`). `SettingsDialog`'s `buildRows` walks that table
once and derives everything from it: the child controls, the row rectangles, the
page height the window sizes itself by, and the width of the label column, measured
with a GDI copy of the 11 px label font and clamped to 150-280 px
(`labelW = clamp(widest + 6, 150, 280)`, then `ctrlX = kLabelX + labelW + 16`). A
fixed label column was tried first and clipped `Movie height (px)`; a fixed width
also wastes half a page on a page of short labels. Note rows are measured the same
way instead of being given a height, so a note that wraps to four lines gets four
lines and the window is tall enough for them. The client is 620 px wide, one column
of rows, a status line that names the row that refused OK, and a foot of OK and
Cancel; the height is `contentHeight` plus the foot, capped by the work area, and
only when the rows do not fit does the dialog draw its 8 px thumb track.

Everything else is custom-painted with GDI+ onto a memory DC (manual double
buffering) and `BitBlt`ed in `WM_PAINT`, so there is no flicker and no control
z-order problems; the dialogs are painted the same way and carry `WS_CLIPCHILDREN`
so their child controls stay out of it. The only child windows anywhere in the
program are native `EDIT` controls and the small `STATIC` boxes that badge a folder
row, colored dark through `WM_CTLCOLOREDIT` and `WM_CTLCOLORSTATIC` - a badge is a
child window rather than paint because it has to sit beside an `EDIT` without ever
sharing a pixel with it, and every check box is `mo::CheckBox`, because a native check
box cannot be dark-themed. A number row's `-` and `+` are drawn controls, and what they
write is `std::clamp(cur + dir * step, lo, hi)` into the staged `Config`, so a
stepper cannot leave the range its row declared; a typed value goes through the
same clamp `Config.cpp` applies when it loads the file, so what the dialog shows
back is what the loader would have kept. The staged `Config` is why Cancel costs
nothing: a dialog edits its own copy and only OK writes it out, keys through
`ConfigManager::saveSecrets` (which is the only thing that touches
`config_local.json`) and everything else through `save`.

A row that holds a folder says whether that folder can be used. The question is part
of the page table, not of the window: `SettingItem::check` is a function taking the
staged `Config` and answering a `FieldCheck` - a one-or-two-word badge and a whole
sentence - and `gui/SettingsForm.cpp` supplies the two general answers,
`checkFolderPath` and `checkFolderList`, both working through `pathExists` /
`isDirectory` / `dirNameOf` from `core/PathSafety.h`. So the row count and the wording
are testable without a window: six checked rows on **Library paths**, three on
**Encoding**, none elsewhere. A folder is usable when it is empty (the setting means
"search" or "the default"), when it is a folder, or when it is a leaf that has not
been made under an ancestor that is there - a job filing into it creates it, so
marking it would be a lie. It is not usable when the name is a file (`Not a folder`),
or when nothing in the chain answers (`Unreachable`); the encoder row adds `Missing`
and `No HandBrakeCLI` because it asks `checkEncoderFolder` from `core/SplitEncode.h`,
the same function the encode job resolves the tool with, which is what keeps the box
on the row and the sentence in the log in step. `SettingsDialog::revalidate` asks the
rows on open, on `EN_KILLFOCUS`, when a picker or list editor comes back, and once
before OK - deliberately not per keystroke, since one probe of a dead share host costs
seconds - then measures each badge with a GDI copy of the bold 10 px badge font,
shortens that row's `EDIT` by the badge's width plus 6 px, and repositions the
controls. The badge is its own `STATIC` child with a `HBRUSH` of the theme's danger
red under white text; the footer draws the first marked row's sentence, cut at the
last word that fits with an ellipsis, and OK writes the whole sentence to the activity
log with the count of marked rows.

`WM_GETMINMAXINFO` keeps the main window at 980x600: the eleven tabs need 946 px of
client and a frame costs 16, and the strip, two rows of toolbar buttons, a plan
tab's summary band, the grid and the log at their floors come to a little over 400
px. The number that used to sit here, 1000x740, was the width at which the old
Settings tab could show its path fields, all fifteen of their numbers and the Plex
column at once; with the settings in dialogs of their own, the main window no longer
carries that demand.
Widgets (`src/gui/Widgets.*`): tab strip, buttons, checkbox,
grid (fixed header that sorts on a click and resizes on a border drag, pixel
scrollbar drag, column widths per tab and field name),
log view (word-wrapped, level colors), progress bar. The log view and
progress bar persist at the bottom across tabs; each tab keeps its own
`PlanTable` in `plans_[]` so switching tabs is instant. On the five plan
tabs (`isPlanTab`) the table is built from `plan_actions` instead:
`reloadPlanRows` reads every staged action once into `planRows_[]` keyed by
tab, `buildPlanTable` filters out withdrawn rows unless **Show excluded** is
on, marks the rest `Grid::dimmed` so they draw struck through, and fills
`planSummary_[]` for the band above the grid. The columns come from
`planColumnsFor(tab)` and the cells from `planCellsFor(tab, row)`, which is where the
0.19 split lives: Cleanup and Quarantine stage exactly the files their report listed,
so both use the shared seven (`core/ReportColumns.h` through `displayColumnName`) and
the tab shows one table whichever half of the job is in front; Duplicates, TV and
Movies stage file changes on top of per-group / per-series reports, so those keep
`action / file / to / why` and the band names the table on screen. A staged
quarantine row's `to` is rebuilt with `quarantineDirFor(media_type, reason)` so the
plan shows the reason folder, and its explanation is the staged `finding` - falling
back to `detail`/`reason`, with the release outcome bracketed on a failed or withdrawn
row, because that is where a person goes to read why a row is dimmed. The check box in
a plan row is the exclusion, not a selection: clicking it calls `togglePlanExclusion`,
which excludes or restores that one change and reloads.

The Split Files tab is neither a plan tab nor an ordinary report tab: its rows come
from the program's own split tables. `loadSplitTables` reads `split_sources` and
`split_chunks` into two `PlanTable`s using the same `splitSourceCells`/`splitChunkCells`
and `splitEncodeCells` helpers that build the jobs' reports, so the grid, the CSV and
the database are the same shape by construction; `showSplitView` then puts one of the
three into `plans_[TAB_SPLIT]` - the sources, one row per planned episode file when
**Show each episode** is ticked, or the last encode run when **Show encode run** is.
The switch is not drawn until a run has reported something to show, which is why
`applyJobPlan` rebuilds the toolbar after an encode pass. A finished split run wins
over the stored rows for the source view
(`reportScript_[TAB_SPLIT] == kSplitScript`), because a dry run reports without staging
anything and its report is the fresher answer, but the episode rows are read back from
`split_chunks` either way: that is what shows what is waiting after a restart, and what
an interrupted encode pass resumes from. An encode run's report is the exception - the
pass rewrites the chunk rows themselves (`done`, `failed`, measured, encode seconds), so
both the run view and the episode view are re-read from the database afterwards rather
than kept from the table the job returned.

The grid header is an input surface. `Grid::headerColAt` answers which column a
point in the header band sits over and `Grid::edgeColAt` which column's right
border it is grabbing (within a few pixels), so `onLButtonDown` tries the border
first - a width drag - and only then the sort; `WM_SETCURSOR` shows `IDC_SIZEWE`
over a border and the header divider is drawn in the accent colour while the
mouse is near it. `MainWindow::sortByColumn` flips the direction when the same
column is clicked twice, and because a plan row means something (`planVisible_[]`
maps a grid row back to the staged action behind it) `buildPlanTable` permutes
that index list with the rows, through `sortTableRows`. Sorting compares with
`naturalCompare` (`core/common`), which reads digit runs as numbers - the order
episodes have in your head - and folds case and the two path separators; it is in
the core so the test binary can reach it. Widths live in `colWidths_`, keyed by tab and column
title, so each tab keeps its own layout; `Grid::maxColumnWidth` caps a drag (or a
fit-to-content double-click) at 2,400 px (`kGridMaxColumnWidth`) and never lets a
column below 44 px - the ceiling is a number, not the room the grid has, since the
body scrolls sideways. The sort column and
direction are per tab as well (`tabSort_`), restored when a tab is selected.

That per-tab state is stored by *name*, not by index, and it outlives the run:
`tabSort_` holds the column's title and the direction, `colWidths_` the widths, and
`applyWindowSettings` / `rememberWindowSettings` move both into `config.json`
(`grid_views`, one entry per tab keyed by the tab's lower-case name) - read at
startup, written when a sort is clicked, a column is fitted, a width drag ends and
a log drag ends. Storing the name matters because the same tab shows different
columns at different times (a plan before it is built, a report after):
`sortIndexFor` resolves the remembered name against the columns actually on screen
and returns -1 when there is nothing to sort, so the table keeps the order the job
built rather than sorting by an unrelated column. Window state is read-modify-write
through `cfgMgr_.load()` like the dry-run switch, because the file may have been
edited while the window was open.

One row is excluded from any sort: `pinnedTailRows(tab)` is 1 for the Dashboard,
whose last row is the **TOTAL** of the counts above it, and `sortTableRows` sorts
only the rows before that tail and puts the tail back on the end in its own order.
A total belongs under the rows it totals, so sorting the Dashboard by `count`
descending gives the biggest count first and 67,588 still last.

The log pane's height is the user's. `layoutWidgets` gives the log `logHeight_`
pixels and the grid the rest, clamping `logHeight_` between `Theme::kMinLogHeight`
(60 px) and `logHeightMax_` - what this window can spare while leaving the grid
usable - so a height saved in a tall window shrinks instead of crushing the grid in
a short one. The gap between the two is `logGrip_`, eight pixels tall and drawn as a
line with three marks in the middle so the handle is visible before it is grabbed;
`overLogGrip` is the single hit test for the grab, the double-click, the highlight
and the `IDC_SIZENS` cursor in `WM_SETCURSOR`. `onMouseMove` moves the divider
(dragging down shrinks the log), `onLButtonUp` writes the height out, and
double-click calls `resetLogHeight` to go back to `Theme::kLogHeight`.

Scrolling is the dialogs' business now, not the main window's: a settings page is a
window whose height comes from `contentHeight`, capped by the work area, and when the
cap bites `settingsMaxScroll(pageH, bodyH)` says how far the rows may go while
`settingsThumb` says where the thumb sits in the 8 px track at the right edge and how
tall it is - `kSettingsThumbMin` (30 px) whatever the overflow, so a page four screens
deep still has something grabbable. The dialog's `onWheel` moves it 40 px a notch
(`kSettingsWheelStep`); a thumb drag and a click on the bare track go through the same
`setScroll`, which clamps to the range and calls `positionControls`; and
`positionControls` is the only thing that knows where a child window is, moving each
`EDIT` with `SetWindowPos` and hiding the ones outside the body with `SW_HIDE` and
showing them again with `SW_SHOWNA` - not `SW_SHOW`, because re-showing a field the
user is typing in must not take the focus back. The same offset goes into the paint
pass, so a row cannot be drawn where its control is not. That arithmetic is in
`gui/SettingsForm.h` rather than in the window procedure for the same reason
`GridScroll.h` exists: `mo_tests` links `mo_core` and cannot reach a window, and a
setting that becomes unreachable on a short screen is a bug nobody would see until a
page grew.

Widths that were saved in a wide window are trusted, not rescaled: `layoutWidgets`
re-reads every column's width from `columnWidth()` (the width the user set, or the
default for that column name) and then calls `Grid::clampScrollX()`, which only
brings the sideways scroll back inside the range the current widths allow. Until
0.16 that same pass called `Grid::fitToAvailableWidth`, which scaled every column by
one factor so the list always fitted the window - which meant a `file_path` column
could never be wide enough for a long path, and a layout built in a wide window
arrived in a narrow one shrunk. (That scaling had itself replaced taking the shortfall
off the widest column alone, which collapsed a 548 px `file` to the minimum beside an
untouched 430 px `why`.) All of the sideways arithmetic - the column area (the grid
less the vertical track, whose 10 px is always reserved so a layout does not move when
a bar appears), the strip the check column keeps for itself (`gridPinRight`) and the
area the scrolling columns are cut to beside it (`gridScrollAreaWidth`), whether a
column is worth drawing at a given scroll (`gridColumnShows`), whether the bar is
needed, the body height it costs, the scroll range, the thumb's width and place, and
how far a dragged border has left the view - lives in
`src/gui/GridScroll.h`, header-only, because `mo_tests` links `mo_core` and cannot
reach `src/gui/Widgets.cpp` - which is also why `src/gui/SettingsForm.cpp` and
`src/gui/SettingsPages.cpp` are built into `mo_core` rather than into the window
target: a settings page can be checked, and its heights and scroll measured, without
a window. `tests/test_grid_scroll.cpp` drives
that header, including a copy of `Grid::dragColumnTo`'s loop so the past-the-edge
growth and its exact return are checked without opening a window. Drawing follows the
same rule the settings dialogs follow: the header band, the row band and the thumb
band are
each clipped with a `gp::Region`, so a column that has slid past the grid's edge
cannot paint over the window beside it. Inside the grid the row band is drawn in three
passes - every row's background at the full width, then the scrolled columns clipped
to `gridPinRight..areaRight()`, then the check boxes in their own strip - because the
check column is pinned by that clip and by nothing else: until 0.21.1 the cells were
drawn from their scrolled left edge with no clip and the boxes were drawn first, so a
wide `file` column scrolled its own tail across the boxes it was supposed to leave
alone. The boxes come last for the same reason: if a clip is ever wrong again, the
box is the thing that stays on the screen.

The rows' bar (0.19) is that header's arithmetic turned through a right angle -
`gridMaxScrollY`, `gridVThumbHeight` (proportional, floored at `kGridMinThumb` so a
5,000-row plan still has something grabbable, equal to the track when the rows fit),
`gridVThumbTop`, `gridVFirstFromThumb` (a clamped inverse, so a pointer dragged outside
the track stops at the first/last page instead of wrapping), `gridVPageStep` (3/4 of the
visible rows) and `gridVPageFirst`. `Grid` owns the geometry on top of it:
`yTrackRect`, `thumbRect`, `thumbContains`, `yTrackContains`, `beginThumbDrag`,
`dragThumbTo`, `pageScrollY` - which is what replaced the copy of the thumb maths that
`MainWindow::onMouseMove` used to carry inline. Hit-test order is the behaviour:
`onLButtonDown` tries the column borders, then the sideways thumb and track, then the
vertical thumb and track, and only then `rowAt()`. The track lies over the grid, so a
click there used to reach the row hit test - it selected or withdrew a row and left the
view where it was, which is exactly how "the vertical scrollbar is not working" was
reported. `gridPointInRect` is half-open on both edges for the same reason: the pixel
between a thumb and its track must belong to one gesture, not two. `WM_SETCURSOR` gives
the vertical thumb `IDC_SIZENS`, the hint that the strip at the right edge is a bar and
not another column.

Column *words* are in the same header-only spirit: `src/gui/ColumnTitles.h` maps a
report column's name to the label the grid draws (`displayColumnName`: `file_path` →
`file`, otherwise `_` → space, idempotent) and to its default width
(`defaultColumnWidth`: 60 px for `id`, 430-460 px for the path and sentence columns),
so `columnWidth()` has one source for the fallback and a job can add a column without
touching the GUI. It is a header because `mo_tests` links `mo_core` and cannot reach
`src/gui/Widgets.cpp`, and the mapping is worth checking: the staged table and the
report table are only comparable by header if translating a header twice is a no-op.

The edge growth is a **timer**, not a mouse handler, because a pointer parked at the
edge of the window stops sending messages: `Grid::edgeScrollWant()` reports how far the
dragged border has left the view, and `MainWindow::updateColumnEdgeTimer()` arms or stops
a 120 ms `WM_TIMER` (`kColumnEdgeTimer`) on that answer at every step of the drag, at the
end of the timer's own step, and when the drag ends. One step feeds the same
`Grid::dragColumnTo` a mouse move would, so the width always comes from
`gridDraggedWidth(startWidth, pointerX, startPointerX, scrollX - dragStartScroll, cap)`:
recomputing from `scrollX` rather than accumulating is what makes a border dragged out
and back land on exactly the width it started at. Every drag also takes the mouse
(`setDragCapture`, at each of the four arms - log divider, column border, vertical thumb,
horizontal thumb - and released in `onLButtonUp` once the drag flags are down), and
`WM_CAPTURECHANGED` ends whatever drag is live, so a drag that loses the pointer still
finishes instead of following the cursor forever.

`LogView` measures its rows from the **bottom** edge: `y` starts at `rc.Y +
rc.Height` and each line is drawn in the band above it, so the newest entry sits
flush against the bottom of the panel and exactly `visibleLines()` (`rc.Height /
kLineHeight`) lines fit below the top border. Starting that loop one line-height
higher - which is what it did - left a blank line under the newest entry and pushed
the oldest one over the top of the panel, across the divider and into the grid. The
same `visibleLines()` bounds the wheel scroll (`scrollBack <= lines.size() -
visibleLines()`), so scrolling back can never empty the bottom of the panel, and a
positive notch looks back through older lines, matching the grid's wheel above it
(which is why the grid call passes `-notches` and the log call passes `notches`).

The progress bar is driven by **counts**, not by a percentage: `JobContext::report
(done, total, label)` derives `frac` in one place (`src/core/Jobs.h`) and hands the
UI a `JobProgress{frac, done, total, label}`, which `JobRunner` posts as
`PostedProgress*` in `WM_APP+2`'s `lParam`. The worker drops a tick when nothing the
bar prints would change - both counts the same **and** the same label - because a
per-file job reports per file and every tick would otherwise queue a repaint; a
season boundary in TV organize leaves the counts where they are and changes only the
name, and that tick is worth posting. The CLI throttles by percent instead (one line
per half percent) and resets its throttle whenever the total changes, since a second
phase restarts at 0 and would otherwise print nothing at all.

A crawl has no total before it crawls, so scan and cleanup make one with
`countCrawlTargets` (`src/core/Jobs.cpp`): an enumeration-only pass over the same
tree with the same extension filter, no stat and no probe, which answers Cancel as
it goes and reports `n, 0` as it counts so the bar's stripes move. That costs one
extra directory enumeration per root, which is what buys a real percentage for the
crawl itself.

Each phase announces itself with `report(0, total, phase)` before its loop, because
a bar left at the previous phase's `481 of 481` while the next phase's setup runs
reads as a finished job - and because a per-item report at the **end** of a loop
body never fires for the iterations that `continue`: TV organize's planning loop
counted only the files that got a plan, so a dry run that skipped the unmatched
files reported nothing for the whole phase. Counting at the top of the body, whether
or not the file ends up in the plan, is what makes the count agree with the total.

The wording is `formatProgressText` in `core/common.cpp` rather than a method on the
widget so it can be tested without a window; `formatProgressTextWithLabel` prefixes
the phase name, and `ProgressBar::draw` measures it with the bar's font and falls
back to the numbers alone - the label is what gets dropped when the bar is too
narrow, never the counts. On completion `MainWindow::onAppDone` closes the bar at
100% only for a job that actually finished; a cancelled or failed job keeps its last
counts. (That snap used to be unconditional, and the handler read `m->ok` **after**
`delete m`, so a cancelled job showed a full bar - the same message pointer, freed
and then read.)

The process is not DPI-aware (no manifest), so all coordinates are in
96-dpi space; consequently fonts use `UnitPixel`, not `UnitPoint`, or
text would scale by the real display DPI and overflow the layout.

GDI+ requires `objidl.h` before `gdiplus.h` because the project defines
`WIN32_LEAN_AND_MEAN` globally (which strips the COM headers `windows.h`
would normally pull in).

## CLI mode

The executable is a WIN32 subsystem program. `--cli` attaches to the
parent console (`AttachConsole`) only when the standard handles are
missing; when output is already redirected to a pipe it is left alone, so
piping and `>` redirection work. Note MSVC's `wcout` streams UTF-16
natively — do not `imbue("C.UTF-8")`, that locale name is invalid on
MSVC and the call blocks.

## Deviations from the Python original

- **guessit**: the Python version leans on the `guessit` library for
  arbitrary release names. It is not ported. `NameParse` implements the
  deterministic rules that cover the overwhelming majority of names
  (`SxxExx` anywhere, the episode marker spelled out as `S01EP11`, a 4-digit
  season that is really the year the season first aired (`S1950E01`, how
  cartoon shorts get catalogued), `(19xx|20xx)` year detection, delimiter
  normalization, scene dot-underscore patterns). Anything it cannot
  resolve confidently goes to the LLM fallback (when enabled) and
  otherwise into the review queue — the same escape hatches the Python
  version used.
- **`titles_match_strict`**: the Python `common.py` defines this
  matching function but no Python script ever calls it (dead code).
  The port implements it as `TextMatch::titlesMatchStrict` because the
  C++ TVDB candidate selection and the movie-match validation use
  strict matching deliberately.
- Log file names and report names follow the Python pattern
  (`<job>-<timestamp>.log`, `<plan>_<timestamp>.csv/.json`) rather than
  being byte-identical, but content columns match.
- **Addition, no Python counterpart**: the `quarantine` job (see
  *Quarantine: what may leave the library*). The Python scripts could
  quarantine junk, duplicate losers and explicit `decisions.json` entries,
  but nothing in them dealt with files that are broken or unnameable, so
  those rows stayed in the library forever.

## SHA-256 note

`Hashing.cpp` contains a self-contained SHA-256. During bring-up the K
round-constant table had transcription errors that were found by
comparing against `Get-FileHash`/`certutil` and re-deriving the constants
from first principles (`frac(cbrt(prime))`). The canonical vectors in
`tests/test_hash.cpp` (`abc`, the 56-byte two-block case, and 1,000,000
`a` characters) guard against regressions; do not edit the table by hand.
