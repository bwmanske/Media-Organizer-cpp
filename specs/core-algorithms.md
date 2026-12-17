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
   - `Season 1` + `Episode|Ep 2` word forms (both required), and since 0.19.1 the
     episode word **on its own** - `Slow Start Episode 01`,
     `The Apothecary Diaries - Episode 25 - Maomao` - which fills `episode` only and
     stays unresolved until the folder chain supplies a season (117 of the 1,557
     names this library cannot read spell the episode that way)
2. Year:
   - bracketed `(1999)` or `[1999]` anywhere, else
   - a standalone `(19|20)NN` token **that is not the first token**
     (protects "2001 A Space Odyssey"); range 1900–2100; the last
     such token wins.
3. Anime-style episode-only `"- 05"` / `"– 123v2"` (2–3 digits at end,
   optional group brackets after) fills `episode` only — still
   unresolved. The brackets after the number may be space-separated
   (`"Show - 09 (BD 1080P FLAC) [B6B9A1EF]"`): this library's download manager
   appends `" [8F3C21D0]"` to thousands of names, and a rule that only accepted
   them glued together never matched one (0.19.1). A number with a dash on
   **both** sides is the same episode number written in the middle of a name —
   the `"Show - 07 - Episode Title"` convention, `"Fairy Tail 100 Years Quest -
   017 - Strength To Live"` (0.19.1). Only 1–3 digits qualify (a four-digit one
   is a year, and step 2 has already had its turn), and a number with no dash
   before it does not count, which is what keeps `Apollo 13 - The True Story`
   from becoming episode 13.
4. Title cleanup: strip up to 3 leading `[group]`/`(group)` brackets
   (unless that would empty the title); drop trailing release-tag
   tokens (resolution `\d{3,4}[pi]`, codecs `x264/x265/hevc/...`,
   sources `webrip/bdrip/remux/...`, streaming tags `nf/amzn/...`) and the half
   of a bracket group a cut leaves behind — `"[BDRip 1080p HEVC]"` loses
   everything from `1080p` onwards, and the `"[BDRip"` that opens it is not a
   title's last word (0.19.1) — always keeping at least one token; trim trailing
   `- & , ~`.

### Folder steps (after the name, before the LLM)

Both are switchable under Settings → Advanced, and both only ever fill what the
name left empty: a row they resolve is a row the name alone left `UNKNOWN`.

- `parse_folder_seasons` (default on): inside a directory that names the season
  (`"Slow Start (2018) S01 E12 (complete)"`), a number in the file name is the
  episode — leading (`"07 - A Cat and a Girl"`, `"Episode 11 - I Thought We
  Could Win"`) or, since 0.19.1, trailing (`"Assault Lily Bouquet 01"`, `"Tom
  And Jerry 02"`; 85 such names here) as long as something with a letter comes
  before it. The season marker read from a folder takes the same two spellings a
  file name does: `S01`, and the four digits of the year that season first
  aired, `S1940` (0.19.1) — `parseSeasonDirName` and `parseSeasonDirNameLoose`
  recognize that spelling too, so the TV job reuses the directory the files
  already sit in instead of building a second one beside it. Confidence
  0.85–0.90, and a season folder alone never invents an episode.
- `parse_movie_folders` (default on, 0.19.1): a file with no season, no episode
  and no year in its name, sitting in a folder that says *movies* (`Movies`,
  `Film`, `Home Video`, `Legacy Video`, `Encode HD`, `Encode HD 3`, `Encode HD
  Queue` — the digits and size markers are one library splitting one queue
  across folders), is typed `MOVIE` at confidence 0.7 with no year. The movies
  job then asks TMDB for the title, which is where the year comes from; a TMDB
  miss queues the row as `No metadata match` rather than `Unparseable
  filename`. `Video` is the root of both halves of the library and decides
  nothing — a first version that counted it typed 134 anime episodes as movies —
  and none of these folder names ever becomes a series name either.

Classification (the contract):

- title non-empty AND season AND episode → `TV`, confidence 1.0, resolved
- title non-empty AND year (and not TV) → `MOVIE`, confidence 1.0, resolved
- anything else → `UNKNOWN`, needs review (partial fields kept)

