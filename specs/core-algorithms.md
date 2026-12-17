# Core Algorithms

Platform-independent rules. A port must reproduce these decisions;
unit tests encode the same expectations.

## 1. Filename parsing (pipeline)

```
ruleParse(name) ──resolved?──> done (source=RULE)
      │ unresolved
      ▼
llm_cache hit? ──> done (source=LLM-CACHE)
      │ miss
      ▼
LLM chat parse (if enabled) ──> cache + done (source=LLM)
      │ failed/disabled
      ▼
UNKNOWN, source=NONE, needs_review
```

### Rule parser (deterministic, case-insensitive)

Input: file stem. `.` and `_` are normalized to spaces first.

1. Season/episode — first match wins, matched text is removed:
   - `S01E02` / `s1e2` / `S01 E02` / `S01-E02`:
     `\bs(\d{1,2}|(?:19|20)\d{2})[\s._\-]*e(?:p[\s._\-]*)?(\d{1,3})\b`
   - the episode marker spelled out: `S01EP11` / `S01 EP 11` (anime releases);
   - a 4-digit season, which is the year that season first aired:
     `S1950E01` → season 1950, episode 1 (cartoon shorts are catalogued
     this way). Only `19xx`/`20xx` is accepted, so `S1234E01` stays
     unresolved rather than inventing season 1234;
   - `1x02`: `\b(\d{1,2})x(\d{2,3})\b`
   - `Season 1` + `Episode|Ep 2` word forms (both required)
2. Year:
   - bracketed `(1999)` or `[1999]` anywhere, else
   - a standalone `(19|20)NN` token **that is not the first token**
     (protects "2001 A Space Odyssey"); range 1900–2100; the last
     such token wins.
3. Anime-style episode-only `"- 05"` / `"– 123v2"` (2–3 digits at end,
   optional group brackets after) fills `episode` only — still
   unresolved.
4. Title cleanup: strip up to 3 leading `[group]`/`(group)` brackets
   (unless that would empty the title); drop trailing release-tag
   tokens (resolution `\d{3,4}[pi]`, codecs `x264/x265/hevc/...`,
   sources `webrip/bdrip/remux/...`, streaming tags `nf/amzn/...`,
   always keeping at least one token); trim trailing `- & , ~`.

Classification (the contract):

- title non-empty AND season AND episode → `TV`, confidence 1.0, resolved
- title non-empty AND year (and not TV) → `MOVIE`, confidence 1.0, resolved
- anything else → `UNKNOWN`, needs review (partial fields kept)

TV files with no filename year may take the year from a `(YYYY)`
directory component.

### LLM review flags

An LLM result is still review-flagged when: type UNKNOWN, confidence
< 0.5, TV missing season/episode, or MOVIE missing year.

## 2. ffprobe quality capture

Run `ffprobe -v error -print_format json -show_format -show_streams`.
Store: height of the largest video stream, overall bitrate, duration,
video codec, sorted unique audio/subtitle language tags.

Since 0.5 the probe also stores what a copy comparison needs: the video
profile and level (normalized so h264 `41` and hevc `120` both read as 4.0/4.1
style levels), the HDR tag derived from `color_transfer` / `color_primaries`
(`smpte2084` or `pq` = HDR10, `arib-std-b67` or `hlg` = HLG, bt2020 primaries =
BT2020), `pix_fmt`,
and one entry per audio and per subtitle track holding
`tag|language|default|title` (`und` when the file tags no language). Track
dispositions are often unset in this kind of library, so "the default track"
falls back to the first track of that kind, which is what a player does.

Quality score:

```
score = height * score_weight_height
      + (bitrate/1e6) * score_weight_bitrate_mbps
      + (audio lang ∈ preferred ? score_bonus_preferred_audio : 0)
      + (sub  lang ∈ preferred ? score_bonus_preferred_subs  : 0)
```

(only for probed files; unprobed files score nothing).

## 3. Duplicate detection and ranking

Considered rows: status PARSED/PLANNED, media_type ≠ UNKNOWN, still on
disk.

