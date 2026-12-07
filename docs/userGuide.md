# User Guide

## What it does

Media Organizer inventories the video files on your drives, identifies
what each one is (TV episode vs. movie, show/season/episode, movie
title/year), quarantines junk, duplicates and files that cannot be used
or named, and renames/moves the rest into a clean library layout.
Everything plans in **dry run** first; nothing moves until you explicitly
apply.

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

Turning the LLM fallback on does not require a full re-scan: every
**Scan Inventory** pass re-reads the file names it already knows (a cheap
string pass, no ffprobe or hashing for unchanged files), so parser
improvements reach an existing inventory by themselves. Files that have
already been planned, moved or quarantined keep their recorded state.

## Using the GUI

Start `MediaOrganizer.exe`. The tab strip picks a tab; each tab shows
its action buttons in the toolbar, its result table in the grid, and the
shared log + progress bar at the bottom. The **Dry run** checkbox is
global and persists immediately.

| Tab | Purpose |
|---|---|
| Dashboard | inventory summary counts by type/status; **Refresh** re-reads the database |
| Inventory | **Scan Inventory** crawls source drives (probe + parse); files unchanged since the last scan keep their probe data but their name is re-parsed; grid lists every file |
| Cleanup | finds junk (`.tmp`, samples, `thumbs.db`, tiny files, fake extensions); grid lists each hit + reason |
| Duplicates | hashes files, groups exact duplicates and same-series/same-episode candidates; shows which copy is kept and why |
| TV | plans (and optionally applies) renames of parsed TV episodes using TVDB |
| Movies | plans/applies movie renames using TMDB |
| Review | regenerates `data\review_queue.json` / `.md` for files the parsers couldn't resolve — fix names or add manual entries |
| Apply | executes `data\decisions.json` (your manual decisions file) |
| Quarantine | **Quarantine Files** moves unusable files (ffprobe cannot read them) and files whose names could not be worked out into `quarantine_dir`; grid lists every candidate with its reason |
| Settings | edits `config.json` (paths, extensions, scoring weights, templates); secrets are not shown or saved here |

The **Source drives** field on Settings has a pencil button that opens a
drives editor: one folder per line, click a line to load it into the
"Current entry" box (Enter or **Update Entry** applies the change),
**Add New Entry** appends what you typed, **Add From Folder...** picks a
folder from the shell tree, **Move Up / Move Down** set scan order,
**Remove Entry** deletes the selected line. Duplicates are ignored.
**OK** rewrites the field (folders joined with `;`), **Cancel** discards;
press **Save Settings** afterwards to persist.

### Advanced options (Settings tab)

The right-hand side of the Settings tab holds the **Advanced** block, in two
captioned columns - *Matching & general* (how a name is derived and what a job
may clean up) and *Quarantine rules* (which files a job is allowed to
move). In a narrow window the two columns stack under the path/key fields
instead. TheTVDB only answers when asked with the *series* name, and in a
real library the file name usually says `Show - Episode Title` (or nothing
useful at all) — so the name is derived from the title and the folder chain
before it is looked up. Every switch is a plain checkbox.

| Checkbox | config key | Default | Effect |
|---|---|---|---|
| Split 'Show - Episode' titles | `split_titles` | on | the series guess is the part before the first ` - ` |
| Use folder name as series | `folder_series` | on | fall back to parent folder names (`Show (2001) S02 E24` → `Scrubs`); library folders such as `Unsorted` are ignored |
| Series folder levels | `folder_levels` | 2 | how many parent folders are consulted (0–5) |
| Query raw title first | `raw_title_first` | off | try the raw file-name title before the derived names |
| Duplicates key = series | `dupes_use_series` | on | group same-series/same-episode copies instead of same-file-name copies |
| Season from season folders | `parse_folder_seasons` | on | a `Show (YYYY) S01 E12` folder supplies the season (and year), so `Episode 07 - Title.mkv` resolves |
| Loose season folder names | `loose_season_dirs` | on | when the TV job looks for the folder a season already sits in, accept `Bewitched Season 2 1080p h265`, `Show () S01 E` and `Show (2023) S01 E12 (complete)` as well as the exact `Show (2001) S02 E24` it writes itself - the season is renamed where it is instead of rebuilt under the destination root |
| Retry unmatched TV rows | `tv_retry_unmatched` | off | the TV job normally looks up a name once and never again, so this puts its own failures (`No metadata match`, `Ambiguous metadata match`) back in play after a parser change |
| Remove empty source dirs | `remove_empty_source_dirs` | on | prune source folders emptied by a move |
| Organize partial seasons | `organize_partial_seasons` | off | plan a season even when episodes are missing |
| Unusable files | `quarantine_unusable` | on | quarantine files ffprobe could not read |
| Unrecognized formats | `quarantine_unrecognized` | off | also quarantine `.vob`/`.rmvb`-style containers (usually ffprobe reads them fine) |
| Unparseable names | `quarantine_unparseable_names` | on | quarantine files whose name never produced a title |
| Low-confidence parses | `quarantine_low_confidence` | on | quarantine files whose title is only a weak guess |
| Re-probe before moving | `verify_probe` | on | run ffprobe a second time; only move a file that fails again |
| Max share moved % | `quarantine_max_share_percent` | 25 | refuse an apply run that would move more than this share of the library (0 = no limit) |
| Wrong audio language | `quarantine_wrong_audio_language` | off | quarantine files with no preferred-language audio **and** no preferred-language subtitles |
| Preferred subs count | `language_accept_preferred_subs` | on | a subtitle track in a preferred language makes the file watchable |
| No audio language tag | `language_flag_unknown_audio` | off | also plan files whose audio streams carry no language tag |
| Untagged subs = none | `language_unknown_subs_are_missing` | on | subtitles with no language tag count as "no subtitles" |
| Fold language aliases | `language_match_alias_tags` | on | `fre`/`fra`, `ger`/`deu`, `chi`/`zho` and `en`/`eng` are the same tag |
| No-dialogue exempt | `language_exempt_no_dialogue` | on | silent films and titles with no spoken language are never "wrong language" |
| Silent year < | `language_silent_year_before` | 1931 | a release dated before this year is treated as silent (0 turns it off) |
| No-dialogue titles (;) | `language_no_dialogue_titles` | empty | titles you know have no dialogue; matched against the parsed title, the official title and the file name |

