# Testing

## Running

```
cmake --build build --config Debug --target mo_tests
build\Debug\mo_tests.exe        # prints "<n> checks, <failures> failures"
ctest --test-dir build -C Debug # runs the same binary as test "unit_tests"
```

Current status: **6541 checks, 0 failures**, up from 0.21.0's 6420: the extra case is
the pinned check column of 0.21.1 - the 24 px strip the check boxes keep when the
columns scroll sideways, the area that is left for the columns beside it, and which
columns are worth drawing at a given scroll. The total is lower than 0.19.1's
14,346 because a suite went with the thing it tested: when the Settings tab was
replaced by the settings dialogs, `test_settings_layout.cpp` and
`gui/SettingsLayout.h` were deleted with it, and that file's sweeps over window
heights, log heights, scroll offsets and Advanced-block column layouts were the
bulk of those checks. What covers the same ground now is `test_settings_pages.cpp` -
the pages, the fields, the measured row heights and the dialog's own scroll
arithmetic, in `gui/SettingsForm.h`. 0.19.1 added 57: the short-file cut cases in
`test_split_files.cpp` and the name spellings and folder-layout cases in
`test_nameparse.cpp`. Earlier deltas, for reference: 0.20.0 to
0.21.0 added 98 - which rows on a settings page carry a folder check, what the
badges say, and the encoder's folder being the whole lookup; 0.19.0
added 280 - the rows' bar geometry and the report column labels in
`test_grid_scroll.cpp`, the "what each rule says about a file" case in
`test_quarantine.cpp`, and the staged `media_type` / `finding` round trip in
`test_plan.cpp`. (The total still moves by a check or two with the machine: the
empty-**HandBrakeCLI folder** case only runs where an encoder can be found.)

The suite is a tiny dependency-free harness (`tests/harness.h`:
`CHECK`, `CHECK_EQ`, counters) driven from `tests/test_main.cpp`. No
network and no real media files are required: the unit tests cover pure
logic plus a temp-directory-backed SQLite/file layer. The four
end-to-end quarantine cases are the exception - they use scratch trees
under `%TEMP%` and skip themselves when ffprobe/ffmpeg are missing.

## Files and coverage