The folder steps below can resolve what the name left `UNKNOWN`, at lower
confidence: `TV` at 0.85–0.90 when the season comes from a season directory,
`MOVIE` at 0.7 when it comes from a movie-layout folder (and then with no year —
the year is TMDB's to supply).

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

## 10. Split-file encodes (the split job)

One file, two or three episodes. A release like
`SuperKitties.S01E29E30.Cat.Tree.Caper.-.Showstopper.1080p.DSNP.WEB-DL.DDP5.1.H.264-LAZY`
is the show's intro, episode 29, sometimes an interstitial bumper, episode 30 and credit
bumpers, in one container. Four questions have to be answered: which files are like this,
which episodes they hold, where each one starts and ends inside the file, and what the
outputs are called.

**Which files.** The name decides: after the release chatter is cut away (everything from
the first resolution token - three or four digits followed by `p` - onwards), a season
token `S##` followed by two or more episode tokens `E###` separated by nothing, `-`, `.`,
`_` or whitespace is a split file. A second number with no `E` in front of it is *not*
one: across 800 such files in a real library that spelling never appeared, and `S01E01 2`
reads more plausibly as a count. The part count is bounded (`split_max_parts`, default 4):
a label claiming `S01E01-E12` is a numbering slip in the release, not twelve episodes.

**Which episodes.** The file name gives season and the first/last numbers. The metadata
source can then contradict it, and does: release groups number a season wrong more often
than they print episode titles wrong. So each of that series' TVDB episode names is looked
for in the release's title region - both sides flattened to letters and digits, exact
substrings first (longest at a position winning), then a sliding window scored by an
LCS-derived ratio accepted at 0.85, matches not allowed to overlap. If as many episodes
matched as the name claims, **those** episode numbers are used and the row is noted as
renumbered. Otherwise the label's numbering stands (TVDB's names being used where it has
them), and the names come from the release's own title region, split at ` - `, ` & `,
` - ` or `AND`, when there is nothing else to call the file.

**Where each part starts and ends.** From the file, in seconds:

- A frame-blackness scan (`blackdetect`-style: the shortest black run that counts,
  `split_black_seconds` 0.6, and how many pixels must be near-black to make a frame black,
  `split_black_pixel_percent` 10) over a head, middle and tail window
  (`split_scan_window_seconds`, default 240 s each) rather than the whole file: the intro,
  the credits and - for a two-part file - the meeting point are all near an end or the
  middle, and scanning 45 minutes costs about ten times as much for nothing else. A file
  under 15 minutes is scanned whole. The scan reports times absolute to the file, so the
  windows merge into one timeline; black intervals within 2 s of each other merge, a fade
  out and the fade in after it being one seam.
- Content **starts** at the end of the first black interval that begins 5-200 s in and
  ends by 260 s. Nothing qualifies: the front of the file is kept (an intro that was not
  found should stay in part 1 rather than be cut off) and the row is noted.
- Content **ends** at the start of the **last** black interval in the tail window. The last
  rather than the first, because a credit bumper inside that window would otherwise end the
  final episode early.
- The two edges are chosen **together** (0.19.1): the head window reaches 260 s into the file
  and the tail window starts 250 s before the end, so on a file under about eight minutes one
  gap answers both searches, and a span measured from that gap to itself is no span at all —
  such a file used to stop as *content span too short to split*, which is what the short
  samples did. An edge is kept only if it leaves `2 × edgePadding` (160 s) of content for the
  parts: the earliest intro edge that pairs with the latest credits edge wins; failing that,
  the intro edge is kept and the credits edge dropped (a real intro is worth cutting, and
  credits that follow the last episode then stay in the last part); failing that, the credits
  edge alone; failing that, both ends of the file and the gap's midpoint is left in the seam
  pool to be cut there. Each fallback leaves a note, so the row is **flagged, never silently
  cut**, and the error only remains when the file itself is shorter than the padding needs -
  in which case the message says how long the content span was and what it needed.
- The seams between the parts are the midpoints of the merged intervals inside the content
  span, assigned in episode order to the targets the episode lengths imply - nearest first,
  never out of order, at least `max(100 s, span/(8·parts))` apart. A pool that fits only by
  landing further than 30% of the span from a target describes bumpers, not seams, and is
  rejected.
- A second scan at looser thresholds (`d=1.0`, 25% of the pixels) looks again at the head,
  the tail and a window around each target, for a file that cuts on a fade to near-black.
  Every target must produce one or the pass is refused: a half-estimated plan is not a plan.