**Retrying TV lookups.** The TV job normally asks TheTVDB about a series name
once. When it fails, the row is parked in review as `No metadata match` or
`Ambiguous metadata match`, and no later TV run looks at it again - so fixing the
name parser does not help rows that are already parked. Turn on *Retry unmatched
TV rows* after a parser update to put them back in play. Expect a much longer run
(15 minutes rather than 3 on the reference library, because it re-issues some
2,000 searches) and a re-labelled review queue rather than a shorter one: 4,100
rows considered became 7,082, 255 resolved series became 640, and the plan grew
from 3,102 moves to 4,110, while 810 rows moved out of "TheTVDB knows nothing"
into "TheTVDB offered names that did not match", which you can work through by
hand.

The language rule is the one switch that is a matter of taste rather than a
fact about the file, which is why it is off until you turn it on. It uses
`preferred_languages` (top level of `config.json`, default `["en","eng"]`) - the
same list that decides the audio/subtitle bonus in the quality score - and the
inventory columns the scan already wrote, so it needs no extra probing. See
*Quarantining files that will not organize* for what each switch does to a real
library.

The same switches live in `config.json` under `"advanced"` (also
accepted at the top level, see `config.example.json`):

```json
"advanced": {
  "split_titles": true,
  "folder_series": true,
  "folder_levels": 2,
  "raw_title_first": false,
  "dupes_use_series": true,
  "parse_folder_seasons": true,
  "loose_season_dirs": true,
  "tv_retry_unmatched": false,

  "quarantine_unusable": true,
  "quarantine_unrecognized": false,
  "quarantine_unparseable_names": true,
  "quarantine_low_confidence": true,
  "verify_probe": true,
  "quarantine_max_share_percent": 25,

  "quarantine_wrong_audio_language": false,
  "language_accept_preferred_subs": true,
  "language_flag_unknown_audio": false,
  "language_unknown_subs_are_missing": true,
  "language_match_alias_tags": true,

  "language_exempt_no_dialogue": true,
  "language_silent_year_before": 1931,
  "language_no_dialogue_titles": []
}
```

Up to four different names are tried per series; the log shows which one
TVDB accepted, e.g.

```
[TVDB] 'Higehiro - After Being Rejected, I Shaved and Took in a High School Runaway'
       -> Higehiro: After Being Rejected... (2021) tvdb_id=390306
       (series name derived from 'Cell Phone')
```

and a file that still cannot be resolved lists every name it tried in
`series_candidates` inside the review queue.

Recommended order after any change on disk: **Inventory → Cleanup →
Duplicates → TV → Movies**, reviewing each grid in dry-run mode, then
re-running with **Dry run** unchecked.

Cancel (toolbar) requests a stop at the next file boundary; the current
file finishes first.

### Quarantining files that will not organize

The **Quarantine** tab moves three kinds of file out of the library so they
stop cluttering the other plans:

* **unusable** - the inventory says ffprobe could not read the file
  (`File Corrupt`, `ffprobe error`, or a row with no probe data at all).
  Each one is probed **again** before it moves: only a file that fails a
  second time is quarantined, and a file that now reads fine keeps its
  place and gets its inventory row refreshed. A probe failure that looks
  like a *tool* problem (ffprobe not on `PATH`, a launch/pipe error, a
  timeout) stops the run instead - ffprobe never really looked at those
  files.
