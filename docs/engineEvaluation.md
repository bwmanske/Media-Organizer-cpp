# Engine Evaluation on the Real Library

Evaluation of the ported engine (v0.2.1 + v0.2.2) end-to-end against a
real media library in **dry-run mode** - no media file was moved, copied
or renamed (`actions_log` stayed empty for every run).

## Method

| | |
|---|---|
| Library | 9,478 video files: `H:\Overflow\Video` (8,487 files, 24 TB external USB HDD) and `Q:\Video` (1,101 files) |
| Sequence | `scan` → `cleanup` → `duplicates` → `tv` → `movies` → `review`, run as `MediaOrganizer.exe --cli <job> --dry-run` |
| Passes | 1. before the 0.2.1 fixes; 2. after the fixes, LLM fallback off; 3. re-parse with the LLM fallback on; 4. metadata jobs - aborted, this is where the TVDB id defect showed up; 5. metadata jobs on the 0.2.2 engine; 6. `duplicates` + `cleanup` again, to A/B the title scrub |
| Measurement | `data\media_inventory.db` copied aside between passes and diffed on `status`, `parse_source`, `media_type`, `review_reason`, `parsed_title`, ids and cache tables; job logs read as UTF-8; the plan reports under `data\reports` |
| Also measured | title cleanliness (encode markers surviving in `parsed_title`), scan/probe throughput, per-call LLM latency and yield, duplicate grouping before/after the scrub |

Inventory snapshots: `baseline_nollm.db` (before), `evalA_nollm.db`
(after 0.2.1, LLM off), `evalB_withllm.db` (after 0.2.1, LLM on),
`evalC_partial_tvdbbug.db` (aborted metadata pass), `evalD_meta.db`
(metadata jobs on the 0.2.2 engine), `evalE_dups.db` (duplicate re-run).

## Inventory after each parse pass

| metric | before 0.2.1 | 0.2.1, LLM off | 0.2.1, LLM on |
|---|---|---|---|
| total files | 9,478 | 9,478 | 9,478 |
| `PARSED` | 8,788 | 8,852 | **9,322** |
| `NEEDS_REVIEW` | 684 | 620 | **150** |
| `SCANNED` (probe failed) | 6 | 6 | 6 |
| `media_type` TV / MOVIE / UNKNOWN | 6,466 / 2,328 / 684 | 6,598 / 2,260 / 620 | 7,166 / 2,292 / 20 |
| `parse_source` RULE / LLM / NONE | 8,794 / 0 / 684 | 8,858 / 0 / 620 | 8,858 / 620 / 0 |
| rows with season **and** episode | - | 6,598 | 7,042 |
| rows with a year | - | 6,411 | 6,861 |

The parser work alone recovered 132 files that the `S01E21v2` scene version
suffix had mis-typed (68 had been classed MOVIE, 64 UNKNOWN).

Enabling the LLM fallback for the same 620 rows (re-parse only, no
re-probe) cleared **470 of them** out of review - but read the accuracy
analysis below before trusting those 470.

## Title cleanliness

Release naming left in the title is the single biggest cause of failed
TVDB/TMDB lookups, because the lookup uses `parsed_title`.

| metric | before 0.2.1 | 0.2.1, LLM off | 0.2.1, LLM on |
|---|---|---|---|
| titles still containing encode markers | 7,775 (82.0%) | **0 (0.0%)** | 0 (0.0%) |
| average title length | 55.0 chars | **25.1 chars** | 24.6 chars |
| distinct MOVIE titles | 2,319 | 2,157 | 2,185 |
| most common trailing tokens | `H264-2B1C` (1,022), `x265-iVy` (882), `2xFLAC]` (164) | `Bonanza` (367), `VOSTFR` (302), `Kai` (256) | same |

Independent confirmation against the live TMDB API on a 40-title sample
of titles the scrub would change: **0/40 matched as stored, 33/40 matched
after cutting at the first encode marker.**

Residual tags still reach the title (`VOSTFR` 302, `MULTI` 497,
audio tags such as `DD5.1` / `DDP2.0` / `LPCM`), and 134 titles still
*start* with a separator (`-And You Thought There Is Never a Girl
Online`), 25 still end in a scene version suffix (`- v2`, `- v3`), see
the backlog.

## Throughput

| stage | before the fix | after the fix |
|---|---|---|
| ffprobe per file | 180 s (pipe deadlock: every probe timed out, files logged as `ffprobe error`) | 78 ms - 0.5 s |
| full scan, 9,478 files | would have taken ~17 days | **23 min** (~5.1 files/s, cold USB HDD included) |
| TVDB login | always failed silently (HTTP status 0) | works (verified with `mo_probe_network`) |
| TVDB lookups, 7,039 rows (2,268 distinct queries) | job aborted | 42 min (0.36 s/row, 1,135 English series names cached) |
| TMDB lookups, 2,283 rows (2,181 distinct queries) | "No match" for every title | 10.4 min (0.27 s/row) |
| LLM call | never reached | ~14 s per request on the free model |
| LLM re-parse pass (no `--refresh`) | not possible | skips ffprobe/hash entirely; 620 rows in 141 min |

## Corrupt files

Six files could not be probed and were labelled `File Corrupt`. Checked
by hand with `ffprobe -v error -show_format` - the verdict is correct,
they are not valid Matroska (exit 1, `EBML header parsing failed`,
`Invalid data found when processing input`):

| file | size | note |
|---|---|---|
| `Medalist ... -CRUCiBLE-1.mkv` | 4.4 MB | truncated copy; the 6.5 GB sibling in the same folder is the real file |
| `Medalist ... -CRUCiBLE.mkv` | 6.5 GB | reports corrupt despite size |
| `Cinderfella - 1960 .avi` | 878 MB | |
| `Sing.A.Song.Of.Six.Pants.1947...3D.H-SBS...mkv` | 764 MB | |
| `Woody.Woodpecker.2017...x265-iVy.mkv` | 3.8 GB | |
| `Christmas.a.la.Mode.2019...WEB.h264-TBS .mkv` | 3.8 GB | |

## Duplicate and junk detection

`cleanup` (identical in every pass): 2 junk files (`desktop.ini`).

`duplicates` was measured twice, which turns out to be a clean A/B of the
title scrub (grouping is by title + year, or show + season + episode):

| run | considered | groups | copies to quarantine |
|---|---|---|---|
| before 0.2.1 (titles still dirty) | 8,788 | 26 (24 `HASH`, 2 `MOVIE`, **0 `TV`**) | 26 |
| 0.2.1/0.2.2, scrubbed titles | 5,938 | **366** (24 `HASH`, 77 `MOVIE`, 265 `TV`) | **388** |

The second run sees 2,850 *fewer* files (the metadata pass had already
moved 3,534 rows into review) and still finds **14x more duplicate
copies**: with clean titles `12 Angry Men / 1957` on two different drives
finally groups together, and 265 TV show/season/episode groups appear
where before there were **none** - the `TV` grouping key is
show+season+episode, so it cannot fire while the show name is polluted by
the episode title or the release naming. The `HASH` groups are identical
(24), i.e. the whole gain is title-based grouping.

Two caveats: a `NEEDS_REVIEW` row is not considered, so a pass order of
`scan -> duplicates -> tv -> movies` finds more than the reverse; and the
`TV` groups key on the parsed show name, so the 44% TV title problem
below also suppresses duplicate detection.

## Directory-structure findings

- Only **728 of 6,466** TV files sit in a folder that
  `parseSeasonDirName` recognizes (`Show (2019) S01E24`). A further 887
  fail only because of trailing noise (`Show (2025) S01 E13 (complete)`)
  or empty year parens (`Dragon Ball Z Kai () S01 E`); 4,851 sit in
  folders that are not season-shaped at all (`Q:\Video` root 1,370,
  `Anime Series (unsorted)` 997, `MP4` 367, `extras` 107).