| File | Covers |
|---|---|
| `test_util.cpp` | UTF-8 ↔ UTF-16 round-trips, string helpers, stamps, and `naturalCompare` - the grid's column sort: digit runs read as numbers (`Season 2` before `Season 10`, `S1E9` before `S1E10`), leading zeros not making a bigger number (`E01` equals `E1`, `E007` before `E8`), 20-digit runs that must not overflow, case folded and `\` equal to `/`, a prefix sorting first |
| `test_textmatch.cpp` | title normalization, similarity thresholds, the documented containment rule (`Breaking Bad` vs `Breaking` matches) |
| `test_nameparse.cpp` | rule-based parser: `SxxExx` variants (incl. scene version suffixes such as `S01E21v2`), year detection, delimiter cleanup, release-naming scrub (encode markers such as `1080p`, `WEB-DL`, `[Bluray-1080p]` are cut from the title), title-edge leftovers (`S01e01-Title` → no leading `-`, trailing ` - v3` cut), season-dir regex `^(.+?)\s*\((\d{4})\)\s*S(\d{1,2}|(?:19|20)\d{2})\s*E(\d{1,4})$`, ambiguous names → needs-review; **series-name derivation**: `splitShowAndEpisode`, `folderHints` (series/year/season/episode-count from `Show (1999) S04 E24`, layout folders rejected, `levels = 0` disables, a season directory that carries both a subtitle dash and season markers - `Show - Subtitle (2025) S01 E12 (complete)` - keeps the subtitle in the series name), `seriesNameCandidates` order and the `split_titles`/`folder_series`/`raw_title_first` switches, season/episode taken from a season directory (`Episode 11 - Title`, `07 - Title`) with `parse_folder_seasons` off/on; **season directory names**: strict and loose agree on `Show (2001) S02 E24`, and the loose parser also reads `Show () S01 E`, `Show (2023) S01 E12 (complete)`, `Bewitched Season 2 1080p h265`, `Scrubs 2001 S1`, `Futurama S04 E24 (1999)` and a bare `Season 2` (empty show, matched by season), keeps brackets inside a name (`The Office (US)`), and rejects `Video`, `TV`, `Season 1999` and a bare `2` in both forms; and the two spellings the release-naming rules used to miss: the episode marker written out after the season (`S01EP11`, `S01 EP 04`) resolving to season 1 episode 11/4, and a **4-digit season that is really the year the season first aired** (`Tom.And.Jerry.S1950E01...` → season 1950 episode 1, `S2024 EP12` → 2024/12) - with `S1234E01` staying unresolved, because only a plausible year is accepted into the season slot rather than any four digits; and the 0.19.1 spellings, each one a name this library could not read: **the episode word on its own** (`Slow Start Episode 01` → episode 1, no season, and the `[BDRip` left by cutting at `1080p` gone with the release tags), **a number between two dashes** (`Dark Gathering - 001 - Yayoi Hozuki`, `Fairy Tail 100 Years Quest - 017 - Strength To Live` → episode 1/17 with the episode title still in the title field) while `Apollo 13 - The True Story` keeps no episode because nothing dashes the 13, **space-separated trailing bracket groups** (`CASTLE TOWN DANDELION - 09 (BD 1080P HI10 FLAC) [B6B9A1EF]` → episode 9), the **trailing bare number inside a season directory** (`Assault Lily Bouquet 01` under `… S01 E12` → S1E1, and no folder season means no episode invented), and the **season spelled with four digits in the folder** (`Tom And Jerry (1940) S1940 1080p BluRay…` + `Tom And Jerry 02.mkv` → season 1940 episode 2, and `parseSeasonDirName` on `Tom And Jerry (1950) S1950 E14` → 1950/14); **what the folders say the file is** - `Encode HD 3\The Lost Boys.mkv` is `MOVIE` at 0.7 with no year and no review flag, `Encode HD Queue`/`Encode HD 720p` are the same folder family and name no series (`folderHints` returns no series for them), `Video` decides nothing so an anime under `Video\Anime Series (unsorted)` is still `UNKNOWN`, `Movies\Apollo 13.mkv` is a movie rather than episode 13, and `parse_movie_folders` off reproduces the 0.18 row exactly |
| `test_path.cpp` | sanitizing illegal characters, template rendering, `shortenName` (incl. `keep_extension`), the long-path `\\?\` prefix and its exact trigger - 259 characters fits unprefixed, 260 does not, because `MAX_PATH` counts the terminating NUL - including the `\\?\UNC\` variant a library on another machine needs, and that short UNC paths (the usual case for a share) get no prefix at all |
| `test_identity.cpp` | one canonical spelling per library path: `canonicalPath` folding the host only (`\\BMANSKE-PLEX-PC\Plex-K` → `\\bmanske-plex-pc\Plex-K`, share case preserved), a local DNS suffix dropped, a numeric host replaced by the name it resolves to and left alone when DNS has no answer or no resolver is given, the `\\?\` / `\\?\UNC\` prefix reduced to the plain name, separator tidying (`\\h\s\a\\b\.\` → `\\h\s\a\b`, a volume root staying `C:\`), and that switching the feature off returns the 0.5.2 behaviour exactly; `numericHostName`; the four spellings one share answers with on the measured LAN (IP, bare name, FQDN, mixed case) agreeing case-insensitively; `canonicalizeRoots` over a mapped-letter root, two spellings of one root (crawled once), a root listed as both source and Plex (read as Plex), and a local volume left alone; `rekeyStoredPaths` merging the hazard that started the change (one file stored as `\\192.168.1.3\Plex-K\…` and `\\BMANSKE-PLEX-PC\plex-k\overflow\…` → one row, keeping the parsed row and its hash, rewritten to the spelling the scan uses), the second pass being a no-op, two files under one root staying separate, a deeper configured root winning the prefix, a row under no configured root keeping its own root rather than a guessed one, and the off switch leaving two spellings in place; `remoteRootAsUnc` against every mapped network drive this machine has (`Z:` → its share, folders below the letter preserved) - it checks nothing when the machine has no remote letters, and it is the test that caught `WNetGetConnectionW` being asked for `Z:\` instead of `Z:` |
| `test_hash.cpp` | SHA-256 against canonical vectors: `"abc"`, the 56-byte two-block boundary case (`248d6a61…06c1`), 1,000,000 × `a` (`cdc76e5c…12cd0`) — cross-verified with `Get-FileHash`/`certutil` — plus small-file streaming edge cases |
| `test_db.cpp` | schema init, upserts, status updates, cache tables, actions log |
| `test_fileops.cpp` | move/copy with collisions, quarantine layout, empty-dir removal (temp dirs), and `long paths`: folders built past 260 characters plus the exact 259/260/261 boundary, each created, stat'ed, hashed and deleted through the file helpers - the regression for the scan reporting "Cannot stat" and skipping the file, since MSVC's `<filesystem>` and stream open both refuse an unprefixed path that deep |
| `test_scoring.cpp` | duplicate ranking: height/bitrate weights, preferred audio/sub bonuses, keep-winner selection and group sort order; duplicate grouping keys, incl. TV rows grouped by the **derived series name** (`Scrubs - My Golden Girl` + `Scrubs` → one `Scrubs / S2E12` group) and that group disappearing with `dupes_use_series` off; `adoptReparse` never downgrading an already-resolved row; `tvRowSelection`: only rows whose review reason the tv job can fix are considered, and the two metadata failures join only when `tv_retry_unmatched` is on (3 of 8 rows off, 5 on, against a temp database) |
| `test_ffprobe.cpp` | deep ffprobe JSON parsing (`parseProbeJson`): profile/level (`level` 41 → 4.1), HDR transfer characteristics (`smpte2084` → `HDR10`, `arib-std-b67` → `HDR Vivid`), pixel format, per-track language/title/default disposition, `und` for an untagged track, an all-`und` audio list staying unknown; a real anime rip (2 audio tracks, one default, subtitle titles that say `Signs/Songs`) and a store-bought m4v (no subtitles, one default audio track) round-trip through the database, including the `audio_tracks` / `sub_tracks` text encoding and `levelValue()`; the schema migration itself - a database created with an older column set gains `source_kind`, `video_profile`, `video_level`, `video_hdr`, `video_pix_fmt`, `audio_tracks`, `sub_tracks` and `tmdb_genre_cache` on open, existing rows are stamped `source`, and the columns land in the order the reader expects; and the time one probe is
allowed (`probeBudgetSeconds`, `probeLimitsFrom`, `pathOnShare`, `probeFileSize`,
`describeSize` / `describeBudget`): the minimum applied to a small file, a share
read at 30 MB/s against a local volume at 60, a 1.4 GB file (the live case: 93 s),
a 50 GB file (2,164 s on a share, 1,098 s locally), a file whose size is unknown
getting the minimum, the margin and spin-up terms working independently, junk and
boundary rates (a zero or negative rate still leaves the probe real time to run),
the one-day ceiling on an absurd size, and the timeout text quoting its own
arithmetic; `pathOnShare` over a UNC path, `\\?\UNC\`, a local volume with the
`\\?\` prefix, a relative path, an empty path and a real local file; and
`probeFileSize` reading a real temp file, reporting 0 for a missing one |
| `test_plex.cpp` | the copy-preference rules the Plex comparison scores with: `isPreferredH264` (High@4.1 yes, HEVC no, High at another level no), the codec rule as a pair-level override (`codecRuleWins` decides against a non-H.264 copy, stays silent between two H.264 encodes), the height targets for movies and TV with `plex_movie_height` / `plex_tv_height` changed, audio language and default-track scoring, the subtitle rules including "no subtitles costs nothing when the default audio is already a preferred language", the anime set (signs/songs track wanted, default-track rule differing between an original-language audio and an English dub), `localTitleKind` (CJK audio, CJK title, an `Anime` folder segment; not the bare word in a file name; a CJK track that is neither the default audio nor the majority of the tracks - a dubbed release - does not make a title anime), `defaultAudioLanguage` / `defaultSubtitleTrack` falling back to the first track when no disposition is set, `buildPlexPairs` pairing (one Plex row + one uncurated row per title, only-one-side groups dropped, the duplicates job's ranking picking the side), and the `tmdb_genre_cache` get/put round-trip including an "unknown" answer that is not asked again; and the pair verdict itself (`decidePair`): the codec override beating a higher score, same-hash copies deciding "identical copy", equal scores tying, and the "same size, unverified" note that appears when the copies are equal in size but one side has no quick hash to compare |
| `test_config.cpp` | config load/save round-trip, secrets precedence (env > `config_local.json`), defaults, the nested `advanced` block (incl. saving it back) and the flat-key fallback for hand-edited files; the seven quarantine keys (defaults, `advanced` + clamping of `quarantine_max_share_percent` to 0..100 and of the five probe keys - `probe_timeout_seconds` to 5..86400, `probe_local_mb_per_second` and `probe_share_mb_per_second` to 1..10000, `probe_margin_percent` to 0..1000, `probe_spinup_seconds` to 0..3600 - including junk and missing values falling back to the defaults, and all five surviving a save/load round trip) and the five language keys (defaults, `advanced` + flat form, `Wrong language` present in `quarantine_reasons`, save/load round trip) and the three no-dialogue keys (defaults, `language_silent_year_before` clamped to 0..9999, title list in both forms, round trip), plus `loose_season_dirs` (on by default, flat-key fallback, round trip), `plex_drives` (both list forms) and the ten Plex switches plus the two target heights (defaults, `plex_movie_height`/`plex_tv_height` clamped, save/load round trip); and the home folder (`copyUserFiles` between two temp folders copies the config, the secrets, the database and nested log folders while leaving the source alone, and answers 0 when there is no config to bring over; every derived anchor re-rooted onto a second home; `MEDIAORGANIZER_HOME` winning over the default and the default naming `MediaOrganizer`) with `data_dir` (round trip, trailing separator ignored, blank and separator-only values falling back to `<home>\data`, config file staying in the home); and the window state the GUI writes (`log_height` default 130 and round trip, `grid_views` per tab - sort column by name, direction, and the column widths - surviving a save/load, a tab that remembers only a sort keeping the default direction, and hand-edited junk in those keys - a string height, a view that is not an object, widths that are words - being ignored in favour of the defaults) |
| `test_quarantine.cpp` | the quarantine job: selection per switch (`quarantine_unusable` / `_unrecognized` / `_unparseable_names` / `_low_confidence`, and `verify_probe` setting each candidate's flag), unusable-beats-ambiguous-beats-language precedence and stable path order, finished rows and the quarantine/destination/temp roots excluded, `pathUnderAny` (case, `/` vs `\`, `\\?\` prefix, `H:\QuarantineX` not matching `H:\Quarantine`), `classifyProbeFailure` (a probe that ran out of time or whose pipe stalled is `Unverified` - the file is left alone and named with the allowance that ran out - while a tool-side failure, a file-side failure and a clean probe stay distinct; the timeout text it is given is the size-and-source wording the program writes), `shareCapExceeded` (at-cap allowed, 0/negative disables, real-library ratios), the language rule (`normalizeLanguage` for `en`/`en-US`/`english`/`fre`/`GER`/`chi`/`und`, `parseLanguageList` dedup + blanks, `isUnknownLanguage`; `classifyLanguages` per row: English dub usable, English subtitles usable, neither unusable, `und`-only and no-probe-data rows unknown; and each of the five switches flipping its own decision, incl. a trimmed `quarantine_reasons` falling back to `Unresolved`), the no-dialogue exception (`zxx` audio, a year below `language_silent_year_before` with `officialYear` as fallback and the cutoff exclusive, `titleMatchesAny` substring/dot/dash/wildcard matching over parsed title, official title and file name, and the exemption switch itself), and 4 end-to-end runs on `%TEMP%` trees: ambiguous rows move only in apply mode (plan in dry run, `QUARANTINED` + `Unresolved` + new path afterwards), an apply run over the share cap fails with nothing moved (same run allowed in dry run, and applies with the cap at 0), a genuinely broken `.mkv` is re-probed and moved while an ffmpeg-generated playable file marked `File Corrupt` is kept and its row refreshed to `PARSED` (those two skip themselves when ffprobe/ffmpeg are absent), and language rows are planned with category/reason/destination checked in dry run and moved to `TV\Wrong language` in apply mode while the dubbed and subtitled rows stay put (apply mode stages, and `applyStagedPlan` releases), and the sentence the report says about each file: `quarantinedFileColumns()` is the seven names `id, file_path, size, media_type, action, quarantine_reason, to` with no `reason` among them and `quarantinedFileColumnCount()` agreeing with the list, and every rule produces a non-empty finding beginning with its own category - the probe variants say what the scan saw, the unrecognized rule names the extension, the low-confidence rule quotes the title it guessed with its percentage, and a candidate with nothing further to add still names its rule |
| `test_stale_rows.cpp` | the inventory-row prune job: `libraryRoots` covering source roots, Plex roots and the three write roots (a file the TV job moved is stored under the destination, so it must not read as stale); `stalePathRows` selection - a sibling folder of a configured root, a share that left the source list and a row with no root stored are stale, while rows differing only in case, a `\\?\` prefix, a trailing separator, or a stored root *wider* than a configured one are not, and a config that names no root makes nothing stale; `staleRootCounts` grouping by root with rows and bytes; and three end-to-end runs on a `%TEMP%` database - the switch off refuses even in apply mode, a dry run names the rows (`PlanTable` filled, the CSV written to `data\reports`, no row deleted) and the same run in apply mode deletes only those rows, keeps rows under the source and destination roots, writes two successful `DROP_ROW` entries plus the dry run's `REPORT` to `actions_log`, and then has nothing left to do; an empty source list refuses with the rows intact |
| `test_plan.cpp` | the review step: staging a job's proposals and their count, an excluded change never being staged again (and the log naming how many were suppressed), one job's plan surviving another job's staging, releasing one `MOVE` (file moved, row rewritten to the new path, its `drive_root` following the destination root, the release recorded in `actions_log`), releasing a `QUARANTINE` (file filed under `TV\Unresolved`, row `QUARANTINED`, review queue entry cleared), `RENAME_DIR` released **before** the moves that follow it (the rename rebases `file_path` and `drive_root` for every row under it, and the later move still finds its file), the refusals (a dry run refuses both a single release and the whole plan with nothing touched, a staged `DELETE_FILE` is refused from a plan and stays pending, an unknown action is refused), a released row disappearing while a failed one stays with its reason, a `done` row not being pushed back to pending by the next plan, withdrawing one change dropping it from **every** job's plan and keeping it out of later runs until it is restored, `clearPlanActions` discarding the waiting rows while the exclusions survive, and `releasePlanWithoutReview` doing nothing while `review_planned_changes` is on, releasing the plan inside the job when it is off, and never in a dry run, and the two columns (0.19) a staged row needs to look like the report that staged it: `media_type` and `finding` survive staging and reading back next to `file_id` and `bytes`, `detail` is left alone for the release that has not happened yet, and a row staged without them reads back empty rather than invented |
| `test_tvdb.cpp` | TVDB v4 `/search` payload parsing against a captured live response: string-serialised ids (`"tvdb_id": "73871"`, `"id": "series-73871"`), numeric payloads, missing optional fields, non-object entries |
| `test_split_encode.cpp` | the encode pass (`core/SplitEncode.h`) against a stand-in encoder, so the command, the measuring and the batch rules are all checked without HandBrake: **the command** - the eleven arguments in order, `-o` naming the `.part.mp4` rather than the planned name, both range arguments carrying their unit (`seconds:32.000`, `seconds:622.583`) because a bare number is silently ignored and the whole file is encoded, `--stop-at` being the **duration from** `--start-at` and not the plan's `stop` (the 654.583 end position would cut the part short by the intro), a chunk starting at the first frame still spelling its unit, a chunk with no length not producing a negative duration, and the preset name travelling as the user's own; **the part name and the tolerances** - `partPathFor` not mistaking a dot inside `show.s01e02` or `a.b.c.mkv` for the extension, `encodeToleranceSeconds` being 3% above the 200 s crossover and the 6 s floor below it (and 6 s for a zero-length ask), and `existingOutputToleranceSeconds` staying tighter than the encode tolerance by construction; **the verdict** - all eight ways one encode can end: good run and length within tolerance (`done`, publish), good run and the whole-file length instead (the bare-number bug: `failed`, `not published`, and the part is garbage rather than a partial output so it is not kept), a clean exit that wrote no file, a file that cannot be measured, a tool that never started (naming HandBrakeCLI), a non-zero exit quoting its code, a timeout naming its allowance, and a cancel (`cancelled`, `keepPart`, "stopped while encoding", so the row does not look like it needs attention); **"already on disk"** - `outputLooksDone` refusing a 4 MB file that measures exactly right, one that cannot be read, one 20 s off the plan, and one that does not exist, and accepting 598.5 s and 602.5 s against 600 s; **long paths** - `tooLongForEncoder` false at 259 characters and true at 260 and a local path never long; `rootsToMap` offering the folder that holds the file before the share and a local volume's roots ending at `C:`; `shortSourceFor` rewriting a deep UNC path through a map to its own folder (`X:\<file>`, under the limit), matching that map whatever case the inventory spelled the share in, leaving a path alone when the map does not cover it *or* when the path is already short enough for the tool, and - when a map helps but still cannot get under the limit - returning the shorter spelling anyway so the caller can report its length rather than the longer one; `mapForPath` reusing a known map with **no** call to `makeMap`, otherwise asking for the deepest root first, moving to the next letter when a mapping is refused (P: taken, Q: made, and the map that worked reported back), and answering empty when nothing can be made so the caller explains instead of encoding a file the tool cannot read; **flagged cuts** - `skipFlaggedChunk` true for a flagged chunk with the switch off, false for a measured one or with the switch on; **the report's shape** - `splitEncodeColumns` and `splitEncodeCells` agreeing on the width, the columns a person actually reads after a long run being there (`episode`, `status`, `encode`, `notes`), the episode token in the first cell, the encode time rounded into that column (`422` for 421.5 s) and a chunk that has not been encoded having an empty one; **the batch, end to end** - two parts of one source both `done` with their planned names on disk and their part files gone, every range argument spelled, one log per chunk named for its episode in the log directory, results coming back in input order because the caller writes them onto the chunk rows by id, a second pass over the same plan costing **no encoder call at all** and reporting `already on disk`, a flagged chunk `skipped` with no file created and the same chunk `done` once `encodeFlagged` is on, a chunk that fails once being rescued by the second pass (exactly two calls), a chunk that fails past the last pass staying `failed` with the encoder's code in its note and no output appearing, and a cancelled batch attempting nothing further and reporting the chunks that were never reached as `cancelled` / "not reached" rather than `failed`; **one chunk's own files** - a part that measures the wrong length being deleted so neither it nor the planned name is left behind, the same chunk then encoding right and appearing under its planned name with the tmp name gone, a part a killed run left being published with **no encoder call** and an "earlier run" note, a truncated part (measuring 120 s against 622 s) being refused and the chunk encoded from scratch, an output folder three levels deep being made, a share that will not answer ending as a `failed` row naming the output folder rather than a crash, and a source too long for the tool being reported with "too long for the encoder" in its note when no mapping could be made; and **no encoder** - `checkEncoderFolder` answering the one question, the same one the Encoding dialog's badge is drawn from: a folder holding the exe answers with that exe (its trailing separator spelled either way) and is not badged, a folder that is not there badges `Missing`, a name that is a file badges `Not a folder`, a folder with no `HandBrakeCLI.exe` in it badges `No HandBrakeCLI`, each with the sentence the dialog's footer and the activity log repeat; a named folder being the whole lookup, so `encoderPath` answers empty for all three of those instead of falling back on `Program Files\HandBrake` (the 0.18.1 regression: an installed HandBrake used to replace the build the user named); and an empty row never badged, searching instead, and whatever it finds being HandBrakeCLI.exe |
| `test_split_files.cpp` | the split-file job (`core/SplitFiles.h`), end to end except for ffmpeg itself: **the name** - the SuperKitties release that started the feature (prefix, title region, season, the two episodes, and `1080p`/`DDP5.1`/`H.264-LAZY` kept out of both), `E29E30`/`E01-E02`/`E01.E02`/`E01 - E02` all reading as two parts while one number stays one episode, a three-episode release whose series comes from its folder (year, resolution chatter and the folder's own `S03` stripped off), a year inside the prefix (`Aquaman.1967`) kept for naming and pulled out of the TVDB query, `parseSplitName` answering nothing for a movie or a plain season name, and the part-count bound (`splitPartCount(1,9)` is 4, not 9 - a twelve-episode label is a numbering slip); **the detector's inputs** - `blackdetect` text parsed (`black_start`/`black_end`, junk lines ignored), intervals merged only across a gap of 2 s and from unordered input, the three scan windows for a long file (head, `D/2±window`, tail) against one whole-file window under 900 s and nothing at all for a file with no duration, and `cutOptionsFrom` carrying the five config numbers with their clamps; **the cut plan** - seven cases with worked numbers, all of them taken from the audited pipeline: a 7-minute first episode with an intro, a seam and credits (31.417 / 473.625 / 1270.000), no intro found (a note, and the front of the file kept), a credit bumper inside the tail window losing to the last black, three episodes and two real seams, a streaming master with no black at all (flagged, proportional), estimated cuts switched off (no plan and the reason), a soft fade found only by the looser second pass (with the proof that it is asked about a window around each target, not the whole file), a soft seam reported inside the credits refused, a candidate pool that fits only by landing far from every target rejected in favour of the proportions, and the short-file edge the 0.18 entry left as a limitation (0.19.1): **one black gap in a five-minute file is cut through its middle** (`0 / 150 / 300`, flagged, with the note naming the collision) instead of reported as unplannable, an intro black plus that same gap keeps the intro cut and drops the credits edge (`26 / 150 / 300`), a long file still keeps both edges and no notes, and the surviving error message says how long the content span was and what it needed (`40.0 s of content, 160 s needed…`); the arithmetic helpers (`runtimeRatios` - even, skewed, an unknown runtime forcing an even split; `seamTargets` following the content span rather than the clock); **the naming** - `sanitizeEpisodeTitle` to the dot form (a `/:?` becoming `-` or nothing, runs of spaces collapsed), `episodeToken` widening for a three-digit episode, `splitTitleRegion` splitting `A.-.B`, `A AND B`, `A & B` and a dotted `A!&B!` but refusing a region with two separators of the same kind; **TVDB against the label** - the release labelled `S01E29E30` whose titles are TVDB's E30 and E31 renumbered with a note, no TVDB list falling back to the label's numbering and the release's own titles, a partial list keeping the label's numbers while naming what it can, and a three-part label matched to only two titles reporting that rather than guessing; **the outputs** - `splitOutputDir` mirroring the source under `<root> - Output`, under `split_output_root` when set, and beside the source when the file is under no root, and `buildChunks` naming each part `<prefix>.S01E29-<Episode.Title>.mp4`, never giving two parts the same path (TVDB does list one name under two numbers) and falling back to the bare token with no prefix or no title; **the shared shape** - the grid, the report and the database all coming from `splitSourceColumns`/`splitChunkColumns`/`splitSourceCells`/`splitChunkCells`, with the source row's episode label and the chunk row's measured-length note in the cells; and **the two tables** - the source row round-tripping through `split_sources` (keyed by path, so a second pass updates it, and dated by the database when the caller left the stamp empty), chunks replacing cleanly, `setSplitChunkOutcome` recording a finished encode with its measured length and encode time, `replaceSplitChunks` **keeping a `done` row** while a renumbered sibling is re-planned, a dropped chunk keeping its record of the file it made, and `splitTallies` counting planned/done/flagged for the tab's summary line |
| `test_logview.cpp` | the activity log's row window (the arithmetic the log pane draws with, checked without drawing): a line is 18 px so a 129 px pane holds seven rows; fewer lines than rows leaves the blank space at the **top** with the newest line flush against the bottom edge; more lines than rows shows the newest seven and they fit between the top border and the bottom edge (the overflow bug: the loop started one row above the edge and drew one row too many, over the divider into the grid); wheel up looks back through older lines three to a notch and stops at the oldest line that fits, so the bottom row is never blank; wheel down and a new line return to the newest; and a sweep over the pane heights between the 60 px floor and a window-sized 554 px, line counts either side of a full pane, and scroll positions in both directions, checks that the drawn rows never cross the top border and always reach the bottom edge |
| `test_progress.cpp` | what the progress bar prints and where its numbers come from (the wording and the arithmetic, checked without a window): `formatProgressText` gives the percentage to two decimals with the counts behind it (`18.27%  -  12345 of 67588 complete`), the decimal places that keep a 1-in-67,588 step moving where a whole-number percent would sit still, a count that walked past a total changed mid-job still reading 100% rather than 250%, a bare percentage when a job has a fraction but no counts, the label when it has neither, and nothing at all before the first report; `formatProgressTextWithLabel` puts the phase in front of the numbers (the TV job's series lookups and its file planning are separate counts, and the name is what keeps the second `0 of M complete` from looking like a restarted job) and falls back to the short line when there is no label or no counts; `JobContext::report` passes the counts through and derives the fraction there, so a job cannot disagree with its own bar - total 0 or a negative count means no fraction, an overshoot is clamped, and a context with no callback at all survives every report |
| `test_settings_pages.cpp` | the eight settings dialogs' pages and the arithmetic one of them draws with (`gui/SettingsPages.cpp`, `gui/SettingsForm.h`, checked without a window - this is what replaced `gui/SettingsLayout.h` and `test_settings_layout.cpp` when the Settings tab went): **the pages** - every page name answers a table and an unknown name answers nothing rather than a blank window that looks like a bug; every row on every page names the `Config` member it edits (member pointers compared in pairs, which is the only comparison they support), so no row is a decoration and no setting is stranded off every page; **no key belongs to two pages**, which is what would let one dialog's OK undo another's; every value `Config`'s constructor defaults falls inside the range the row declares, so no stepper or field starts out of bounds; **exactly three rows carry a command** - Test LLM, Test TVDB, Test TMDB - and all three are on Connections, the page whose fields they exercise; **a row's buttons come from what the row holds** (`rowButtonsFor`, `rowButtonLabel`): a number gets `-` and `+` and nothing else does, a path or list gets its picker (`...`, or its own caption), an action gets its label, a plain row gets none, and no button on any page is captioned empty - the defect caught here is real: a page whose early rows carry pickers used to caption a later row's steppers `...`, because the label was looked up by the nth button on the page rather than by the row's own button list; **reading and writing a field** (`itemText`, `applyItemText`): an integer and a decimal parse, spaces around a real number are typing rather than part of the value, `12abc` / an empty string / spaces alone are not numbers, a refused row is named in the error and left untouched, an out-of-range value is clamped to the limit exactly as `Config.cpp` clamps it on load (`99999` becomes the ceiling, and the field then shows the ceiling back), a list is `;`-joined and split with blanks and trailing separators dropped, a checkbox reads its flag, and the one row with its own getter and setter - the data folder, which shows the resolved path and stores nothing when that is the default - round-trips through the same code; **measured heights** (`rowHeight`, `contentHeight`): 32 px for a field row, 25 for a switch, 30 for a heading, 20 for a one-line note and 15 for each line after it, a note that wraps being taller and never cut, and the page total leaving room for the heading band the dialog draws, since that total is what sizes the window; **the scroll** (`settingsMaxScroll`, `settingsThumb`) - nothing to scroll while the page fits and the thumb is the whole track, a page that hangs below the body scrolling by exactly what hangs and not one pixel further, swept over body heights and every offset in range, the thumb staying inside the track at both ends and never below its 30 px grabbable minimum however long the page; and `formatNumber` - an integer never spelled with a decimal point, `0.6` staying `0.6` in a two-decimal field, and a stepped value not drifting into `0.6500000000000001`; **which rows are asked about a folder** - six on Library paths (the two drive lists, the three destinations, the data folder) and three on Encoding (the encoder's folder, the split roots and their output), and no preset, number or title list on any page is; **what a folder answer means** (`checkFolderPath`, `checkFolderList`): empty is a setting rather than a problem, an existing folder answers either spelling of its trailing separator, a volume root is a folder, and a leaf folder not made yet under one that is made is fine because the job filing into it makes it - while a file badges `Not a folder` and names the part that is in the way when the path runs through it, a path whose drive or share cannot be opened badges `Unreachable` and quotes that path in its sentence, and a list counts its unusable entries into one box (`1 bad folder`, `2 bad folders`) naming them; and **the encoder row** labelled **HandBrakeCLI folder**, picking a folder and answering the badge words `Missing`, `No HandBrakeCLI` and, for the empty row that means "search", nothing |
| `test_grid_scroll.cpp` | the grid's sideways scroll (`gui/GridScroll.h`, checked without a window): the area the columns are drawn in - the grid less the vertical track's 10 px, which is reserved whether or not a thumb is drawn there, so a column layout never jumps sideways when a job adds enough rows to need one - and the body height the sideways bar costs, never taking the visible row count to zero; when that bar is needed (columns exactly as wide as the view are not an overflow, one pixel more are); the scroll range and its clamp, whether the range moved because a column was widened or because the window was narrowed; the thumb - as much of the track as the view is of the list, its 24 px grabbable floor, and a sweep of every scroll position proving it is never drawn outside the track at either end; a border drag **inside** the window (the border stays under the pointer, the column grows by exactly the pointer's travel, nothing scrolls, and shrinking by the same amount brings the width, the scroll and the border straight back with nothing left over); a border drag **past the right edge of the view**, which is the complaint this answers - parked 10 px outside, the border stays pinned under the pointer while the column keeps growing, at most 10 px per message, until it is wider than the view itself (476 → 776 px in an 800 px view, the view at 190 of its 200 px of range), and dragging back to the point it was grabbed leaves the column exactly as wide as it started, the scroll home at 0, with no drift; and the floor and ceiling on a width - the 44 px minimum, the 2,400 px maximum that lets a double-click fit size `file_path` to a path longer than a window, a cap below the floor not being a way to make a column disappear, and the ground the view covered during a drag counting exactly as if the pointer had moved that far; **the rows' bar** (0.19), the same arithmetic turned through a right angle - a thumb as tall as its track when the rows fit, proportional otherwise, never below the 24 px floor however long the plan, the thumb inside its track at the top, the bottom and every sampled scroll position between for a spread of plan sizes, scrolling down never moving it up, and grabbing it at either end of the track landing on the first and last page rather than somewhere near them (a pointer dragged outside the track is clamped, not wrapped); a page click stepping three quarters of the visible rows, repeated page clicks walking to the end without overshooting into blank rows, and page-up at the top staying put; and the half-open edges that make a thumb and the track beside it claim a shared pixel exactly once, which is what separates a click that moves the view from one that selects the row drawn underneath. It also checks **the pinned check column** (0.21.1), the part that used to be missing from the draw pass: the strip's right edge (`gridPinRight`) at both `checkWidth` 24 and 0, the area the scrolling columns are cut to (`gridScrollAreaWidth`) dividing the grid's width exactly between the strip, the columns and the vertical track at every grid width tried and being the columns' area less the strip, and `gridColumnShows` over a sweep of scrolls of a 900 px column across a 964 px view - a column wholly behind the strip or wholly off the right edge is not drawn, one touching either boundary from inside is, and the area the clip leaves is exactly the room between the strip and the end of the columns' area. The same file checks the **words a report column is drawn with** (`gui/ColumnTitles.h`): `file_path` reads `file`, every other name has its underscores turned into spaces, translating twice changes nothing (so a report header and a staged header can be compared), the sentence column starts out wider than the number columns, and both spellings of a path column are wide enough to read a path |

## Environment isolation

`test_config.cpp` clears and restores `TVDB_API_KEY`, `TVDB_PIN`,
`TMDB_API_KEY`, and `OPENROUTER_API_KEY` via `_putenv_s` so developer
machine keys cannot leak into assertions, and does the same for
`MEDIAORGANIZER_HOME` before checking what the default home is.

Every end-to-end case takes its scratch folder from `scratchDir(tag)` in
`harness.h`, which names it `<tag>_<stamp with microseconds>_<pid>` under
`%TEMP%`. The second-resolution report stamp on its own was not enough and had
already bitten once (documented in `test_quarantine.cpp`): starting
`mo_tests.exe` and then `ctest` back-to-back put both runs in the same folder,
and the second run reported phantom failures in whichever tests touched it - a
leftover file looked like a name collision, an existing `old.db` already had the
*new* schema so the legacy-`CREATE` assertion failed first, and the failure count
changed from run to run. The folder rule now belongs to the harness instead of to
each test; the suite has been run 16 times back-to-back, Debug and Release, with
0 failures each time. The scratch tree is also only removed *after* the database
handle and the run's log file are closed - `fs::remove_all` fails on an open log
file, which is what left those leftovers behind in the first place.

## Integration smoke test (manual)

The full pipeline was verified against generated fixtures: ffmpeg-made
720p/1080p clips, an exact duplicate copy, a `.tmp` junk file, and a
fake `.mp4` text file, driven through `--cli scan / cleanup / duplicates
/ tv / movies / review` in dry-run mode, plus a GUI session (tab
switching, job run, grid population). Network-dependent steps (TVDB,
TMDB, LLM) were exercised against the live APIs; failure paths (invalid
key) surface as `FAILED:`/warning log lines rather than crashes.

## Network layer (manual, live endpoints)

The WinHTTP layer cannot be covered by the unit tests: the failure mode
that mattered (`WinHttpQueryHeaders` buffer size passed as `0`) produced
no error and no crash, it just left `HttpResponse::status` at `0`, which
silently disabled TVDB login, TMDB matching and the LLM fallback at the
same time. The regression test is a small program in `tests/probe_network.cpp`, built by
CMake as `mo_probe_network` (it is **not** registered with CTest, because it
needs real keys and internet access):

```
cmake --build build --config Debug --target mo_probe_network
build\Debug\mo_probe_network.exe        # reads the home folder (%APPDATA%\MediaOrganizer,
                                        # or MEDIAORGANIZER_HOME); a path argument overrides