- Failing that, the split is **proportional** and the row is flagged. Some
  streaming-service masters have no frame black enough at any threshold, and a cut wrong by
  a few seconds beats no output at all - provided the user is told which numbers are
  estimates. `split_allow_estimated_cuts` off removes the fallback: the file is reported as
  unplannable instead.

**What the parts are called.** `<release prefix>.SxxExx-<Episode Title>.mp4`, the title
dotted and made filesystem-safe, in `<split root> - Output\` mirroring the source's path
under the root (or `split_output_root` + that relative path). Output paths are made unique:
TVDB does list one episode name under two numbers, and two encodes writing one file would
leave one survivor.

**The one contract that is easy to get wrong.** Episode lengths from the metadata source
are a **ratio**, never an absolute cut time. For kids series especially, the listed runtime
is the length of the whole broadcast block - a "12 minute" entry can cover two segments -
so a target built by adding runtimes to the start of the content cuts the middle of an
episode. Used as a share of the content span they aim the search and detect a plan that
does not look like the episodes it claims; used as times they are wrong more often than
right. Two sanity notes follow from them: a part more than 30% of `content/parts` away from
its proportion, and part lengths differing by more than 55% of the longest.

## 11. Encoding one part of the plan (the split-encode job)

**The command is a contract, not a preference.**

```
HandBrakeCLI -i "<source>" -o "<out>\<name>.part.mp4"
    --start-at seconds:<start> --stop-at seconds:<stop - start>
    --preset-import-gui --preset "<preset>"
```

Two details are load-bearing, and both were learned the expensive way:

- Both range arguments need the `seconds:` unit prefix. A bare number is accepted by the
  parser, **ignored**, and the whole file is encoded: exit code 0, a log full of
  encouragement, and an output that is the source again. Verified on HandBrakeCLI 1.9.2 and
  1.11.2.
- `--stop-at` is a **duration counted from** `--start-at`, not an end position. Passing
  the plan's own `stop` makes a part short by exactly the length of the intro.

The preset is imported from the user's HandBrake GUI list (`--preset-import-gui`), so the
encoder's quality settings live in one place that the user already edits, instead of being
re-invented as another fifty config keys.

**Then measure the result.** The encoder writes a part file; the program never calls a part
file by its planned name.

| Check | Rule | Why |
|---|---|---|
| encode tolerance | `abs(measured - wanted) <= max(6 s, 3% of wanted)` | a keyframe interval plus a container's rounding costs more than 6 s on a short part, and anything beyond 3% means the encoder did not honour the range |
| an output already on disk | size >= 20 MB **and** `abs(measured - wanted) <= 3 s` | a file this program did not just write gets no second chance, so only a near-exact match is trusted as already finished |
| a part file from a stopped run | the encode tolerance, and it is kept when it fails because of a timeout or a cancel | re-encoding ten minutes of work to find the same result is waste; re-publishing a truncated file is worse |

The verdict is a small state machine (`classifyEncode`): `done` + publish, `failed` +
delete the part, `cancelled` + keep it. Publishing is `rename`, never copy, so an output
is either the whole measured thing or absent.

**The batch assumes the network is unfriendly.** Per chunk: create the folder (retrying for
up to 900 s while the share is silent), look for an output already done, look for a
salvageable part, run the tool with a timeout, measure, rename with up to 8 attempts (the
encoder's own process, antivirus and the media server all hold a just-created file), record
the outcome on the chunk row. Whole batch: only chunks not already `done`, then
`split_encode_passes` passes over the failures with a 15 s pause and a share check between
passes. Cancel is polled every 2 s while the tool runs, so a chunk interrupted by Cancel
stops the encode instead of finishing it, and the chunks never reached are counted apart
from the ones that failed.

**Long paths.** HandBrakeCLI refuses a path of 260 characters or more (`unrecognized file
type`, `0 valid titles`) on files that `ffprobe` reads happily, and it does not accept
the `\\?\` spelling either. So the path is shortened instead: reuse a drive the machine
already maps to that share, otherwise map the deepest root containing the file
(`WNetAddConnection2W`, not `subst`, which refuses a UNC target) on a letter that is
free and not one of the Q-T range Explorer shows without telling you, and unmap whatever
this run made when it ends. A path that still cannot be shortened is reported with its
length, because that is the part a user can change.