- **667 of the 684 unparseable files sit in a folder whose name carries
  the series name**, and 313 of those also carry an episode number in
  the filename. The parse stage looks at the filename only (same as the
  Python original, and the LLM prompt is built from the filename only),
  so the information is available on disk but unused.
- `llm_cache` is keyed by filename, not path. On this library that is
  harmless (0 colliding names among the 684 needs-review files, 26
  identical names library-wide, all of them duplicate copies), but it
  is a real risk for a library with generic names such as `Episode 03 -
  X.mkv` in many series folders.

## LLM fallback: measured yield

620 calls over the 620 rows the rules could not resolve. Wall time
12:43 -> 15:04 (**141 min, ~13.6 s per request** on the free model); the
whole 620 fit inside the 1,000 free requests/day quota.

Outcome: 470 rows became `PARSED`, 150 stayed in review, `UNKNOWN` went
from 620 to 20.

**But a third of those "resolutions" are not the series.** Measured
against the series name the parent folder already states (the ground
truth the parser ignores):

| bucket | rows | share |
|---|---|---|
| title taken from the filename **and** matches the folder | 334 | 53.9% |
| title taken from the filename but it is the **episode** title, not the series | 257 | 41.5% |
| series name recalled from the model, matches the folder | 9 | 1.5% |
| series name recalled from the model, **contradicts** the folder | 20 | 3.2% |

The last two buckets are the dangerous ones: 193 rows ended up `PARSED`
with confidence >= 0.8 while their title contradicts the folder - e.g.
`Episode 07 - I Thought If I Went to the Beach...` inside the folder
"And you thought there is never a girl online (2016)" was labelled
`The World God Only Knows` with confidence 0.9. Those rows then fail the
TVDB lookup downstream, which is exactly what the metadata run shows:

```
[TVDB] No match for '2 5 Dimensional Seduction Cosplay Group Potential' (year=2024)
[TVDB] No match for 'Loner Life in Another World Reunion' (year=2024)
```

Confidence is also not being used well: **120 of the 150 rows still in
review have confidence >= 0.7**, all labelled `Low-confidence parse`,
because they are really "high confidence but no season/episode".

Cost/benefit on this library: the deterministic fix (read the series
name from the parent folder, which 667 of the 684 files provide) would
have resolved most of the 620 rows in milliseconds, correctly, with no
API calls and no fabricated titles. A second symptom of the same
fragmentation: distinct `MOVIE` titles went **up** from 2,157 to 2,185
when the LLM ran, i.e. it names each file individually instead of
collapsing a show onto one title.

## Metadata jobs (TVDB / TMDB)

### A fourth defect: every TVDB series id came back as 0