- Pass 1 **HASH**: group by `(file_size, quick_hash)` where hash is
  SHA-256 of the entire file (computed during scan for probed files at
  or above `min_valid_file_size`); groups of ≥2.
- Pass 2 **title**: remaining rows grouped by
  `TV|title|season|episode` or `MOVIE|title|year`, where title is
  `official_name` when present else `parsed_title`; groups of ≥2.

Rank inside each group, best first:

1. `quality_score` descending
2. `file_size` descending
3. `file_path` ascending (stability — identical ranking on every run)

The first entry is kept; all others are quarantined with reason
`Duplicate`.

## 4. Junk classification (checked in order, first hit wins)

1. extension ∈ `junk_extensions`
2. full lower-case name ∈ `junk_filenames`
3. stem contains a `junk_name_patterns` substring at a word boundary
4. known media extension AND size < `min_valid_file_size`

## 5. Path safety

- Sanitize component: replace `<>:"/\|?*` and control chars with
  spaces, collapse repeats, trim spaces/dots (Windows rules; keep this
  even on other platforms for library portability).
- Templates render `{field}` / `{field:NN}` (zero-padded) placeholders.
- Shorten: if a component exceeds `max_name_length`, truncate; when
  `name_shorten_keep_extension`, keep the extension intact.
- Long-path escape: when the full path length exceeds
  `min(260, max_path_length)`, operate through the platform's
  long-path mechanism (Windows `\\?\` prefix; Linux/macOS need nothing).
- Moves never overwrite: if the target exists and content differs,
  append ` (2)`, ` (3)`, … before the extension.
- Quarantine layout: `<quarantine_dir>/<MediaSubdir>/<original name>`,
  sub-mapped by media type, with the reason recorded in the database;
  collisions handled by the same suffix rule.

## 6. Title matching

Normalization: lower-case, keep only `[a-z0-9]`.

`titlesMatch(query, candidate)` — used for lenient checks (e.g.
re-identifying an already-organized season directory):
true if one normalized title contains the other (e.g. `Breaking` ⊂
`Breaking Bad` — deliberate, documented), else true when the
intersection of alphanumeric tokens covers ≥ 60% of the query's
tokens.

`titlesMatchStrict(query, candidate, year, candidateYear, exactOnly)` —
used for TVDB/TMDB candidate acceptance:
- normalized equality; else
- containment when the shorter side is ≥ 8 chars and length ratio
  passes an asymmetric threshold (query shorter → 0.8 strict side;
  candidate shorter → 0.6 lenient side); else
- token overlap ≥ 0.8 in **both** directions.
Then, if both years are known, they must be equal.
`exactOnly=true` restricts to normalized equality.

Search-result selection (`pickBestCandidate`): prefer a normalized
exact title match (among those, prefer the exact year); otherwise
prefer the first result with the exact year; otherwise the first
result.

## 7. Quarantine selection (the quarantine job)

Which rows may leave the library is configuration (see configuration
§ Advanced/quarantine); the shape below is not switchable.

Candidate rules, each with its own switch:

| category | row condition | quarantine reason |
|---|---|---|
| unusable | `quarantine_reason` ∈ {`File Corrupt`, `ffprobe error`}, or no probe data at all (no height, no duration) | the recorded reason |
| unrecognized | `quarantine_reason` = `Not a recognized file format` (default off) | `Not a recognized file format` |
| ambiguous names | status `NEEDS_REVIEW` and `review_reason` = `Unparseable filename` | `Unresolved` |
| ambiguous parse | status `NEEDS_REVIEW` and `review_reason` = `Low-confidence parse` | `Unresolved` |
| audio language | no preferred-language audio track and no preferred-language subtitle track (default off) | `Wrong language` |

### The language decision

Reads only the `audio_langs` / `sub_langs` columns the scan wrote - no probe,
so a whole-library decision costs one query. Both sides of every comparison go
through one normalizer: trim, cut at `-`/`_` (`eng-GB` → `eng`), lower case,
truncate to three letters (`english` → `eng`), expand ISO 639-1 (`en` → `eng`),
fold ISO 639-2/B into 639-2/T (`fre` → `fra`, `ger` → `deu`, `chi` → `zho`); the
`language_match_alias_tags` switch controls the last two steps only.

In order, first match wins:

1. Row has no probe data (no height, no bitrate, no duration) → **unknown**,
   never moved: empty language columns there mean the probe never ran, which is
   the unusable rule's question.
2. `preferred_languages` normalizes to nothing → **unknown**.
3. No-dialogue exception (`language_exempt_no_dialogue`) → **usable**. A file
   with nothing to say cannot be in the wrong language. Three signals, any one
   is enough: an audio tag of `zxx` (ISO 639-2 "no linguistic content", written
   by the muxer), a known year below `language_silent_year_before` (the silent
   era), or a title matching `language_no_dialogue_titles` - compared over the
   parsed title, the official title and the file name, ASCII-folded, with
   `.`/`_`/`-` treated as spaces and `*` as a wildcard.
4. A subtitle tag in a preferred language → **usable** (skipped when
   `language_accept_preferred_subs` is off).
5. An audio tag in a preferred language → **usable**. This is what keeps dubbed
   anime: `jpn,eng` is usable even though the default track is Japanese.
6. No audio tag carries a language (`und` / `mis` / `zxx` / `xxx`, or the column
   is empty) → **unknown**, or unusable if `language_flag_unknown_audio` is on.
7. No subtitle tag carries a language and `language_unknown_subs_are_missing` is
   off → **unknown** (no evidence about subtitles, leave it alone).
8. Otherwise → **unusable**: the row knows its audio is a language outside
   `preferred_languages` and offers nothing in one to read.

Note what "primary audio" deliberately does *not* mean here: the rule asks
whether *any* audio track is in a preferred language, not whether the
default-flagged track is. ffprobe reports a `default` disposition per stream,
but the inventory does not store it, and the difference is large - 3,367 rows in
this library carry English audio next to another language, so a stricter rule
would flag 4,584 rows (48% of the inventory) where this one flags 1,217 (12.8%).

Exclusions and invariants:

* Only unfinished rows (`SCANNED`, `PARSED`, `NEEDS_REVIEW`, `PLANNED`,
  `FAILED`) are candidates.
* A path under `quarantine_dir`, either destination root or `tmp_work_dir`
  is never a candidate (path comparison case- and separator-insensitive,
  `\\?\` ignored).
* One row produces at most one candidate, checked in the order above: a probe
  problem outranks a name problem, which outranks the language question - the
  earlier ones are what block filing the file. Output order is by path, so a
  plan is reproducible.
* Unusable candidates are re-probed (unless verification is switched off),
  each probe allowed the time its own size and source work out from
  `probe_local_mb_per_second` / `probe_share_mb_per_second`, floored at
  `probe_timeout_seconds` (see Configuration), and only move when the probe
  fails again **for a file reason**. A tool failure (ffprobe missing, launch or
  pipe error) aborts the run; a probe that runs out of time, or whose output
  never arrives, proves nothing, so that one file is named in the log - with the
  allowance that ran out - counted
  and left where it is while the run continues. A file that probes cleanly
  stays put, and in apply mode its row is updated from the fresh probe.
* Apply mode refuses the whole run when the plan exceeds
  `quarantine_max_share_percent` of the inventory row count; a dry run is
  never refused.

## 8. Copy comparison (the plex job)

Report-only: it answers "which copy of this title is better" and never plans a
move. Both copies are described by the same fields the scan stores: video
codec/profile/level/height, HDR tag, pixel format, and the audio and subtitle
track lists with language, title and default flag.

**Pairing.** Reuse the duplicates job's candidate keying (content groups by size +
quick hash; TV: derived series + season + episode; movie: normalized title + year)
so "the same title" means the same thing in both reports. Keep only groups holding
at least one curated row and one uncurated row; when a side has several candidates,
take that job's own quality ranking for each side. A row with no stored stream
detail is re-probed first when that switch is on, otherwise it scores as unknown
(0) and the report says so.

**The one override.** "Prefer H.264 High profile at level 4.1" is stated without a
trade-off, so it is not a weight: if one copy is that exact encode and the other is
not H.264 at all, that copy wins the pair regardless of the score, and the report
notes it. Between two H.264 encodes the ordinary score still weighs profile and
level, and a preferred copy that is merely not High@4.1 does not override anything.

**Scores.** Each copy is scored independently; every rule is a switch, and the
preferred-language list is the shared `preferred_languages`.

| rule | effect |
|---|---|
| encode | H.264 High@4.1 +96, H.264 High at another level +72, HEVC +48, any other H.264 profile +24 (rank x 24) |
| size | movie target / TV target: exact +30, above target +18, at least 3/4 of target +10, below that +0 |
| audio | a preferred-language track present +25, no such track and the default audio is a known foreign language -15, anime with original-language audio only -5, no language tags at all 0 |
| default audio | the default (or first) audio track is a preferred language +8; otherwise -5 for non-anime with a known language |
| subtitles | a preferred-language subtitle track +15, only foreign subtitle tracks -15, no subtitles at all while the audio is also not preferred -20, **no subtitles and the audio already needs no translation 0**, no track information at all 0 |
| default subtitle, non-anime | a preferred-language subtitle is the default (or first) +5 |
| anime, signs/songs track | present +12, absent -8 |
| anime, default subtitle | English/ preferred audio: the signs/songs track is the default +12, otherwise when one exists -8. Original-language audio: the default subtitle is a preferred-language dialogue track +12, otherwise when one exists -8 |

**What counts as anime.** Only signals from the file itself: an audio track tagged
Japanese/Chinese/Korean that is the default (or the majority of the tracks - a
dubbed release carries the original language among many, which is not anime), a
title written in CJK characters, or an `Anime` folder segment in the path. A TMDB
*Animation* genre match marks a title as animation and never triggers the
signs/songs rules; the genre answer is cached (keyed by media type + title + year)
so re-runs cost no requests.

**What is never scored.** Colour: differing HDR tags or pixel formats produce a
`check by eye:` note and leave the verdict alone, because a bad conversion is a
judgement only a viewer can make. Byte-identical copies are reported as identical
when the hashes match, and as "same size, unverified" when curated files were not
hashed.

**Output.** One plan row per title: group key, title kind, both row ids and paths,
both video strings, both track lists, both scores, the verdict
(`keep Plex` / `keep uncurated` / `identical copy` / `tie`) and the concatenated
notes that explain the difference. Rows follow the duplicates job's group order
(content groups first, then title keys in sort order), so a re-run is
reproducible. No apply path exists for this job.

## 9. Inventory rows for a source that is gone (the prune job)

An inventory row remembers the root it was crawled from. Take a share out of
`source_drives` and the rows stay: they are counted as the library, offered to
Quarantine (measured: one retired share left 5,678 rows, 342 of them candidates on
the next run), and no crawl will look at them again, because every crawl starts
from the roots the config names.

**Which rows.** A row is stale when the root it stores belongs to none of the
roots the app knows: `source_drives`, `plex_drives`, `tv_destination_root`,
`movie_destination_root`, `quarantine_dir` and `tmp_work_dir`. The write
roots are part of the list because a moved row is stored under where it went -
leaving them out would call every organized file stale. Roots compare the way
Quarantine compares paths (case-insensitive, `/` and `\` the same, a `\\?\`
prefix and a trailing separator ignored), and a root counts as known when it is
inside a known root **or contains one**: a config narrowed from `H:\Media` to
`H:\Media\TV` does not make the wider rows stale. A row with no root stored is
judged by the folder its own path names.

**Guards.** `advanced.prune_missing_source_rows` is off by default, and the job
refuses when it is: forgetting files the app was never told about is not a default.
With no root configured at all, nothing is stale - a broken config must not empty
the library. Only rows are deleted, never files, every deletion goes to
`actions_log` (`DROP_ROW`, with the root that made it stale), and both modes
write the list as a CSV/JSON report first. A dry run deletes nothing.