```

Expected: `PASS` for `TVDB lookup` (matched series with a usable id, a
season map and episodes), `TMDB lookup` (matched id) and `LLM
reachability` (endpoint answered). A status of `0` in any line means the
HTTP layer is broken again, not that the credentials are bad. The TVDB
check deliberately requires `id>0` **and** a non-empty season/episode
map: the v4 API serialises `tvdb_id` as a string, and reading it as a
JSON number matched the right show while leaving `id=0`, so the name
match alone was not enough to catch it (that is what made every
`/series/{id}/extended` call a 404). (The retired v3 TVDB endpoint
answers 401 for valid v4 keys - ignore it.)

## Probe throughput check (manual)

`ffprobe` failures are easy to mistake for corrupt files. Two checks
separate the two causes:

- scan log cadence: a healthy scan logs several files per second; one
  line every `probe_timeout_seconds` (180 s by default, the floor under the
  allowance each file's size and source work out) means the probe plumbing is
  deadlocking;
- run `ffprobe -v error -show_format "\\?\C:\path\to\file.mkv"` by hand -
  a genuinely broken file reports `EBML header parsing failed` /
  `Invalid data found` and exits 1 in well under a second.

A file that answers for its size and timestamp but never for its contents is a
third case, and the awkward one: `Get-Item` is instant, a sequential read does
not finish, and ffprobe stays silent for 60 s no matter how small
`-probesize`/`-analyzeduration` are made. Measured on one 1.4 GB file on an SMB
share: metadata instant, a 300 s read without a single chunk returned, ffprobe
silent at 60 s with a 5 MB probe size - and its own seek-based probe sometimes
answering **170 s** later with `no video stream or zero duration (file
corrupt?)`, sometimes not at all. Two things follow. The timeout has to be
generous enough that a slow-but-answerable file still gets a real verdict (which
is why the default stays 180 s), and it has to be survivable when the answer
never comes: the file is named in the log and left alone, and the run goes on.
The candidates are sorted by path, so a run that dies on a probe dies at the same
file every time - which looks, in the GUI, exactly like a job that does nothing.

## GUI smoke test for the drives editor (manual/scripted)

The drives editor (the window titled `Edit Source drive roots - the folders the scan
reads`) was verified by
driving the real `MediaOrganizer.exe` with synthetic mouse input and
screenshots (PowerShell + user32 `SetCursorPos`/`mouse_event` +
`System.Drawing` screen capture). Since 0.20 it is opened from a settings dialog
(**File > Settings > Library paths** → the **Source drives** row → **...**), and it
was checked there, with a second dialog open behind it, rather than from the old
Settings tab. Verified behaviors: the **...** button
opens the modal; row selection loads "Current entry"; Update Entry,
Add New Entry, duplicate/blank rejection, Move Up/Move Down (with
edge-button disabling), Remove Entry, Add From Folder picker, OK
writes the `;`-joined list back into the dialog's row, Cancel
discards, reopening re-parses the field, and cancelling the **dialog** after an
accepted list edit still leaves `config.json` untouched.

Automation gotchas discovered (worth keeping in mind for re-runs):

- Keep display scaling at 100% and move the main window to (0,0);
  its client origin is then screen (8,31). A settings dialog is a separate
  window, so do not carry the main window's coordinates over: enumerate the
  dialog's `Edit` children, read each one's client rect, and click a row's
  buttons relative to that field's right edge (a picker sits 24 px right of a
  list field, a number's `-` 15 px and `+` 41 px right of its field).
- Real `mouse_event` clicks are reliable; `SendMessage(WM_LBUTTONDOWN)`
  works for the main window's custom hit-testing but not for the
  dialog's child controls.
- `SetForegroundWindow` fails intermittently (foreground lock); attach
  to the foreground thread (`AttachThreadInput`) before clicking.
- Cross-process `LB_GETTEXT`/`WM_GETTEXT` reads on these controls are
  unreliable; verify state visually via screenshots.
- The dialog EDIT positions its caret at 0 after `SetWindowTextW`;
  select-all with real Shift+Ctrl+End key events before typing.

## GUI smoke test for the folder badges (manual/scripted)

Every folder row on a settings dialog is asked whether its folder can be used, and a
row that cannot wears a red badge with white words (0.21.0). Verified against the real
`MediaOrganizer.exe` with `WM_COMMAND`, `WM_SETTEXT` and screenshots, on a throwaway
`MEDIAORGANIZER_HOME` whose `config.json` still used the key as 0.20.0 and earlier
wrote it - `split_handbrake_path` naming the exe, one destination on a share that is
not there, and the quarantine folder naming a file:

- **Library paths** opened with `\\not-here-0-21\share\Movies` badged `Unreachable` and
  the quarantine file badged `Not a folder`, while the TV destination, the source drive
  and the data folder (not made yet, under a folder that is) wore nothing. Retyping the
  Movies field as `C:\Users` and moving the caret took its badge away and left the
  quarantine one.
- **Encoding** read the old exe path as `C:\Program Files\HandBrake`, unbadged, and its
  `...` button opens a folder picker. Typing `C:\Windows\System32` badged that row
  `No HandBrakeCLI` and wrote under the fields
  `"C:\Windows\System32" holds no HandBrakeCLI.exe. Point the row at…` - the sentence is
  the one the encode job logs, cut at the last word that fits the footer.
- **Cancel** left `config.json` byte-identical. **OK** stored `split_handbrake_dir` and
  dropped `split_handbrake_path`, and wrote to the activity log
  `Saved, with 2 folder setting(s) marked in red: "\\not-here-0-21\share\Movies" cannot
  be opened, and neither can the drive or share it is on.`

More automation gotchas, found re-running this on the dialogs themselves:

- `WM_SETTEXT` fills a field but the dialog treats the check as happening when the
  field is *left*. A scripted check has to move the caret for real: a
  `WM_KEYDOWN`/`WM_KEYUP` `VK_TAB` pair posted to the edit that has focus does it.
  `SetFocus` called from another process answers NULL and does nothing.
- Cross-process `GetWindowTextW` on these fields answers empty, so their contents are
  read off the screenshot; on the statics (a badge, a label) it works, but the P/Invoke
  must be declared `CharSet = CharSet.Unicode` or only the first character comes back.
- A badge is its own `STATIC` child and a marked field is shortened by its width, so
  the field's rect has to be re-read before clicking beside it - the `...` button of a
  row that gained a badge has moved left.

## GUI smoke test for the pinned check column (manual/scripted)

The check column keeping its own strip while the columns scroll sideways (0.21.1) is
mostly a drawing question, and `test_grid_scroll.cpp` can only answer the arithmetic
half of it. The other half is a screenshot. Recipe, on a throwaway
`MEDIAORGANIZER_HOME`:

- Make the fixtures with `ffmpeg -y -f lavfi -i "color=c=navy:s=320x240:d=1" -t 1`:
  six one-second clips with rule-parsable names (`Bewitched.S02E24.mkv`), so a scan is
  a few seconds and no language-model call is in the way. A text file named `.mkv` is
  not enough - the scan probes what it inventories, and each unreadable file waits out
  its ffprobe timeout.
- The grid shows the last job's report, so run `MediaOrganizer.exe --cli scan` before
  opening the window, to put rows in it.
- Widen a column the way a drag does: write
  `grid_views.inventory.column_widths.path = 900` into `config.json`, then resize the
  window to 980 x 600. The column no longer fits and the sideways bar appears.
- Scroll it with the sideways wheel: `PostMessageW` of `WM_MOUSEHWHEEL` (0x020E) over
  the grid with delta `±120 * n`. `WM_MOUSEWHEEL` with **Shift** does the same thing.
- The grid is one drawn widget, not child windows, so the evidence is screenshots at
  scroll 0, one notch out and at the far end: the boxes, the rule line down the strip
  and the divider stay where they are while the columns move under them, and a column
  cut at the line shows its tail (`TV` becomes `V`) instead of covering the boxes.
- On a plan tab the plan is staged by the session that ran the job, so the window has
  to run it (**Organize TV**) - a `--cli tv` from another process stages nothing - and
  `organize_partial_seasons: true` is what lets six singles from different series
  stage at all. Then click at `x = 12`, inside the strip, on a row's `y` while the
  view is scrolled: the box fills, the row dims and is struck through from the strip's
  edge, and the click landing there is the other half of the proof.

## Real-library dry run (manual/scripted)

The engine was evaluated end-to-end in dry-run mode against the real
library (9,478 video files on two external USB drives: `H:\Overflow\Video`
and `Q:\Video`): `scan -> cleanup -> duplicates -> tv -> movies -> review`,
first with the LLM fallback off, then with it on, then the metadata jobs on
the fixed engine. Measurements and the defect backlog are in
`docs/engineEvaluation.md`, together with the 0.2.3 re-measurement of the
same library after the series-name fix; the fixes they produced are
recorded under **0.2.1**, **0.2.2** and **0.2.3** in `docs/history.md`.

Automation notes for re-running it:

- Launch each `--cli` job as its own process:
  `Start-Process -FilePath MediaOrganizer.exe -ArgumentList '--cli','scan','--dry-run'`
  `-WindowStyle Hidden -RedirectStandardOutput ... -Wait`. Invoking the exe
  in-proc and piping it into `Select-Object -First N` looks like a hang: the
  shell stops draining the pipe and the child blocks in `WriteFile`. Piping the
  output into a PowerShell variable can swallow it entirely for this
  GUI-subsystem exe; redirect to a file (`cmd /c "… > out.txt 2>&1"`) or use
  `Start-Process -RedirectStandardOutput`.
- A scratch run needs `MEDIAORGANIZER_HOME` pointed at a throwaway folder, or it
  reads and writes the real home (`%APPDATA%\MediaOrganizer`) - config, keys,
  database and logs included. Everything the run produces, including
  `data\logs\` and `data\reports\`, follows that folder; without the override the
  logs land in `%APPDATA%\MediaOrganizer\data\logs\`, not in the build folder.
- A job that deletes **inventory rows** (`prune-rows`) is measured against a copy of
  the real library rather than against the real library: `config.json`,
  `config_local.json` and `data\media_inventory.db` go into a throwaway folder, that
  folder is `MEDIAORGANIZER_HOME`, and only the copied config is edited. Every
  number in `docs/engineEvaluation.md` for that job came from such a run, and the
  live inventory was never opened by it. Note that even a dry run writes to the
  database it is pointed at (one `actions_log` row, and the `data\reports\` list),
  so "dry run" is not by itself a reason to aim a scratch run at the real home.
- Trust `data\logs\<script>-<stamp>.log` over stdout; stdout only carries
  progress lines and the final `DONE:`/`FAILED:` line, and stdout is written
  in the console code page, so read the log **files** as UTF-8 before
  judging any non-ASCII text in them.
- Sanity-check probe throughput from the scan log cadence: a healthy scan
  logs several files per second (ffprobe itself is ~0.1-0.5s per file). If
  the log advances once per probe timeout, the probe plumbing is deadlocking
  or the disk is thrashing - that is how the ffprobe pipe deadlock surfaced.
- Drive state can be diffed between runs by copying `data\media_inventory.db`
  aside and comparing `status` / `parse_source` / `review_reason`
  breakdowns; nothing in dry-run mode touches the media files themselves
  (`actions_log` stays empty).
- Reading a dry-run metadata result: `tvdb_id`, `tmdb_id`, `official_name`
  and `episode_name` stay NULL, because the engine only writes them when a
  move is actually applied. Match rates have to come from
  `status`/`review_reason` and the `[TVDB]`/`[TMDB]` lines in the job log,
  and the intended actions from `data\reports\organize_*_plan_*.csv`.
- `duplicates` only considers `PARSED`/`PLANNED`/`UNKNOWN` rows, so its
  result depends on job order: running it after `tv`/`movies` on this
  library dropped the population from 8,788 files to 5,938.
- Run `scan` first when comparing releases: a scan re-parses file names
  (0.2.3 onwards), which is how a parser change reaches an existing
  inventory - 4 s for 9,478 rows with a warm ffprobe cache, no re-probe.

## Quarantine dry run against the real library (manual/scripted)

```
MediaOrganizer.exe --cli quarantine          # dry run is the default
```

Measured (0.3.0, defaults: unusable + both name rules on, unrecognized off,
`verify_probe` on, cap 25%):

| Category | Rows | Size |
|---|---|---|
| unusable (`File Corrupt`) | 6 | 14.6 GB |
| ambiguous - `Unparseable filename` | 17 | in the 154.9 GB below |
| ambiguous - `Low-confidence parse` | 67 | in the 154.9 GB below |
| **plan total** | **90** | **169.5 GB** |

- All 6 unusable files failed the confirmation probe again with the same
  ffprobe errors as at scan time (`EBML header parsing failed`, `Invalid
  data found when processing input`, `no video stream or zero duration`) -
  0 rescued, so no false positives on this library.
- 90 / 9,478 = 0.95% of the inventory: well inside the 25% cap, which only
  refuses an **apply** run anyway.
- Nothing moved: no `quarantine_dir` was created on any drive, and
  `actions_log` stayed empty.
- Cross-check the plan against the inventory afterwards -
  `data\reports\quarantine_quarantine_<stamp>.csv` and the log
  `data\logs\quarantine-<stamp>.log` list every candidate with its reason,
  and `SELECT status, COUNT(*) FROM media_files GROUP BY status` is
  unchanged.
- The GUI shows the same 90 rows in the Quarantine tab grid (id, file, size,
  media type, action, quarantine reason, to - the same seven names the report CSV
  writes, and the same seven whether the tab is holding that report or the staged
  plan; `quarantine reason` is the rule plus what it saw).

Measured again on 0.4.0 with the language rule switched on
(`quarantine_wrong_audio_language: true`, its four sub-switches left at their
defaults, `Wrong language` added to `quarantine_reasons`):

| Category | Rows | Size |
|---|---|---|
| wrong audio language | 1,217 | 823 GB |
| unusable + ambiguous (as above) | 90 | 169.5 GB |
| **plan total** | **1,307** | - |

- 1,307 / 9,478 = 13.8%: still inside the 25% cap.
- Re-deriving every planned language row straight from the inventory columns
  found **0 rows that should not have been selected** (no row in the plan has
  an English audio or English subtitle tag), and the mirror check confirms the
  rescues: 1,140 rows were left alone because of an English subtitle track,
  893 because of an English audio track.
- Strict variants, measured from the same inventory with a model of the rule
  (they are the reason these are switches): subtitles ignored → 2,331 rows
  (24.6%, 3.2 TB - the share cap would refuse the apply run); untagged
  subtitles left alone → 486 (5.1%); untagged audio also flagged → 1,454
  (15.3%).
- Nothing moved again: `quarantine_dir` still does not exist on disk.

## Split-file detection against the audited pipeline (manual/scripted)

The detector is a port, so its test is comparison rather than assertion: the Python
pipeline that produced `C:\Users\brad\Documents\OpenCode\Split-File Encodes` was audited
over 907 sources (final audit `good=1669`, `wrong=0`, `missing=0`) and wrote
`work\cutpoints.csv` - one row per source with its duration, part count, the cut points
and the notes. Any port that disagrees with that file is wrong somewhere.

The run is done without touching the live config: the live `config.json` and
`config_local.json` are copied to a scratch home, `data_dir` is repointed there,
`source_drives`/`plex_drives` emptied, `split_roots` set to a few folders of
`\\bmanske-plex-pc\Plex-K\Overflow\Split File Encodes`, and
`MEDIAORGANIZER_HOME` pointed at the copy.

```
build\Debug\MediaOrganizer.exe --cli split --dry-run
```

Folders chosen to cover the classes rather than the count - broadcast encodes with real
black seams (Billy & Mandy S05, S01), three-episode releases (Woody Woodpecker S03), and
a file that cuts on a soft fade:

| Folder | Files | Result |
|---|---|---|
| Billy and Mandy S05 | 4 | every cut point equal to `cutpoints.csv` to 0.01 s |
| Billy and Mandy S01 | 8 | same, including the one `soft_fade_detect` row (also flagged here, `seams found by soft fade scan`) and the `end_to_eof; even_split_fallback` row (`content taken to file end; even split at the runtime proportions`) |
| Woody Woodpecker S03 | 13 | same, all three-episode files, four bounds each |

**29 of 29 source files matched to the hundredth of a second**, and the two the
reference flags are flagged here for the same reason. The comparison is what caught the
one real bug in the new code: `runtimeRatios` was normalizing a `1.0` per part instead of
each part's own runtime, so every target for a two-part file landed inside the intro, the
seam search was rejected, and each file fell back to an estimated cut - visible
immediately as `32.00,61.65,1336.67` where the reference says `32.00,654.58,1336.67`.

The same folders were then run in apply mode (which for this job means "stage the plan":
no media file is written in 0.17), and the tab's two views were checked on the live
window - four source rows with their cut points, eight episode rows under *Show each
episode* with the TVDB titles, and the same rows still there after closing and reopening
the program.

## Encode pass against a real encoder (manual/scripted)

The encode job's unit tests use a stand-in encoder, which is the only way to check the
command, the verdict and the batch rules quickly. The end-to-end question - does HandBrakeCLI
honour this command line, and does the verification notice when it does not - needs the real
thing, so it was run once against a synthetic sample in a scratch home:

```
# sample: 300 s of picture with an intro black, one seam black and a credits black
ffmpeg -f lavfi -i "color=...:duration=300" -f lavfi -i anullsrc ... ^
    -vf "drawbox=...,drawbox=...:enable='between(t,22,24.5)',...149,156...,...283.5,287..." ^
    "Sample Show.S01E01E02.Two Halves.1080p.WEB-DL.mkv"