The first post-fix `tv` run exposed a defect that the unit tests could
not see and that made the TV feature useless (read the logs as UTF-8 -
PowerShell's console code page turns the CJK names into `?`):

```
[TVDB] 'Love Live! School Idol Project' -> ラブライブ！ School idol project (2013) tvdb_id=0
[TVDB] 'Lazarus' -> LAZARUS ラザロ (2025) tvdb_id=0
```

TVDB v4 serialises ids as **strings** (`"tvdb_id": "73871"`,
`"id": "series-73871"`), but the client read the field only when it was
a JSON number, so every matched series ended up with `tvdb_id = 0`:

- `/series/0/extended` answers 404, so season counts, the episode map
  and the official episode names are all empty - plans fall back to the
  `unknown_episode_name` template;
- `tvdb_id = 0` is written into the inventory rows;
- the per-series episode cache key `(tvdb_id, season)` collapses to
  `(0, season)`, i.e. one shared bucket for the whole run.

In the partial run before it was stopped (408 lookups issued in ~2 min of
work): 5 series "matched" - all with `tvdb_id=0` - and **749 rows were
moved into review**: 375 `Ambiguous metadata match`, 374 `No metadata
match`. No `tvdb_id`, no `official_name`, and both TVDB cache tables
stayed empty. So the defect did not just fail to enrich the library, it
actively degraded it, and the only way to recover was a re-scan.

Fixed: ids are read from `tvdb_id` **or** `id`, as a number or a
numeric string (the live payload is captured in `tests/test_tvdb.cpp`),
and a candidate without a usable id is skipped rather than cached.
Verified against the live API with the new probe:

```
PASS  TVDB lookup: matched 'Futurama' id=73871 seasons=11
PASS  TMDB lookup: matched 'The Matrix' id=603
PASS  LLM reachability: endpoint answered https://openrouter.ai/api/v1
```

Note the console rendering in that same line: non-ASCII official names
print as `?` in PowerShell because `Logger` writes stdout in the system
code page, but the log **files** are valid UTF-8 (verified byte-wise) and
the database keeps the accents, so this is a display artifact, not an
engine defect.

### Match rates on the 0.2.2 engine (15:09 -> 16:02)

Same library, LLM off, re-using the parse from pass 3 (config restored
first, DB restored from `evalB_withllm.db`):

| job | wall time | files considered | rows matched | rows queued | plan |
|---|---|---|---|---|---|
| `tv` | **42 min** (0.36 s/file) | 7,039 | 3,950 (56.1%) | 3,089 | 2,975 moves, 937 left in place, 1 dir rename |
| `movies` | **10.4 min** (0.27 s/file) | 2,283 | 1,988 (87.1%) | 295 | 1,891 moves, 97 duplicate |
| `review` | <1 s | - | - | - | 3,534 file queue |

`matched` is derived from `status`/`review_reason`, because a dry run
leaves `tvdb_id`, `tmdb_id`, `official_name` and `episode_name` NULL -
they are written only when a move is applied, as in the Python original.
The plan reports (`data\reports\organize_*_plan_*.csv/.json`) are the
artifact to inspect; `actions_log` stayed at 0 rows in every pass,
confirming nothing moved.

Lookup level (the client caches per `(title, year)`, so log lines are one
per distinct query):

| | TV | movie |
|---|---|---|
| distinct queries | 2,268 | 2,181 |
| accepted | **179 (7.9%)** | 1,889 (86.6%) |
| ambiguous | 65 | 134 |
| nothing found | 2,037 | 158 |
| distinct ids resolved | 164 series | not logged |

So TVDB resolves one title in eleven, while TMDB resolves six in seven.
The difference is the query string, not the API: movie filenames carry
the movie title, anime/TV filenames carry `Show - Episode Title`, and the
series half of that is what TVDB would need.

TV plan detail: 164 distinct series resolved (115 of them contribute
moves), largest groups `Bonanza` 323 files, `Bewitched` 254,
`Law & Order` 113. 83 seasons were reported
`INCOMPLETE - left in place` (937 files) because `organize_partial_seasons`
is off; 68 of them list a concrete gap, **1,001 missing episode slots**
(e.g. `Bonanza S5 have=13 expected=34`, `Love Hina S1 have=17
expected=24`). Movies: 1,870 distinct titles, all with a year.

TVDB/TMDB caches after the run: 1,135 English series names/aliases,
2,616 English episode names, 620 LLM answers. A second run of either job
re-reads those instead of the network.

Note on dry-run inspection: `tvdb_id`, `tmdb_id`, `official_name`,
`episode_name` stay **NULL after a dry run** - they are only written when
a move is applied (or when a file is already in the right place), exactly
as in the Python original. The plan reports
(`data\reports\organize_*_plan_*.csv/.json`) are the artifact to inspect;
`actions_log` stayed at 0 rows for every pass, confirming nothing moved.

Review reasons after both jobs: `No metadata match` 2,857,
`Ambiguous metadata match` 527, `Low-confidence parse` 150.

### Why 44% of the TV rows miss TVDB

The lookups use `parsed_title` verbatim, and that string is usually not a
series name. Measured outcome by title shape:

| title shape | rows | matched TVDB |
|---|---|---|
| contains ` - ` (episode title fused in) | 719 | 38 (5.3%) |
| starts with a leftover separator (`-Episode`) | 134 | 2 (1.5%) |
| ends in ` - vN` | 25 | 0 |
| everything else | 6,313 | 4,037 (63.9%) |

So the 878 rows with a fused/leading episode title are almost a total
loss, and they are 28.4% of the 3,089 TV misses. The rest is the library
itself: the series name sits in the parent folder and the parser never
reads it - 1,860 of the 3,089 unmatched rows (60.2%) sit in a folder that
names the series, by folder shape:

| folder shape of the unmatched rows | rows |
|---|---|
| `Show (YYYY) S01 E12` (loose season folder) | 1,565 |
| `Show (YYYY) S01 E12` (strict season folder) | 398 |
| `Show (YYYY)` | 68 |
| catch-all (`extras`, `Anime Series (unsorted)`) | 44 |
| other | 1,014 |

Two examples, straight from the `tv` log:

```
dir   = And You Thought There Is Never a Girl Online! (2016) S01 E12
title = -I Thought We Couldn't Play Net Games At School      -> No match
dir   = 2.5 Dimensional Seduction (2024)
title = 2 5 Dimensional Seduction Cosplay Group Potential    -> No match
```

Movies have the same weakness in milder form: 87.1% of the rows matched
because movie filenames usually do carry the title, and the 295 misses
are dominated by the residual tags in the backlog.

LLM-sourced titles matched *better* than rule-sourced ones, which fits
the diagnosis (the LLM often produces a bare title, at the cost of
guessing it):

| parse_source | TV match rate | movie match rate |
|---|---|---|
| RULE | 3,635 / 6,598 = 55.1% | 1,968 / 2,260 = 87.1% |
| LLM | 442 / 568 = 77.8% | 29 / 32 = 90.6% |

A wrong title costs review volume, not misfiled media: of the 185
LLM-sourced files that did reach a plan entry, all 132 whose folder names
a series agreed with the plan's show name - TVDB rejects the bad titles
rather than filing them under the wrong show. (The rule parser had 25
"contradictions" of 806, all of them apostrophe variants such as
`An Adventurers Daily Grind` vs `An Adventurer's Daily Grind`.)

For context, the pre-fix run is not a usable baseline for either job:
`tv` aborted with `TheTVDB login failed:` (empty error, the HTTP status
bug) and `movies` completed but matched **0 of 2,036 distinct titles**
(2,043 `No match` lines) for the same reason.

## Defects found and recommended follow-up (v0.2.2 backlog)

Fixed in 0.2.1 (see `docs/history.md`): ffprobe pipe deadlock,
`WinHttpQueryHeaders` status size, encode markers in titles,
`S01E21v2`, doubled separators, re-parse without `--refresh`, and the
TVDB v4 string-serialised series ids.

Still open, with the measured impact:

1. **`parsed_title` mixes the show name with the episode title** for the
   `Show - Episode Title` pattern, and the TV job looks up that combined
   string as a series: 719 of the 7,166 TV rows carry ` - ` and only 38
   of them (5.3%) matched TVDB; of the 134 titles starting with a
   leftover separator only 2 matched, and none of the 25 ending in
   ` - vN` did - against 63.9% for the rest. Example: `[TVDB] No match
   for '2 5 Dimensional Seduction Cosplay Group Potential'`. Those 878
   rows are 28.4% of the TV misses. The Python original relied on
   `guessit`, which returned the series and the episode name separately;
   the rule parser does not, so the TV job cannot match any show whose
   filename carries the episode name. Needs a separate series name (or a
   lookup by longest folder/title prefix).
2. **`review_reason` mislabels structurally incomplete parses** as
   "Low-confidence parse": 120 of the 150 rows still in review after
   the LLM pass had confidence >= 0.7. Split the reason into "low
   confidence" vs "missing season/episode" / "missing year".
3. **The parse stage ignores folder names.** 667 of the 684 files the
   rules cannot parse sit in a folder that states the series name, and on
   the metadata side **1,860 of the 3,089 unmatched TV rows (60.2%)** sit
   in a folder carrying series + season (`And You Thought There Is Never
   a Girl Online! (2016) S01 E12`); a looser folder classifier puts it at
   2,031. Using the parent folder as a fallback series name, and putting
   the folder chain into the LLM prompt, would fix most of both
   populations deterministically.
4. **Season-dir regex is too strict**: 887 more folders would be
   recognized if trailing `(complete)` noise, empty `()` years and a
   missing episode count were tolerated; `Bewitched Season 2 1080p h265`
   style names are not handled at all. Fixed in 0.4.2 as
   `loose_season_dirs` (`parseSeasonDirNameLoose`): of the 236 directories
   holding TV rows, 46 match the strict shape and 218 match the loose one.
5. **More encode markers** should be cut: `VOSTFR` (302 titles),
   `MULTI`/`MULTi` (497), and audio tags with decimal points (`DD5.1`,
   `DDP2.0`, `LPCM 2.0`), which the marker table only matches in its
   `dd5`/`ddp5` form.
6. **`tv` aborts the whole job when TVDB login fails** instead of
   queueing the affected rows for review, so one credential problem
   costs an entire run.
7. **`tv` and `movies` do not retry rows in review** for
   `Unparseable filename` / `No metadata match`, which is correct for a
   single pass but means a second pass after a parser improvement needs
   an explicit re-scan. Addressed for `tv` in 0.4.3 by the
   `tv_retry_unmatched` switch; `movies` still needs the same.
8. **`--cli` stdout uses the system code page** (`Logger::write` writes
   the console line with `std::wcout`), so non-ASCII text prints as `?`
   in PowerShell: `An Observation Log of My Fianc?e ... tvdb_id=463583`.
   Cosmetic only - the log files are valid UTF-8 and the database keeps
   the accents - but it makes CLI runs unreadable for anime/CJK titles.
   Setting the console output code page to UTF-8 (or using
   `WriteConsoleW`) in `--cli` mode would fix it.
9. **Titles keep leading separators and trailing version suffixes**:
   134 titles begin with a separator (`-And You Thought There Is Never a
   Girl Online`, from `S01e01-And You Thought...`) and 25 still end in a
   scene version suffix (` - v3`). Both are looked up verbatim:
   `[TVDB] No match for '-I Thought If I Went To The Beach I Would
   Become A Normie'`. The 0.2.1 separator fix collapsed doubled
   separators but never trims the leading or trailing edge.
10. **`duplicates` skips `NEEDS_REVIEW` rows**, so job order changes the
    answer: run after `tv`/`movies` it saw 5,938 files instead of 8,788
    and could not group the 3,534 queued files at all, even though those
    are where the duplicates hide (bad names are usually copied under two
    different names). Document `scan -> cleanup -> duplicates -> tv ->
    movies`, or group review rows too.
11. **A season with no TVDB episode count counts as incomplete.**
    `complete = expected.has_value() && missing.empty()`
    (`Jobs::organizeTv`, inherited from `organize_tv.py:472`), so with
    `organize_partial_seasons=false` those files are silently left in
    place: 15 of the 83 `INCOMPLETE - left in place` seasons had no
    expected count at all. They need a third state ("unknown"), not
    "incomplete".
12. **`movies` logs a resolved lookup without its id**: `[TMDB] 'Casper'
    -> Casper (1995)`, while `tv` logs `... tvdb_id=73871`. Log-level id
    auditing is therefore impossible for movies; both jobs should log the
    id.

## Re-measured on 0.2.3 (2026-12-06)

The series-name defect (item 1) and the folder-name defect (item 3) are
fixed in 0.2.3 by deriving the series name from the `Show - Episode`
split and from the parent folders; item 9 (title edges / ` - vN`) and
item 12 (`tmdb_id=` in the log) went with them. Full release notes and
the before/after table are in `docs/history.md`; the headline numbers,
same library, dry run, LLM fallback off:

| | v0.2.2 | 0.2.3 |
|---|---|---|
| TVDB lookups for the library | 2,268 distinct names, 179 accepted (7.9%) | 360 lookups over 180 distinct names, 255 groups resolved (71%) |
| of which resolved by a derived series name | 0 (not possible) | 70 |
| `tv` wall time | 42 min | 5.6 min |
| duplicate groups / copies | 26 / 26 | 381 / 404 (TV 278, movie 79, hash 24) |
| TV rows flagged with a metadata failure | 3,089 | 2,982 |
| TV rows resolved for planning | 3,950 | 4,123 |

Two things this re-measurement added to the backlog:

13. **A scan re-parse can destroy information.** The 0.2.3 change that
    re-parses names on every scan, run with the LLM fallback switched
    back off, re-parsed the 620 rows the fallback had resolved and left
    481 of them `UNKNOWN`/`NONE` - files that used to organize went back
    to the review queue. Fixed in the same release: `adoptReparse`
    (`src/core/Jobs.cpp`) only accepts a re-parse that is at least as
    informative as the stored one (known type -> episode numbers -> not
    review-flagged -> year), pinned by `t_adopt_reparse`.
14. **TheTVDB itself is now the binding constraint for TV**, not the
    parser: of the 360 lookups on now-correct series names, 95 answered
    with several candidates and 10 with nothing (`Ambiguous match for
    'Hyperdimension Neptunia - The Animation'`, `No match for 'SoniAni
    Super Sonico The Animation'`). The candidates are already stored in
    the review context; a follow-up should try the alias/translation
    names TVDB exposes (`/search/series?name=` plus the per-series alias
    list, both already cached in `tvdb_cache`) and prefer a name that
    matches a known alias over the file-name spelling. Also note the
    same name is queried once per year value it appears under (12
    `Hyperdimension Neptunia - The Animation` lookups in one pass): the
    client cache is keyed on `(name, year)`, so a *year-less retry after
    a no-result* would cut those requests - but a match found for one
    year must never be reused for another (`Ben 10` is not `Ben 10 (2016)`).
    **Measured in 0.4.3 and closed as specified: `/search/series?name=` is
    gone from v4 (HTTP 400), the generic search returns nothing for 98 of
    100 failing names and one result for most of the rest, and 0 of 150
    sampled failures were blocked only by the year rule. See "Why the TV
    metadata pile is not a matching problem" below; the part that was worth
    doing is the retry switch for item 7.**

Item 7 is also largely addressed: names are re-parsed on every scan, so
a parser improvement now reaches an existing inventory without
`--refresh` (rows already through a plan/apply cycle still keep their
parse). Item 10 is unchanged - `duplicates` still only considers
`PARSED`/`PLANNED`/`UNKNOWN` rows, so the documented job order
(`scan -> cleanup -> duplicates -> tv -> movies`) still matters.

## The rows no job could reach (v0.3.0)

The evaluation above left two piles of inventory that no job would ever
touch, and they are the reason the `quarantine` job exists:

| pile | rows | size | why nothing handled them |
|---|---|---|---|
| `quarantine_reason` `File Corrupt` | 6 | 14.6 GB | `cleanup` only flags unprobeable files it *encounters* in the junk crawl; these rows sit in `SCANNED`, are never organized, never reviewed and never moved |
| review reason `Unparseable filename` | 17 | 154.9 GB together with the next row | the parsers gave up on the name; re-running them cannot help, and `review` only writes them to a queue nobody works through one at a time |
| review reason `Low-confidence parse` | 67 | (same 154.9 GB) | as above: a weak guess that produced no metadata match |

The other 3,277 `NEEDS_REVIEW` rows are deliberately *not* candidates: 2,699
`No metadata match` and 578 `Ambiguous metadata match` mean the *name is
fine* and the lookup failed, which is a metadata problem (item 14), not a
reason to remove a playable file from the library.

Measured `--cli quarantine` dry run, defaults, 0.3.0: 90 candidates from
9,478 rows (0.95% of the inventory), 6 unusable + 84 ambiguous, 169.5 GB
total. Every one of the 6 unusable files failed the confirmation probe
again with the same ffprobe error it got at scan time, so the re-probe step
rescued 0 files here - which is the wanted result on a library whose
`File Corrupt` rows were already hand-verified, and the reason the step is
there: the same scan run with ffprobe missing from `PATH`, or against a
disconnected share, marks whole folders unusable, and those are exactly the
moves a second probe cancels. The 25% share cap did not engage (90 is
0.95%). Turning `quarantine_unrecognized` on changes nothing here - the
inventory holds 7,867 `.mkv`, 1,593 `.mp4` and 18 `.avi` files and no
`quarantine_reason` `Not a recognized file format` rows at all, so the run
still plans 90 files; that switch only matters for a library with
`.vob`/`.rmvb`/`.m2ts` containers, and it stays off by default because
ffprobe reads most of those just fine.

## The language rule on the real library (v0.4.0)

The 0.3.0 job answers "is this file broken or unfileable". The next question
users actually ask is "is this something I can watch": audio in a language the
library is not kept for, with no subtitle to fall back on. Measured before
writing any code, from the `audio_langs` / `sub_langs` columns the scan already
stores:

| population | rows | share | size |
|---|---|---|---|
| no English audio track anywhere in the file | 2,617 | 27.6% | 3.9 TB |
| ...and no English subtitle track either | 1,463 | 15.4% | 1.4 TB |
| of those, audio language positively known (rest say `und` or nothing) | 1,217 | 12.8% | 823 GB |
| of those, subtitle tags missing entirely | 976 | - | - |
| has English audio **and** another audio language (dubbed anime) | 3,367 | 35.5% | - |

Two findings shaped the rule:

1. **"Primary audio" cannot mean the default track here.** Sampling 40 files
   that carry both English and Japanese audio, ffprobe marked the *default*
   disposition Japanese in 16 of them and the first stream Japanese in all 40 -
   anime rips put the original language first. A default-track rule would flag
   the 3,367 dubbed files as well (48% of the library), so the rule asks whether
   **any** audio track is in a preferred language, which is what makes a file
   watchable. The `default`/`forced` dispositions are not stored in the
   inventory at all, so a stricter reading needs a schema change and a re-scan
   first.
2. **Language tags are inconsistent in the wild, and missing more often than
   wrong.** 2,583 of 9,478 rows use at least one ISO 639-2/B spelling (`fre`,
   `ger`, `chi`, `dut`, `cze`) where ffprobe reports the /T code elsewhere, so
   tag folding is not cosmetic; 271 rows carry `und` audio, and 976 of the
   language candidates have no subtitle tags at all. Hence the "unknown is not
   evidence" verdict and the two unknown-policy switches.

Measured `--cli quarantine` dry run, 0.4.0, rule on, sub-switches at their
defaults: **1,307 candidates** = 1,217 language rows (823 GB) + the 90 from
0.3.0, i.e. 13.8% of the inventory, still inside the 25% cap, nothing moved and
`quarantine_dir` never created. Independent re-derivation from the inventory
found no row that should not have been selected, and quantified the rescues:
1,140 rows saved by an English subtitle track, 893 by an English dub track.
Strict settings, modelled on the same inventory: ignoring subtitles → 2,331
rows (24.6%, right at the cap), leaving untagged subtitles alone → 486 (5.1%),
also flagging untagged audio → 1,454 (15.3%). That spread - 486 to 2,331 rows
for the same file set - is exactly why the rule ships off by default with four
sub-switches rather than as a fixed behaviour.

## The no-dialogue exception (v0.4.1)

The language rule asks "is this something I can watch", and for a film with no
spoken language the question has no answer: silent-era releases, music video,
titles like *The Red Turtle* (2016). Their audio is usually tagged `und` or
nothing at all, which is exactly the population `language_flag_unknown_audio`
would sweep in. Measured on the same inventory, using the columns the scan
already has:

| signal | rows |
|---|---|
| audio tagged `zxx` ("no linguistic content") anywhere | 10 |
| ...of those with no preferred-language audio | 0 |
| rows the rule flags (default settings) | 1,217 |
| ...dated before 1931 | 0 |
| ...dated before 1960 | 1 |
| ...with no year in the name at all | 127 |

So on this library the automatic signals barely move the number - 1,445 vs 1,454
language rows when untagged audio is being flagged - and the 127 undated rows can
only be exempted by a title list, which is why the list is a user setting and
starts empty. With the exemption on and everything else default, the dry run is
unchanged at **1,307 candidates**, which is the point: the exception exists to
stop a wrong move, not to plan more of them.

## Loose season directories (v0.4.2)

The TV job re-identifies the folder a season already sits in, so it can
rename that folder in place instead of building a second one under
`tv_destination_root`. Until now it recognized only the exact name it writes
itself. Counting the real parent directories of TV/UNKNOWN rows and running
both parsers over them:

| | directories | rows under them |
|---|---|---|
| parent directories of TV/UNKNOWN rows | 236 | 7,186 |
| recognized strictly (`Show (2001) S02 E24`) | 46 | 875 |
| recognized loosely (`loose_season_dirs`) | 218 | 3,844 |

The folder names in that gap are the ordinary ones: `Dragon Ball Z Kai () S01 E`
(an empty year, no episode count, 91 rows), `The Dangers in My Heart (2023) S01
E12 (complete)`, `Mobile Suit Gundam (1979) S01 E43 (complete)`, `Bewitched
Season 2 1080p h265`.

Because an unrecognized folder is not renamed but rebuilt under the destination
root, this changes where files land. Dry run over the same inventory, same 3,102
planned file moves either way:

| | loose on | loose off |
|---|---|---|
| seasons whose existing directory was verified correct | 47 | 24 |
| directories renamed in place | 35 | 2 |
| moves that stay inside the source tree | 1,790 | 521 |
| moves pulled out to the destination root | 1,312 | 2,581 |
| target directories under the destination root | 74 | 130 |

So the switch decides whether the library is tidied where it stands or
rearranged: 1,269 more files stay put, and no season ends up duplicated across
two trees.

## The 127 undated language rows (v0.4.2 check)

The v0.4.1 note left 127 of the 1,217 language candidates without a year, and
therefore only reachable through the user's title list. Listing them showed the
list is not needed on this library: they are 7 titles in 2 season folders, all
foreign dubs of animation - `Dragon Ball Z Kai` (audio `fre,jpn`, subtitles
`fre`, 89 of the 127), `Saga of Tanya the Evil`, `Sentenced to Be a Hero`,
`Sousou no Frieren` (all `jpn,por` with Portuguese subtitles). None is silent or
dialogue-free, so the correct answer is to quarantine them, not exempt them, and
`language_no_dialogue_titles` stays empty. The names are also not really undated:
102 of the 127 have another row in the library with the same parsed title and a
year (`Dragon Ball Z Kai` → 2009), so a scan that carried years across rows of
one title would date them - a follow-up, not a language-rule problem.

## Why the TV metadata pile is not a matching problem (v0.4.3)

Backlog item 14 said the next TV improvement should be alias/translation-tolerant
matching, using `/search/series?name=` plus the per-series alias list. Probing
that against the live API (200+ read-only searches, sampled from the 1,977
distinct unresolved titles) says the plan does not survive:

| probe | result |
|---|---|
| `/search/series?name=<title>` | HTTP 400 for every query - the endpoint the backlog assumed is gone from v4 |
| `/search?query=<title>&type=series` on failing titles | no result at all for 98 of 100 |
| result-set size for a cleaned series name | 1 result in 37 of 40 cases, 3 in the rest - so nothing sits past the 5 candidates the client reads |
| exact normalized name match among the answers | 10 of 150 sampled `(title, year)` pairs; the other 140 have no candidate with that name |
| blocked only because the file year disagrees with the series year | 0 of 150 |

So a year-tolerant retry would have rescued nothing, and widening the candidate
window would have found nothing to widen into: TheTVDB does not answer for these
names. Cleaning the name first (cut at ` - `, drop `The Animation`, brackets,
`MULTi`/`VOSTFR`) does make TVDB answer - 28 of 60 names - but what comes back is
the localized official title, and the top hit is often a different show: asking
`Saekano` returns `マイ・セカンド・アオハル`, asking `Fairy Tail` returns
`FAIRY TAIL 100 年クエスト` (the 2024 sequel, not the 2009 series). Accepting
containment matches there would rename files into the wrong series, which is the
one metadata error this tool should not make.

What *is* wrong is that those rows are never asked again: the tv job selects
`PARSED`/`PLANNED` rows plus review rows it can fix, and a row it parked as
`No metadata match` is not in that set, so 2,982 of 7,166 TV rows are invisible
to every later run no matter how the parser improves. That is backlog item 7, and
0.4.3 makes it a switch (`tv_retry_unmatched`) rather than a behaviour change.

Running that switch over the library is worth more than the probe suggested,
because the retry re-queries the parked rows with the *current* parser's names,
not the ones that failed back then (dry run, same inventory):

| | retry off | retry on |
|---|---|---|
| TV rows considered | 4,100 | 7,082 |
| series resolved | 255 | 640 |
| planned file moves | 3,102 | 4,110 |
| `No metadata match` rows | 2,541 | 1,731 |
| `Ambiguous metadata match` rows | 441 | 1,251 |
| lookup failures reported | 0 (its failures are parked) | 234 no-result + 94 ambiguous |
| run time | 2m48s | 15m05s |

1,008 more moves get planned, and 810 rows move from "TVDB knows nothing" to
"TVDB offered candidates that failed the strict match" - a queue that can
actually be worked through by hand. Nothing about the acceptance rule changed,
so none of the extra moves is a looser match.

## The curated library and the copy comparison (v0.5.0)

The tool was run against a second library for the first time in 0.5.0: the three
folders a Plex server serves (`F:\Video\Movies`, `F:\Video\TV`,
`F:\Video\Cartoon Shorts`), which is where the finished files live.

| measurement | result |
|---|---|
| files crawled | 30,692 (7,815 movies + 22,412 TV + 465 shorts) |
| scan wall time | 93.6 min, i.e. **0.18 s per file** - ffprobe-bound, same as the source drives |
| rows usable | 29,928 `PARSED`, 762 `NEEDS_REVIEW`, 2 `SCANNED` |
| probe detail recorded | 30,692 rows with a video profile, 30,681 with per-track language |
| quick hash | 30,690 of 30,692 rows carry one |
| title kinds in the pairs | 384 unflagged, 25 animation (TMDB), 5 anime (own streams) |

Pairing the 29,928 curated rows against the 9,478 uncurated ones finds
**414 titles on both sides** - 412 movies, 2 TV episodes:

| outcome | count |
|---|---|
| curated copy better | 249 |
| uncurated copy better | 138 |
| tied | 27 |
| byte-identical | 0 |
| pairs decided by the H.264 High 4.1 override | 89 (all of them curated H.264 vs uncurated HEVC, all kept the curated copy) |
| pairs with a `check by eye:` colour note | 14 |
| re-probes during the run | 414 (every pair had at least one side without stored detail) |
| TMDB genre lookups | 410, all served from `tmdb_genre_cache` on the next run |
| comparison wall time | 146 s cold, **22 s** warm (only the 414 re-probes left) |

Two numbers here are the rules being wrong rather than the library being odd. The
first draft of the scoring said **62 / 197 / 19**, i.e. the uncurated rip was
better in nearly half the pairs. Almost all of those were store-bought m4v with
*no subtitle tracks at all* losing to an HEVC rip with subtitles, so the subtitle
rule was charging for a missing track that costs nothing when the default audio is
already a language you watch. Adding that exemption plus the codec override moved
it to 249 / 138 / 27, and the 89 pairs the override decides are all cross-codec:
of the 91 pairs where the uncurated copy is HEVC and the curated one H.264, 87
keep the curated copy, and the 4 exceptions have a curated copy that is not the
preferred encode at all (`h264 Main 4.0 720p`) and 300+ pixels under the target.

The anime signal needed the same treatment: 6 titles were flagged, one of them
`Song of the South`, whose disc carries a Japanese dub among eight audio tracks.
CJK audio now only counts when it is the track a player would pick, or most of the
track list - 5 titles flagged, and the verdicts did not change.

Two things the measurement says about the *pairing*, which the rules cannot fix:

- **Only 2 of 414 pairs are TV.** The unorganized TV pile and the Plex TV library
  are almost disjoint - this inbox is mostly anime series that are not in Plex yet,
  and Plex holds 22,412 files that were never in the inbox. So the report is
  effectively a movie report until the TV job has run.
- **A title appears once per side.** 3,361 of the 9,478 uncurated rows are
  `NEEDS_REVIEW` and have no title to pair on, so they cannot appear; the report
  is complete only after scanning and parsing, which is the order the guide gives.

## The whole Plex library, and the files no one could stat (v0.5.0 / v0.5.1)

The curated library was then put into the live configuration and scanned for real,
with a fourth root added (`G:\Video\TV 2`):

| measurement | result |
|---|---|
| files crawled | 57,987 (`G:\Video\TV 2` 27,295 / `F:\Video\TV` 22,412 / `F:\Video\Movies` 7,815 / `F:\Video\Cartoon Shorts` 465) - matches the directory counts exactly |
| scan wall time | 155.1 min for 67,442 files including the one-time re-probe of the 9,478 pre-existing rows: **0.14 s per file** |
| curated rows | 57,159 `PARSED`, 825 `NEEDS_REVIEW` (all `Unparseable filename`), 3 `SCANNED` |
| type split | 49,509 TV, 7,653 movie, 825 unknown |
| probe detail | 57,987 rows with a video profile, 57,971 with per-track languages |
| encode spread | 52,149 h264 High, 1,524 hevc Main, 2,780 mpeg4 (divx), 656 h264 Main, 274 Constrained Baseline |
| subtitle shape | 54,051 curated files carry **no subtitle track at all**, 45,664 have exactly one default `eng` AAC track - the store-bought case the 0.5.0 subtitle rule was changed to stop penalizing |

The comparison over that library, dry run:

| | value |
|---|---|
| rows considered | 66,173, of which 57,159 curated (66,296 after the 0.5.1 re-scan took in the 123 deep files - the same 422 pairs, unchanged) |
| titles on both sides | **422** (416 movie, 6 TV) |
| verdicts | 256 keep Plex, 140 keep uncurated, 26 tied, 0 byte-identical |
| decided by the H.264 High 4.1 override | 93 |
| pairs with a `check by eye:` colour note | 83 |
| cross-codec pairs | 104, of which 95 are curated H.264 vs uncurated HEVC |
| title kinds | 390 unflagged, 26 animation (TMDB), 6 anime (own streams) |
| re-probes during the run | **0** |
| wall time | **2.3 min** |

Two things this says about the pairing rather than the rules. Adding 27,295
curated TV files moved the pair count from 414 to 422, so the unorganized TV pile
and the curated TV library are almost disjoint: the inbox is series that are not
in Plex yet, and only 6 episodes exist on both sides. And because the scan now
stores everything the rules read, the comparison costs 2.3 min with no probing -
the 94-minute scan is what makes it cheap, so running the comparison first (0 re-probes
possible only because the detail is in the table) is the order that pays.

**The 123 files.** That same scan reported 123 warnings and skipped those files:

```
[SCAN] Cannot stat H:\Overflow\Video\Anime Series (complete)\Bogus Skill
＜＜Fruitmaster＞＞ ~About that time I became able to eat unlimited numbers of Skill
Fruits (that kill you)~ (2025) S01 E12\...mkv
```

11 folders, path lengths 261-395 characters, all on `H:\Overflow\Video`, 0 errors.
The files are healthy: Python `os.stat` reads them, and `ffprobe` probes them
successfully with or without a `\\?\` prefix. Only the engine's own `stat` failed,
because MSVC's `std::filesystem` refuses an unprefixed path past 260 characters -
while every path the organizer *builds* already went through `toLongPath()`. Fixed
in 0.5.1 by applying the prefix inside the file helpers (`apiPath()`) and the hash
open; see `docs/history.md`. The re-scan that proves it ran in a minute, because
everything else was unchanged, and logged:

```
Scan complete: 123 processed, 1283 re-parsed, 66159 skipped (unchanged), 67588 total in inventory.
```

with no warnings at all. All 123 rows - 391 to 395 characters deep - are `PARSED`,
carry probe detail and carry a quick hash, so the duplicates job can group them;
the unorganized side of the inventory goes from 9,478 to 9,601 rows.

The remaining limit is measured too: the walk still does not descend into a
*directory* deeper than 260 characters (the iterator opens each directory by
path). In this library the deepest folder is 144 characters, so nothing is hidden
by that today.

## A library on another machine (v0.5.2)

Every measurement so far was a local disk. This one scans a share on a second
Windows PC, `\\192.168.1.3\Plex-K\Overflow`, addressed by UNC rather than through a
mapped drive letter, into a scratch workspace with its own database:

| measurement | result |
|---|---|
| content of the share | 4,011 files, 4,009 of them video, 5.5 TB, 145 folders, longest path 315 characters |
| first scan | 12.6 min for 3,996 new files: **0.19 s per file**, against 0.14 s on a local disk - the network costs about a third again as much |
| rows written | 4,009 - exactly the video-file count a direct walk of the share finds |
| values stored | every `file_size` identical to `os.stat` on the share, every `file_mtime` within 0.0 s (the FILETIME-to-epoch conversion is stable across SMB); all 4,009 rows carry probe detail and a quick hash |
| parse | 3,667 `PARSED`, 342 `NEEDS_REVIEW` (unparseable filenames - the same behaviour as locally, nothing about the share involved) |
| second scan | `4 processed, 342 re-parsed, 3663 skipped (unchanged)`, 5 s: change detection works over the network, and the 342 re-parses are the name-only pass over the review rows, not a re-probe |
| unreachable roots | a dead IP, an unknown host name and a reachable host with a missing share each log `[SCAN] Path not found, skipping: <root>` and the job ends normally; the timeouts cost ~7 s per root, not a hang |
| probe and hash over SMB | ffprobe reads a remote MKV as if it were local; the hash pass reads its 2 MB (head and tail) per file without incident |

The scan found a defect that only this kind of source exposes. Four files were
skipped with `[SCAN] Cannot stat …`, and all four paths were **exactly 260
characters** - while a 315-character file in the same tree was inventoried without
problem. That is the off-by-one in the 0.5.1 fix: `MAX_PATH` is 260 including the
terminating NUL, so the unprefixed API stops at 259, and the prefix was only being
added *above* 260. The boundary was then pinned down with the exe itself, on three
identical tiny MKVs whose full paths were made 259, 260 and 261 characters long:

| path length | 0.5.1 | 0.5.2 |
|---|---|---|
| 259 | inventoried | inventoried |
| 260 | `Cannot stat`, left out of the inventory | inventoried |
| 261 | inventoried (prefixed) | inventoried (prefixed) |

After the trigger became `min(max_path_length, 259)` the re-scan reported
`Scan complete: 4 processed, 342 re-parsed, 3663 skipped (unchanged), 4009 total in
inventory.` with **no warnings**, and those four rows carry the same full detail as
the rest - `TV/PARSED`, `h264 High@40 1080p`, audio and subtitle languages, a quick
hash, sizes matching the share to the byte.

Two things about shares are worth recording because they mislead anyone testing
from a script: `python.exe` declares `longPathAware` in its manifest, so a 260- or
315-character path works from Python and from any long-path-aware process while a
plain C++ exe fails at 260; and a share path past the limit needs `\\?\UNC\host\
share\…` - prefixing a UNC path with plain `\\?\` is rejected with error 123.

The library on that machine was **not** added to the live configuration; all of
this ran in a scratch workspace against its own database.

## One spelling per library (v0.6.0)

The advice that section ended with - pick one form and stay with it - cannot be
followed on this LAN. There are more drives than letters, the letters that do
exist name different volumes on different machines, and DHCP hands the addresses
out again. Since the row key is an exact string match on the path, every spelling
difference invents a second copy of a file. Measured with the 0.5.2 exe, listing
one 6-file folder on the Plex machine as two source roots:

| one folder, two roots | 0.5.2 | 0.6.0 |
|---|---|---|
| rows written | 12 | 6 |
| `duplicates` (dry run) | 6 `[PLAN] … quarantine 1` lines - six files it wanted to move were duplicates *of themselves* | no plan lines |
| roots crawled | twice | once, with the duplicate named in a warning |

What the LAN offers as a durable name, measured:

| lookup | answer |
|---|---|
| `bmanske-plex-pc`, `BMANSKE-PLEX-PC`, `bmanske-plex-pc.lan`, `192.168.1.3` | all resolve to `192.168.1.3` |
| reverse of `192.168.1.3` | `BMANSKE-PLEX-PC.lan` |
| one share, four spellings (IP, name, FQDN, mixed case) | identical listings, identical probe file: size 4060513657, mtime 1535439935 |
| this machine's DNS suffix | `lan` (so `server.lan` and `server` are one host) |
| `Z:`, `V:`, `W:`, `Y:` | `\\dale\Work`, `\\goofy\games`, `\\chip\Work`, `\\goofy\work` - remote letters, each resolving to its share |
| local `K:\` vs the `Plex-K` share | different volumes entirely: `$RECYCLE.BIN`, `Autorun.inf`, `Darkwing Duck` against three animation folders |

Migration against real data, on copies only:

| inventory | re-key result |
|---|---|
| the 67,588-row live library, copied, all roots local letters | **0 re-written, 0 removed**; a digest over `file_path`, `drive_root`, `quick_hash`, `video_codec`, `audio_tracks`, `sub_tracks`, `status` is byte-identical before and after (`e8cc57aa453ab64d`) |
| the 4,009-row share library of the previous section, stored under `\\192.168.1.3\…` | **4,009 re-written** to `\\bmanske-plex-pc\Plex-K\Overflow`, 0 removed, and the scan that follows takes `0 processed, 342 re-parsed, 3667 skipped (unchanged)` in seconds: hashes, codecs and track lists unchanged, so the re-key cost nothing but a path rewrite |

A mapped-letter root is expanded before anything is crawled: with roots
`Z:\mo-does-not-exist`, `V:\Video\nope` and `Y:\mo-does-not-exist`, the log reads
`[PATH] source root written canonically: Z:\mo-does-not-exist ->
\\dale\Work\mo-does-not-exist (mapped drive resolved)` and then the ordinary
`[SCAN] Path not found, skipping:` warning for each. The first implementation
asked `WNetGetConnectionW` for `Z:\` instead of `Z:` and silently got nothing
back; the unit test that walks every remote letter on the machine caught it.

## The program's own files, out of the build folder (v0.7.0)

The 67,588-row inventory this evaluation runs against lived in
`build\Debug\data\media_inventory.db`, beside the exe. That makes a library a
property of a build directory: a second build in `build\Release` saw an empty
inventory, and deleting `build\` would have taken the inventory with it. Since
0.7.0 the home folder is `%APPDATA%\MediaOrganizer`, with the working files under
its `data\` (or under `data_dir` if that is set).

The move is done by the shipped exe on its first run, and measured:

| step | measurement |
|---|---|
| home folder before | did not exist; the exe folder held `config.json`, `config_local.json` and 95 files under `data\` (82 MB database, review queues, 49 logs, 42 reports) |
| `--cli paths` from `build\Debug` | `Created the data folder: C:\Users\brad\AppData\Roaming\MediaOrganizer`, then `First run: copying the configuration and inventory from …build\Debug …`, `97 file(s) copied` |
| files after | `config.json` and `config_local.json` byte-identical (SHA-256) to the originals; `media_inventory.db`, `media_inventory.db.broken0`, `review_queue.json`, `review_queue.md` identical too; `data\logs` 49 files, `data\reports` 42 files |
| database content | 67,588 rows before and after; status `PARSED 66,296`, `NEEDS_REVIEW 1,283`, `SCANNED 9`; six roots unchanged; `integrity_check ok`; a digest over every table (columns + all rows by rowid) is the same value both sides: `8d705a3e6a658699` |
| second run | copied nothing: the home already has a `config.json` |
| originals | left exactly as they were, until deleted by hand |

The scratch runs that the 0.6.0 measurements came from now use `MEDIAORGANIZER_HOME`
instead of a copied exe with its own `config.json`, so a scratch run cannot reach the
real inventory by accident. `data_dir` was checked separately: with
`data_dir` pointing at a second folder, `paths`, the scan and the job log all follow
it while `config.json` stays in the home; a trailing separator is ignored and a blank
value means `<home>\data`.

Through the real window: the **Data folder (database, logs)** field sits directly
under `Plex drives (;)` and shows the resolved folder, the status line gained
`Data: <folder>`, and pressing **Save Settings** stores an empty `data_dir` when the
field holds the default and the typed path when it does not - both checked by driving
the window (read the edit with `WM_GETTEXT`, click Save, read `config.json` back).

One consequence worth knowing: two builds of the program now share one database file.
SQLite's locking is what keeps them apart, and two runs at once against one inventory
were not measured; opening the same library in two windows at the same time is not
what the change is for.

## The names that stay unresolved, and the rows a retired share leaves (v0.15.0)

Two measurements from the same 2026-12-16 evening, both from the live library: 81,496
rows, four source roots (`H:\Overflow\Video`, `Q:\Video`,
`\\bmanske-plex-pc\Plex-H\Overflow`, `\\bmanske-plex-pc\Plex-J\Overflow`) and four
curated roots (`F:\Video\TV`, `F:\Video\Movies`, `F:\Video\Cartoon Shorts`,
`G:\Video\TV 2`).

### How many unresolved names are really parser gaps

A quarantine dry run (21:42) named **2,992 candidates out of 23,509 `source`-kind
rows**, and the log carried **1,557** `Unparseable filename` lines - up from 801 in
the run before `\\bmanske-plex-pc\Plex-J\Overflow` was added to the source list.
**756** of the 1,557 come from that one new share, so the count went up mostly because
the library got bigger, not because the engine got worse.

The whole set was then run through the parser offline - a throwaway `nameprobe.exe`
linking `build/Release/mo_core.lib`, no network, no database - to separate "the parser
missed this" from "the name says nothing". Result on the 1,557:

| after widening the season/episode rule | rows |
|---|---|
| now parse as `TV` (`S01EP11`, `S1950E01`) | 126 |
| still unresolved | 1,431 |

126 of 1,557 is 8% - the gap is small, and every one of them is a name that was
already complete: `No Longer Allowed in Another World S01EP01 - A Extraordinarily
High School.txt` (the season, then `EP`, then the episode) and
`Tom.And.Jerry.S1950E01.The.Pet.Pup.1950.H264.WEB-DL` (the season slot holding the
year that season first aired, which is how the cartoon shorts here are catalogued).
Nothing else in the 1,431 was touched on purpose: a bare trailing `Show 01` with no
dash, `Episode 7` with no `Season` word outside a season folder, and the movies in
`Encode HD` folders whose name carries no year are all still unresolved, and still
parked as `Unresolved` in the review queue.

Library-wide the parse has never been the mystery: 79,114 of 81,496 rows report
`parse_source=RULE` and 2,382 report `NONE` - and 2,274 of those still carry a
title, so they reached the review queue as a name without an episode number, not as
unreadable files. Because a `NONE` row counts as stale to the scan, those 126 rows
needed no repair: the next **Scan Inventory** re-parsed them in place.

**Closed in 0.19.1.** The same probe (a throwaway `nameprobe.exe` against
`mo_core.lib`, same 1,557 paths, no network, no database) was re-run after the three
gaps named above were implemented, plus two more that the corpus turned up:

| after the 0.19.1 rules | rows |
|---|---|
| parse as `TV` | 404 |
| parse as `MOVIE` (movie-layout folder, year left to TMDB) | 35 |
| still unresolved | 1,118 |

**126 of 1,557 became 439** - 313 names that now say where they go - and the diff of
the two runs is what makes that trustworthy: of the 126 that already parsed, **0
changed any field and 0 stopped parsing**. What each addition contributed:

| the name | what is read now |
|---|---|
| `Slow Start Episode 01 [BDRip 1080p HEVC FLAC]` | episode 1 (`Episode` spelled out needs no `Season` word beside it), season 1 from the folder |
| `Fairy Tail 100 Years Quest - 017 - Strength To Live`, `Lucky Star - 07 - Image`, `[Anime Time] Dark Gathering - 001 - Yayoi Hozuki` | the episode number between two dashes, and the episode title stays in the title |
| `CASTLE TOWN DANDELION - 09 (BD 1080P HI10 FLAC) [B6B9A1EF]` | episode 9: the release's bracket annotations may be space-separated, which matters because the download manager's ` [8F3C21D0]` tail is on thousands of names here |
| `Assault Lily Bouquet 01 [BD 1080p HEVC FLAC]` in `Assault Lily Bouquet (2020) S01 E12` | a trailing bare number is the episode when the folder names the season |
| `Tom And Jerry 02.mkv` in `Tom And Jerry (1940) S1940 1080p BluRay …` | the folder's four-digit season, which the file-name rule had read since 0.15 but the folder rules had not |
| `Encode HD 3\The Lost Boys.mkv`, `Encode HD Queue\A Load of Problems.mp4` | `MOVIE`, no year, confidence 0.7 - 35 of them, all of which used to be `Unparseable filename` |

Two guard rails are worth naming because they are the reason the number is an
improvement rather than a guess. A folder named `Video` decides nothing: the first
version counted it, and 134 anime episodes under `H:\Overflow\Video\…` came out
`MOVIE`. And a season folder is what licenses a bare trailing number: without one,
`Movies\Apollo 13.mkv` would have become episode 13 of a show called Apollo, and
`Isekai Shoukan wa Nidome Desu 01.mkv` - in a folder that names no season - is still
unresolved, deliberately.

That last pair was also checked through the **program**, not just the rules: two 3 s
generated files in a scratch home (`use_llm_fallback: false`, so the answer can only
come from the rules), `--cli scan`, and the log lines say the whole story.

| `advanced.parse_movie_folders` | `Encode HD 3\The Lost Boys.mkv` | `Anime Series (unsorted)\Isekai Shoukan wa Nidome Desu 01.mkv` |
|---|---|---|
| `true` | `OK: type=MOVIE, title='The Lost Boys', source=RULE` | `NEEDS_REVIEW: type=UNKNOWN, source=NONE` |
| `false` | `NEEDS_REVIEW: type=UNKNOWN, source=NONE` | `NEEDS_REVIEW: type=UNKNOWN, source=NONE` |

So the switch changes exactly one row in that pair, and switching it off returns that
row to the 0.18 answer.

What is left is mostly information the library does not hold rather than rules it
does not have. Of the 1,118: **668** had an episode number read but no season
anywhere in the name or the two folders above it (`The Apothecary Diaries - Episode
25 - Maomao…` loose in `Anime Series (unsorted)`), which is a row the review queue
should finish by hand - inventing season 1 is one wrong folder per file; **84** end
in a bare number with no season folder either; **5** contain no digit at all.
Multi-episode names (`SuperKitties.S01E13E14…`) are unresolved *here* on purpose -
they belong to the split job, which reads both numbers off them.

### The rows a source that left the list keeps behind

`\\bmanske-plex-pc\Plex-K\Overflow` is no longer in `source_drives`. It still owns
**5,678 inventory rows**, and 342 of them were offered for moving in the 21:42
quarantine run above - rows no scan will ever reach again, because every crawl starts
from the roots the source list names. (The same run's `Plex-H\Overflow` root does not
exist on the server: the scan logged `Path not found, skipping` and stored 0 rows, so
a dead share costs nothing but a log line while a retired one keeps costing rows.)

The prune job, run against a **copy** of the live database and a copy of the live
config with only `prune_missing_source_rows: true` added - the live inventory was
never opened, and no file anywhere was touched:

| run | log line |
|---|---|
| dry run | `5678 row(s) of 81496 belong to a root the config no longer names`, then `\\bmanske-plex-pc\Plex-K\Overflow: 5678 row(s), 5.3 TB`, then `DRY RUN: ... no row was deleted and no file was touched` |
| apply | `5678 inventory row(s) forgotten from 1 root(s) the source list no longer names. The files themselves were not touched.` |
| apply again | `0 row(s) of 75818 belong to a root the config no longer names` |

One run named exactly the retired share and nothing else: every row under `H:`, `Q:`,
`Plex-J`, the four curated roots and the TV/Movies/Quarantine write roots stayed.
After the apply, `actions_log` holds 5,678 successful `DROP_ROW` entries (each naming
the root that made the row stale), the database holds 75,818 rows, and the remaining
`drive_root` values are exactly the seven roots the config names. The dry run wrote
5,678 rows to `prune_stale_rows_stale_<stamp>.csv/.json` before deciding anything,
which is the only reason the number could be checked before the decision was made.

The GUI path was checked on the live configuration, where the switch is off: the
Inventory tab's **Remove Rows for Missing Sources** button runs the job, the log says
`Removing rows for missing sources is switched off (Settings > Advanced)`, and the
inventory is unchanged at 81,496 rows.

One file stayed flaky in that run and was left alone, as designed:
`\\bmanske-plex-pc\Plex-K\Overflow\Anime Series (unsorted)\My Hero Academia (2016)
S08E11\My Hero Academia S08E01-Toshinori Yagi Rising-Origin 1080p.mkv` timed out at
the 180 s floor and was reported as `Unverified`.

## How to re-run this evaluation

See the "Real-library dry run" section of `docs/tests.md` (process
launch pattern, log locations, throughput sanity checks) and the
`mo_probe_network` target for the network preflight.