* **ambiguous** - the file may play perfectly; its *name* just never
  produced a title (`Unparseable filename`, `Low-confidence parse`).
  These land in `...\Unresolved\` where you can look at them in one place.
* **wrong language** (off by default) - the file plays, the name parses, but
  the audio is in a language you do not watch and there are no subtitles to
  rescue it. It lands in `...\Wrong language\`. The rule reads the
  `audio_langs` / `sub_langs` the scan already stored, so it costs no extra
  probing. What counts as "your" languages is the same
  `preferred_languages` list the quality score uses - by default English,
  and `en`/`eng`, `fre`/`fra`, `ger`/`deu` are all understood as the same
  tag. A file with an English dub track *or* an English subtitle track is
  left alone; only files with neither are planned. Switches for every
  judgement call in it:

  | Checkbox | config key | Default | Off/on means |
  |---|---|---|---|
  | Wrong audio language | `quarantine_wrong_audio_language` | off | the rule runs at all |
  | Preferred subs count | `language_accept_preferred_subs` | on | off: subtitles are ignored, only audio decides |
  | No audio language tag | `language_flag_unknown_audio` | off | on: files whose audio has no language tag are planned too |
  | Untagged subs = none | `language_unknown_subs_are_missing` | on | off: files whose subtitles carry no tags are left alone |
  | Fold language aliases | `language_match_alias_tags` | on | off: compare the tags exactly as ffprobe reported them |
  | No-dialogue exempt | `language_exempt_no_dialogue` | on | off: silent films and no-dialogue titles are judged like any other file |

  **Films with nothing to say.** A file whose audio carries no speech cannot be
  in the wrong language: silent-era releases, and titles like *The Red Turtle*
  (2016), avant-garde film or most music video. With *No-dialogue exempt* on,
  any one of three signals leaves the row alone:

  * its audio is tagged `zxx` - the ISO 639-2 code for "no linguistic content",
    which some muxers write;
  * its year is known and below the *Silent year <* field (default 1931). Set
    the field to 0 to turn that test off, or lower it to about 1929 if you would
    rather the early talkies be judged;
  * its title appears in the **No-dialogue titles (;)** field - matched
    case-insensitively against the parsed title, the official title a lookup
    stored, and the file name, where `.`/`_`/`-` count as spaces, so
    `red turtle` also catches `The.Red.Turtle.2016.1080p.mkv`. A `*` works as a
    wildcard (`koyaanisq*`).

  That list starts empty because only you know which titles in a library have no
  dialogue, and the automatic signals are rare: on the reference library 10 rows
  carry a `zxx` audio tag, none of the 1,217 language rows is dated before 1931,
  and 127 of the 1,217 have no year in their name at all - those 127 are the rows
  only a title list could exempt. (Checked: they are 7 titles of foreign-dubbed
  animation, so they belong in the plan, not on the list.) The exemption is worth
  9 rows in the strictest setting (*No audio language tag* on: 1,454 → 1,445),
  because silent and music-only files usually carry untagged audio.

  On the reference library the rule plans 1,217 of 9,478 rows (12.8%) with
  the defaults, while 1,140 files are rescued by an English subtitle track
  and 893 by an English dub track. Turning *Preferred subs count* off takes
  it to 2,331 rows (24.6%, 3.2 TB) - the *Max share moved %* guard is what
  stops an apply run at that size.

Everything else is fixed: already moved/quarantined rows are skipped, as is
anything inside `quarantine_dir`, the TV/Movies destination roots or the
temp directory, so the job never works on its own output. A row that has
both a name problem and a language problem is counted once, as the name
problem.

Files land in `<quarantine_dir>\<TV|Movies|Other>\<reason>\<name>`, the row
becomes `QUARANTINED` with that reason, and a source folder emptied by a
move is pruned. To put one back, move it out of the quarantine folder and
run **Scan Inventory**: the row is found at its new path and re-parsed.

Run it dry-run first, like everything else:

```
[QUARANTINE] 90 candidate(s) from 9478 row(s).
[QUARANTINE] probe still failing: H:\...\Cinderfella - 1960 .avi (no video stream or zero duration (file corrupt?))
[QUARANTINE] Probe failed: H:\...\broken.mkv -> quarantine/TV\File Corrupt
DRY RUN: 90 file(s) would be quarantined, nothing was moved.
```

With the language rule switched on the same library plans far more:

```
[QUARANTINE] 1307 candidate(s) from 9478 row(s).
[QUARANTINE] Wrong audio language: H:\...\Anti-Magic Academy - S01E01 ... [JA]-YURI.mkv -> quarantine/TV\Wrong language
DRY RUN: 1307 file(s) would be quarantined, nothing was moved.
```

Before applying, check the **reason** column. If a run looks too aggressive
- `Unrecognized formats` and the audio language rule are the usual suspects,
both off by default for a reason - turn that checkbox off, or leave the *Max
share moved %* at 25: an apply plan that would move more than that share of
the library is refused with nothing moved.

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
MediaOrganizer.exe --cli quarantine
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