set MEDIAORGANIZER_HOME=<scratch>          # config.json with split_roots, split_handbrake_dir
build\Debug\MediaOrganizer.exe --cli split --apply          # stage the plan
build\Debug\MediaOrganizer.exe --cli split-encode --dry-run # what would it cost
build\Debug\MediaOrganizer.exe --cli split-encode --apply   # encode
```

What has to come back, and did:

| Step | Result |
|---|---|
| detect | `cut points 24.50,152.50,283.50`, `part lengths 128.0,131.0`, status `ok` - the three drawn blacks found as the intro, the seam and the credits |
| dry run | `2 episode file(s) staged, 2 would be encoded (4 minutes of media)`, a report written, nothing encoded and no chunk row touched |
| apply | two files, `Sample Show.S01E01.mp4` measuring **128.011 s** and `Sample Show.S01E02.mp4` **131.019 s** against planned 128.000 and 131.000, both rows `done`, both `.part.mp4` gone, 8 s wall clock for the pair |
| chunk log | `logs\split_encode\S01E01-part1.log` opening with `REM "...\HandBrakeCLI.exe" -i ... --start-at seconds:24.500 --stop-at seconds:128.000 --preset-import-gui --preset BHP-720p` |
| re-run | `Nothing to encode: all 2 planned episode file(s) are already done` - no encoder call at all |
| bad encoder path | `FAILED: HandBrakeCLI.exe was not found at the configured path "..."`, the outputs already made untouched, and nothing new made |
| a second pair in the same folder | dry run reports `2 would be encoded ..., 2 already done`; apply encodes only the two new chunks (7 s) |

**Which encoder gets used** (added in 0.18.1, after the CLI build went into
`Program Files\HandBrake`). Four more synthetic pairs, staged one pair at a time so each
run had exactly two chunks to do, with **HandBrakeCLI path** changed between them:

| **HandBrakeCLI path** | encoder the chunk logs name | result |
|---|---|---|
| empty | `C:\Program Files\HandBrake\HandBrakeCLI.exe` | six chunks `done` in 22 s, nothing left as `.part.mp4` |
| `…\tools\HandBrakeCLI-1.9.2.exe` | that file, and only that file | `done`; **128.000 s** and **131.000 s** for cuts 1.11.2 publishes as 128.011 s and 131.019 s - a second build passing the length check, which is what the tolerance band is for |
| `…\HandBrakeCLI-NOPE.exe`, with the real 1.11.2 in the same folder | nothing | `FAILED`, 0 new files, 0 part files, chunk rows untouched |

The middle row is the one that mattered: before 0.18.1 a configured path that did not
exist fell through to `PATH` and `Program Files`, so a batch could be encoded by a build
nobody chose, and the only evidence was the exe named in the chunk log. A configured path
is now the whole lookup.

Two things worth knowing before repeating it. The sample has to be long enough for the
detect pass to find an intro black *and* a credits black in its scan windows: a one-minute
clip with a single gap collapses the content span and is reported as *content span too
short to split*, which is an honest error row rather than a wrong cut. And the sample's
blanks must be drawn as real black frames - a `fade` to a dark blue is not black to
`blackdetect`, and the whole file then reads as one black interval.

The same pass through the window: the **Split Files** tab with its **Encode Episodes**
button, a dry run reporting into the grid, an apply run encoding two chunks and switching
the grid to the run report, **Show encode run** appearing only after that run and
switching back to the per-episode rows (which now carry the measured length and the
encode time), and the two new Settings rows plus the two new Advanced numbers rendering
unclipped at 1500x980 and, when the window is 1000x740, reachable by the wheel, the
thumb and paging the track.

What that pass became in 0.20.0, and what was actually done by driving the built
window: every tab clicked and screenshotted; the window taken to its new 980×600
floor, and then asked for 900×500, which it refused, with the tab strip ending where
the eleven tabs end; a dialog opened for each of the eight settings pages, sized to
its own page, and closed; the save round trip checked against a scratch
`MEDIAORGANIZER_HOME` - **Cancel** leaving `config.json` byte-for-byte unchanged, a
typed non-number refused with the row named and the dialog staying open, `99999`
stored as that row's 255 ceiling, OK writing only its own page's keys, and the four
keys landing in `config_local.json` rather than `config.json`; a folder list typed
into a dialog's row coming back in `config.json` as exactly those entries after
**OK**; **Test TMDB** and **Test TVDB** from the Connections dialog running as jobs
and writing their log files; one number row's `+` clicked three times (0.6 to 0.75)
and its `-` clicked forty, stopping at the row's 0.05 floor rather than below it;
the drives editor opened from a dialog's list row and cancelled without touching the
config; and the About box read off the executable in front of it - artwork, version
and build stamp, the stamp moving on a rebuild that only re-embedded the artwork.
