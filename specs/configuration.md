# Configuration

Three layers, all resolved at startup (and on Settings save). They live in the
program's **home folder**, not beside the executable:

- **home** = `%APPDATA%\MediaOrganizer` (the roaming application-data folder from
  the shell folder API), or `MEDIAORGANIZER_HOME` when that environment variable
  is set. The home is created if missing; if it cannot be created, the folder the
  executable runs from is used instead and the log says so.

1. `config.json` — in the home. Safe to share/commit. All
   keys below unless marked secret-only.
2. `config_local.json` — in the home, gitignored. Secrets
   only: `TVDB_API_KEY`, `TVDB_PIN`, `TMDB_API_KEY`,
   `OPENROUTER_API_KEY`.
3. Environment variables with the same names as the secret keys.
   **Environment always wins over config_local.json.**

A reference copy ships as `config.example.json`. Missing files fall
back to the defaults below. All string paths accept and normalize long
paths; trailing separators on roots are trimmed.

Before any of this, the first run of a release that moved these files copies
`config.json`, `config_local.json` and the whole `data\` tree from the folder the
executable runs into the home, when that folder has a `config.json` and the home
folder did not exist yet. Nothing there is deleted, and a home that already exists
is never refilled. `--cli paths` prints every resolved location.

## 1. Paths

| Key | Type | Default | Meaning |
|---|---|---|---|
| `source_drives` | string[] | — | roots to crawl (also used by cleanup/duplicates). A root may be a local folder, a mapped drive letter or a network share (`\\server\share\folder`); with `normalize_paths` on, each root is canonicalized before it is crawled - a mapped letter becomes the share it points at, an address becomes the name it resolves to, the host is lower-cased and its local DNS suffix dropped - and roots that name one folder are crawled once |
| `plex_drives` | string[] | - | roots of the **already curated** library (the folders a Plex server serves). Scanned into the same inventory, but marked `source_kind='plex'` and left out of the organizing jobs |
| `split_roots` | string[] | - | roots that hold **split-file encodes**: one file holding two or three episodes (`S01E29E30`). These are not source drives - the files stay where they are and episode files are copied *out of* them, so this list is crawled only by the Split Files job and never by scan/cleanup/duplicates/tv/movies. Set from the **Split-encode folders** row of the Encoding dialog (**File > Settings > Encoding**), which has the same list editor as the two drive lists. A multi-episode file found under a source drive is still noticed, through its name, without being listed here |
| `split_output_root` | string | "" | where the per-episode files go. `""` means beside the source: each `split_roots` entry gets a sibling folder named `<root> - Output`, with the source's path under the root mirrored inside it, so one batch of outputs sits alongside the folder it came from and a re-run finds what it already made. Anything else is that folder instead, still mirroring the relative path. Set from the **Split-encode output** row of that dialog, which has the same folder picker as the data folder |
| `split_handbrake_dir` | string | "" | the folder holding the HandBrakeCLI executable used by **Encode Episodes**; `""` means find it (see §14). The Encoding dialog's **HandBrakeCLI folder** row, with a folder picker, and a red badge on that row when the folder is missing, is a file, or holds no `HandBrakeCLI.exe`. Up to 0.20.0 the key was `split_handbrake_path` and named the exe; such a value is read as the folder it sits in, and the next save writes the new key |
| `split_preset` | string | `BHP-720p` | the name of a preset in your own HandBrake **GUI** preset list, which is what the encode batch uses. the Encoding dialog's **TV Encode preset** row (see §14) |
| `split_movie_preset` | string | `BHP-1080p` | the preset meant for a movie-sized cut, kept separate because a movie part wants a different target height from a half-hour episode. The Encoding dialog shows it as **Movie Encode preset** and the config round-trips it; the encode pass still uses `split_preset` for every chunk until it tells the two kinds apart |
| `tv_destination_root` | string | — | destination for organized TV |
| `movie_destination_root` | string | — | destination for organized movies |
| `quarantine_dir` | string | — | quarantine destination |
| `tmp_work_dir` | string | "" | optional scratch dir for moves (empty = direct move) |
| `data_dir` | string | "" | where the program's own working files go: `""` means `<home>\data`, anything else is that folder instead. Set from the **Data folder** row of the Library paths dialog, which shows the resolved path and stores nothing when it equals the default. The config file itself always stays in the home. Trailing separators are trimmed and a value of only separators falls back to the default |

Derived anchors: `data_dir` (or `<home>/data`) holds
`media_inventory.db`, `logs/`, `reports/`, `review_queue.json`,
`review_queue.md`, `decisions.json`. They are derived in one place
(`ConfigManager::finalize`), so one setting moves all of them; `--cli paths`
prints each one with the row count of the database it opens.

## 2. Safety flags

| Key | Default | Meaning |
|---|---|---|
| `dry_run` | `true` | plan-only for all destructive jobs |
| `remove_empty_source_dirs` | `true` | prune source dirs emptied by moves |
| `organize_partial_seasons` | `false` | organize a season even when not all episodes are present |
| `review_planned_changes` | `true` | an apply run stages its changes for review (the Job limits dialog's **Review plan before applying**); off, the job applies them at once, as before 0.8. `--cli --no-review` for one invocation. See [workflows.md](workflows.md) |

## 3. Media & scoring

| Key | Default | Meaning |
|---|---|---|
| `video_extensions` | `.mkv .mp4 .avi .m4v .ts .wmv .mov .flv .webm .mpg .mpeg` | scanned + organized |
| `unrecognized_media_extensions` | `.rmvb .vob .divx .f4v .m2ts .mts .3gp .ogv` | inventoried as UNKNOWN, sent to review |
| `score_weight_height` | 10.0 | quality score: height (px) × weight |
| `score_weight_bitrate_mbps` | 5.0 | quality score: bitrate (Mbps) × weight |
| `score_bonus_preferred_audio` | 50.0 | +bonus if any audio stream in `preferred_languages` |
| `score_bonus_preferred_subs` | 25.0 | same for subtitle streams |
| `preferred_languages` | `["eng", "en"]` | ISO-639 codes used for the bonuses |

## 4. Junk rules (cleanup job)

| Key | Default |
|---|---|
| `junk_extensions` | `.tmp .part .partial .bak .old .ghost .download .crdownload .rejected .temp` |
| `junk_name_patterns` | `sample, trailer, preview, watch online, downloaded from, promo, teaser` (case-insensitive substrings) |
| `junk_filenames` | `thumbs.db, desktop.ini, .ds_store, @eadir, .trash, recycler` (exact, case-insensitive) |
| `min_valid_file_size` | 1024 bytes — smaller media files are suspect |

## 5. Path limits

| Key | Default | Meaning |
|---|---|---|
| `max_name_length` | 255 | max single component length before shortening |
| `max_path_length` | 260 | max full path length before shortening; long-path escape kicks in at `min(260, max_path_length)` |
| `name_shorten_keep_extension` | `true` | truncation preserves the extension |
| `normalize_paths` | `true` | one canonical spelling per library path: roots are canonicalized as above, and stored rows are re-keyed to the spelling the scan produces, merging rows that turn out to name one file twice. Off, every path is used exactly as written |

## 6. Quarantine vocabulary

`quarantine_reasons` (default): `Duplicate`, `File Corrupt`,
`ffprobe error`, `Not a recognized file format`, `Unnecessary file`,
`Unresolved`, `Name too long`, `Wrong language`. Jobs only use these values;
the list is configurable for localized deployments, and a reason is also the
sub-folder name under `quarantine_dir` - so a trimmed list means the job falls
back to `Unresolved` rather than inventing a folder.

## 7. Name templates

Placeholder syntax `{field}` with optional `:NN` zero-padding.

| Key | Default | Fields used |
|---|---|---|
| `tv_season_dir_template` | `{show} ({year}) S{season:02d} E{ep_count:02d}` | show, year, season, ep_count |
| `tv_episode_file_template` | `{show} S{season:02d}E{episode:02d} - {episode_name}{ext}` | show, season, episode, episode_name, ext |
| `movie_dir_template` | `{title} ({year})` | title, year |
| `movie_file_template` | `{title} ({year}){ext}` | title, year, ext |
| `unknown_episode_name` | `Unknown Episode` | used when TVDB has no episode title |

Rendered names are then sanitized (illegal characters replaced, length
shortened per §5). The season directory is also *parsed* with the regex
`^(.+?)\s*\((\d{4})\)\s*S(\d{1,3})\s*E(\d{1,4})$` to re-identify
already-organized files on later scans.

## 8. Metadata lookup endpoints

Not configurable: the TVDB v4 (`https://api4.thetvdb.com/v4`) and TMDB
(`https://api.themoviedb.org/3`) endpoints are compiled into the clients.
Only the credentials are configured — `TVDB_API_KEY`, `TVDB_PIN`,
`TMDB_API_KEY` in `config_local.json` or the environment (§Layers above).

## 9. Advanced: how the TV series name is worked out

Keys live in the nested `"advanced"` object; the same names are also read at
the top level, so a hand-edited file keeps working. Every one of them is a
checkbox in one of the dialogs under **File > Settings**.

| Key | Default | Meaning |
|---|---|---|
| `split_titles` | `true` | for `Show - Episode Title` names, the series guess is the part before the first ` - ` (the raw title matched TVDB for 38 of 719 such rows) |
| `folder_series` | `true` | fall back to the parent folder names: `Show (YYYY) S01 E24` yields `Show` |
| `folder_levels` | 2 | how many parent directories are consulted (0 = never, clamped to 0..5) |
| `raw_title_first` | `false` | query the raw file-name title before the derived names |
| `dupes_use_series` | `true` | group TV duplicates by derived series + S/E rather than raw title + S/E (26 TV groups → 265 with this on) |
| `parse_folder_seasons` | `true` | take the season (and year) from a `Show (YYYY) S01 E24` directory, so episode-only names resolve |
| `parse_movie_folders` | `true` | type a file `MOVIE` when it sits in a movie-layout folder (`Movies`, `Film`, `Encode HD`, `Encode HD Queue`) and its name says nothing else; no year is invented - the movies job asks TMDB for the title and takes the year from the answer |
| `loose_season_dirs` | `true` | recognize season directories this program did not write, so the TV job renames or reuses the folder the files sit in instead of building a second one under the destination root |
| `tv_retry_unmatched` | `false` | let the tv job look again at rows its own previous pass could not resolve (`No metadata match`, `Ambiguous metadata match`) |

`loose_season_dirs` decides how the TV job identifies an *existing* season
directory. Off, only the exact shape this program writes - `Show (2001) S02 E24` -
counts. On, a directory also counts when the year or the episode count is missing
(`Dragon Ball Z Kai () S01 E`), when a note trails it
(`The Dangers in My Heart (2023) S01 E12 (complete)`), when the season is spelled
out with encode noise after it (`Bewitched Season 2 1080p h265`), or when the year
sits after the season. A bare `Season 2` counts too, matched on the season number
alone. What is recognized changes where files go: an unrecognized folder means the
season is rebuilt under `tv_destination_root` and the original is left behind.
Measured on the reference library, the plan is the same 3,102 moves either way,
but of the 236 directories holding TV rows 46 match strictly and 218 loosely, so
1,790 files move inside the tree they are already in rather than 521, and 35
directories are renamed in place instead of 2.

`parse_movie_folders` (0.19.1) lets the *folders* decide a file's type when the name
cannot. The rule parser needs a year in the name to call anything a movie, and this
library's `Legacy Video\Encode HD 2` through `Encode HD Queue` folders hold 35 movies
whose names carry none - `The Lost Boys.mkv`, `Whisky Galore.mkv` - so every one of
them was scanned as `UNKNOWN / Unparseable filename`. With the switch on, a file with
no season, no episode and no year in its name, in a folder named `Movies`, `Film`,
`Home Video`, `Legacy Video`, `Encode`, `Encode HD`, `Encode HD 3`, `Encode HD Queue`
(the digits and size markers are one library splitting one queue across folders, not a
second name), is typed `MOVIE` at confidence 0.7 with no year. That is not a guess at
a date: it hands the row to the movies job, which searches TMDB by title and takes the
year from the answer; if TMDB has no match, the row goes to the review queue as
`No metadata match`, which says what actually went wrong. Two things keep it honest:
`Video` - the root of both halves of this library - decides nothing (a first version
that counted it typed 134 anime episodes as movies), and a name that says anything
about an episode or a season is left to the TV rules. Of the 1,557 names the offline
parser check could not read, 35 resolve this way; switched off, they are exactly the
0.18 rows again.

`tv_retry_unmatched` widens which rows the tv job reads. By default a row is
looked up once: after a failed lookup it sits in review as `No metadata match` or
`Ambiguous metadata match` and no later `tv` run touches it again, so a parser
improvement never reaches the rows already parked there - 2,982 of 7,166 TV rows
on the reference library. Switching this on puts those two reasons back in play:
measured on that library, the run considers 7,082 rows instead of 4,100, resolves
640 series instead of 255, and plans 4,110 moves instead of 3,102 - at 15 minutes
instead of 3, since it re-issues some 2,000 searches. It is off by default for
that cost, and because TheTVDB still refuses most of those names: of 150 sampled
failing `(title, year)` pairs (237 rows), 140 come back with no candidate
carrying that name at all, and not one was blocked only by a year disagreement.
`No TVDB API key` rows are always retried, with or without this switch, since the
key may have appeared since.

Order of series-name guesses: split title, then the nearest plausible folder
(`Unsorted`, `TV`, `HDTV`, ... never count as a series), then the raw title —
up to 4 distinct guesses per (series, year) group, deduplicated. The winning
query and `tvdb_id=` are logged, and all guesses are recorded in the review
context (`series_candidates`) when a group needs review.

## 10. Advanced: what the quarantine job may move

Same nested `"advanced"` object, same flat-key fallback, and the same
checkboxes in the **Quarantine rules** dialog. They only affect the `quarantine` job: nothing
here lets a job write in dry run.

| Key | Default | Meaning |
|---|---|---|
| `quarantine_unusable` | `true` | move files the inventory says ffprobe could not read (`quarantine_reason` `File Corrupt` / `ffprobe error`, or a row with no probe data at all) |
| `quarantine_unrecognized` | `false` | also move `Not a recognized file format` rows; off by default because ffprobe usually reads `.vob`/`.rmvb`-style containers fine, and this library happens to have none (all 9,478 rows are `.mkv`/`.mp4`/`.avi`) |
| `quarantine_unparseable_names` | `true` | move `NEEDS_REVIEW` rows whose review reason is `Unparseable filename` |
| `quarantine_low_confidence` | `true` | same for `Low-confidence parse` |
| `verify_probe` | `true` | re-run ffprobe on every unusable candidate first; move it only if the probe fails again, and repair the inventory row if it now succeeds |
| `probe_timeout_seconds` | 180 | the **floor** on how long one ffprobe may run for a file, whatever its size (clamped to 5..86400). A probe that runs out of time proves nothing, so that file is left alone and named in the log; it does not stop the run. Applies to every probe: the scan, this re-probe, and the Plex comparison |
| `probe_local_mb_per_second` | 60 | read rate assumed for a volume attached to this machine, used to work out what the file's size is worth in seconds (clamped to 1..10000) |
| `probe_share_mb_per_second` | 30 | read rate assumed for a UNC share or a mapped network drive, which answers a file request at about this rate whatever the network behind it claims (clamped to 1..10000) |
| `probe_margin_percent` | 25 | percentage added to that read time for a slow moment on the disk or the wire (clamped to 0..1000) |
| `probe_spinup_seconds` | 30 | seconds added once for a spinning disk to come up to speed (clamped to 0..3600) |

The allowance one probe gets is derived, not fixed:

```
seconds = ceil(MB / MB per second) * (100 + probe_margin_percent) / 100
          + probe_spinup_seconds
seconds = max(seconds, probe_timeout_seconds)        // the floor
seconds = min(seconds, 86400)                        // never over a day
```

`MB` is the size from the directory listing (1 MiB), `MB per second` is the share
rate when the path is a UNC path or a drive Windows reports as `DRIVE_REMOTE`, and
the local rate otherwise; a file with no size in the listing gets the floor. The
one-day ceiling exists because a probe is one file of a 67,000-file scan. The
timeout text quotes its own arithmetic - `ffprobe timed out after 93s (1470.3 MB
read at 30 MB/s on a share, +25%)` - so a log line can be checked against the file
that produced it.

| `quarantine_max_share_percent` | 25 | refuse an **apply** run that would move more than this share of the inventory (clamped to 0..100; 0 disables the guard). Dry runs are never blocked |

### The language rule

The three switches above ask something about the file (was it readable, did the
name parse). The next five ask something about the *content*: is this something
the user can watch. That is why `quarantine_wrong_audio_language` is the only
rule that defaults off. A row is selected when the inventory **positively knows**
its audio languages and none of them is in `preferred_languages` - the same list
`score_bonus_preferred_audio` already rewards, so "the languages I care about" is
stated once.

| Key | Default | Meaning |
|---|---|---|
| `quarantine_wrong_audio_language` | `false` | enable the rule: move rows with no preferred-language audio **and** no preferred-language subtitle track, into `<quarantine_dir>\<TV\|Movies\|Other>\Wrong language\` |
| `language_accept_preferred_subs` | `true` | a subtitle track in a preferred language rescues the file (foreign film stays where it is) |
| `language_flag_unknown_audio` | `false` | also flag rows whose audio streams carry no language tag (`und`, or nothing at all); off because "the muxer wrote no tag" is far more common than "this is a language I do not watch" |
| `language_unknown_subs_are_missing` | `true` | subtitle streams with no language tags count as "no subtitles" - as much as ffprobe can tell. Off: such rows are left alone instead |
| `language_match_alias_tags` | `true` | fold the ISO 639-2/B spellings Matroska carries into the 639-2/T codes ffprobe reports (`fre`→`fra`, `ger`→`deu`, `chi`→`zho`, `dut`→`nld`, ...), and expand two-letter codes written in `preferred_languages` (`en`→`eng`, `fr`→`fra`) |
| `language_exempt_no_dialogue` | `true` | a file with nothing to say is not in the wrong language: exempt silent-era files, files whose audio is tagged `zxx`, and listed titles |
| `language_silent_year_before` | 1931 | a row whose year (or official year) is known and below this is treated as silent; 0 turns the test off |
| `language_no_dialogue_titles` | `[]` | titles with no spoken language - `"The Red Turtle"`, avant-garde film, most music video. Matched case-insensitively against the parsed title, the official title and the file name; `.`/`_`/`-` count as spaces, `*` is a wildcard |

Only the user knows which titles have no dialogue, so that list starts empty:
the automatic signals are the `zxx` tag the muxer writes and the release year.
Both are weak in practice - on the reference library 10 rows carry a `zxx`
audio tag, none of the 1,217 language rows is dated before 1931, and 127 of
them have no year at all, so those 127 can only be exempted by listing them.

Measured on the same 9,478-row library, rule switched on, other switches at
their defaults: **1,217 rows (12.8%, 823 GB)** - anime and foreign film with no
English audio and no English subtitles. The two rescues carry their weight:
1,140 rows were left alone because an English subtitle track exists, 893 because
an English dub track exists. The strict settings move a lot more, which is why
they are switches: `language_accept_preferred_subs: false` gives 2,331 rows
(24.6%, 3.2 TB, right at the share cap), `language_unknown_subs_are_missing:
false` gives 486 (5.1%), `language_flag_unknown_audio: true` gives 1,454 (15.3%).
Only 271 of 9,478 rows carry an `und` audio tag and 2,583 use at least one legacy
alias spelling, so `language_match_alias_tags` matters on a library like this one.

The rule needs no extra probing: the scan already stores `audio_langs` /
`sub_langs`, so a full-library pass is a database query. It also means the
inventory has to be scanned with a working ffprobe - a row with no probe data at
all is judged by the unusable rule, never by this one.

Rules that cannot be switched:

* Only `SCANNED`, `PARSED`, `NEEDS_REVIEW`, `PLANNED` and `FAILED` rows are
  candidates; already moved / quarantined / resolved rows are left alone.
* Anything under `quarantine_dir`, `tv_destination_root`,
  `movie_destination_root` or `tmp_work_dir` is skipped, so the job never
  re-processes its own output.
* A probe failure that looks like a *tool* problem (`ffprobe not found on
  PATH`, a launch or pipe failure) aborts the job rather than moving files
  ffprobe never really looked at. A probe that runs out of time, or whose
  output never arrives, says nothing about the file either: that file is named
  in the log and left where it is, and the run continues.
* Ambiguous moves get the quarantine reason `Unresolved`; unusable ones keep
  the reason the scan recorded (`File Corrupt`, `ffprobe error`, `Not a
  recognized file format`), which is also the sub-folder name under
  `<quarantine_dir>\<TV|Movies|Other>\`. Language-rule moves get `Wrong
  language`, so if `quarantine_reasons` has been trimmed by hand, add that entry
  or those files land under `Unresolved` instead (`moveToQuarantine` refuses any
  reason that is not in the list).
* A row that fails the name rules *and* the probe rules counts once, as
  unusable. A row that fails the name rules *and* the language rules counts
  once, as the name problem: that is the one that blocks filing it.

Measured on the 9,478-row library, defaults on: 90 candidates - 6 unusable
(14.6 GB, all 6 still failing ffprobe when re-probed) and 84 ambiguous
(17 unparseable names + 67 low-confidence parses, 154.9 GB). That is 0.95% of
the inventory, so the 25% cap does not bite. `quarantine_unrecognized` makes
no difference on this library - it holds no `Not a recognized file format`
rows at all - which is exactly why that switch defaults off: it is there for
libraries that do contain `.vob`/`.rmvb`/`.m2ts` containers.

## 11. LLM fallback

| Key | Default | Meaning |
|---|---|---|
| `use_llm_fallback` | `true` | enable stage-2 parsing |
| `llm_base_url` | `https://openrouter.ai/api/v1` | OpenAI-compatible endpoint |
| `llm_model` | `nvidia/nemotron-3-ultra-550b-a55b:free` | model id |
| `llm_timeout` | 300 s | request timeout |
| (secret) `OPENROUTER_API_KEY` | - | bearer token |

## 12. Advanced: the Plex library, and which copy of a title is better

`plex_drives` says which folders are already curated. Nothing else in the
program asks whether a file came from Plex: the scan writes
`media_files.source_kind` and every later job filters on that column. The
switches below decide what the scan records and what the `plex` comparison job
counts as better.

| Key | Default | Meaning |
|---|---|---|
| `plex_mark_curated` | `true` | write `source_kind='plex'` for rows found under `plex_drives`. Off: they are scanned as ordinary files |
| `plex_hash_files` | `true` | compute the quick hash (head + tail of the file) for Plex rows too, so byte-identical copies on both sides are recognized. Off saves that read on a large library, and the comparison then says "same size, unverified" instead of "identical" |
| `plex_backfill_probe` | `true` | one-time: re-probe rows written before codec profile and per-track languages were recorded, so the comparison has something to score. Rows already carrying a profile are left alone |
| `plex_allow_jobs` | `false` | let the duplicates/tv/movies/quarantine jobs select Plex rows. Off by default because those jobs move files, and the curated library is where finished files live |
| `plex_compare_probe` | `true` | during a comparison, ffprobe a side whose row has no codec/track detail instead of scoring it as unknown |

The comparison itself pairs each uncurated row with its Plex copy (same title
and season/episode, or title and year - the same keying the duplicates job
uses) and answers one question: which copy would this library rather keep.
Every rule is a switch, because a rule that reads wrong on one library can be
turned off without a rebuild.

| Key | Default | Meaning |
|---|---|---|
| `plex_rule_codec` | `true` | prefer the encode this library standardizes on: H.264 High profile at level 4.1. Not a trade-off: an H.264 High@4.1 copy beats a copy in another codec outright, whatever else that copy has |
| `plex_rule_height` | `true` | prefer the target height (`plex_movie_height` / `plex_tv_height`): exact target > above target > a little below > well below |
| `plex_rule_audio` | `true` | prefer a track in `preferred_languages`, and prefer the track a player picks by default to be one |
| `plex_rule_subs` | `true` | prefer subtitle tracks in a preferred language. No subtitle track at all costs nothing when the audio is already a language you watch (most store-bought m4v is in that shape), and costs 20 when it is not |
| `plex_rule_anime` | `true` | ask TMDB whether a title is animation, and remember the answer in `tmdb_genre_cache` |
| `plex_movie_height` | 1080 | the height a movie should be |
| `plex_tv_height` | 720 | the height a TV episode should be |

For animation there are two more specific preferences, applied only when the
file itself says it is anime - Japanese/Chinese/Korean audio, a CJK title, or an
Anime folder - and not when TMDB merely reports the genre:

- a second English subtitle track for on-screen text (signs, songs, notices) is
  preferred, and its absence is a loss;
- with the original-language audio, the preferred-language **dialogue** track
  should be the one that turns itself on;
- with an English dub, the **signs/songs** track should be the default instead.

"Default" follows what a player does: `disposition.default` when the muxer wrote
one, otherwise the first track of that kind - which is how Plex itself picks.

The comparison never moves anything and never plans a move: it writes a CSV/JSON
report, one row per title, with both copies' encode, audio, subtitles, score and
the reason for the verdict. Colour differences are not scored at all: whether a
conversion threw away HDR or introduced banding is a judgement only a viewer can
make, so the report says "check by eye" and leaves the choice there.

## 13. Advanced: inventory rows for a source that is gone

| key | default | meaning |
|---|---|---|
| `prune_missing_source_rows` | `false` | let **Remove Rows for Missing Sources** (Inventory tab) delete inventory rows whose root the config no longer names |

A row remembers the root it was crawled from. Retire a share from
`source_drives` and its rows stay behind: they are still counted as the library
and still offered to Quarantine, while no crawl reaches them again (measured: one
retired share left 5,678 rows, 342 of them quarantine candidates). The switch lets
the app forget those rows; see [core-algorithms.md](core-algorithms.md) section 9
for which rows count and what protects them.

It defaults off because the job deletes the app's memory of files it was never
told about, and a mistyped source list would otherwise empty the library. The
Inventory tab's button therefore names the rows and writes the list (CSV + JSON)
until dry run is switched off, only rows are ever deleted - never files - and
every deletion is recorded in `actions_log` with the root that made it stale.
Re-adding the source and scanning rebuilds the rows.

## 14. Advanced: split-file encodes (one file, two or three episodes)

A release like `SuperKitties.S01E29E30.Cat.Tree.Caper.-.Showstopper.1080p.DSNP.WEB-DL.DDP5.1.H.264-LAZY.mkv`
is one Matroska file with two episodes concatenated: a show intro at the front,
maybe an interstitial bumper between the episodes, credit bumpers at the end. The
TV job cannot file such a file - it parses as the *first* episode, so the second
episode is invisible and the file gets renamed as though it were one episode. The
Split Files job recognizes those files, works out in seconds which part of the
file each episode occupies, and stages one output file per episode. **Encode
Episodes** then runs HandBrakeCLI over that plan and writes those files; both jobs
are switchable here, and both are dry runs until *Dry run* is off.

The three sources of truth, in the order they are used - the file name (season,
episode numbers, release titles), then TheTVDB (the real numbers and names, which
beat the release label: the label is off by one more often than not), then the
file itself (`ffmpeg`'s `blackdetect` filter, over a head, middle and tail window
rather than the whole 45 minutes). Full contracts and the arithmetic are in
[../docs/implementation.md](../docs/implementation.md).

| Key | Default | Meaning |
|---|---|---|
| `split_recognize_multi` | `true` | a file whose own name spells two episodes (`S01E29E30`, `S01E01-E02`) is left to the Split Files tab: the tv job skips it rather than renaming it after its first episode and hiding the second inside a file that now claims to be the first. Off, those files are filed as single episodes, as before 0.17 |
| `split_detect_cuts` | `true` | read the media and find where each episode ends. Off, the bounds come from the TVDB runtime proportions alone and every plan is flagged - faster, and only useful for checking the naming |
| `split_use_tvdb_runtimes` | `true` | use each episode's TVDB length as a **ratio** of the content, to aim the cut search and to sanity-check what it found. Never as an absolute cut time: for kids series TVDB lists the length of the whole block (a "12 minute" entry may cover two segments), so an absolute target built from it is wrong. Off, the proportions are an even split |
| `split_allow_estimated_cuts` | `true` | when no black seam can be found - streaming-service masters (SuperKitties, Paw Patrol, Daniel Tiger, Spidey, PJ Masks) have no frame black enough at any threshold - cut at the runtime proportions and **flag the row for a look**. Off, such a file is reported as unplannable and nothing is staged for it |
| `split_black_seconds` | 0.6 | the shortest black run that counts as a seam (`blackdetect d=`, clamped 0.05..5). Shorter cuts are a single dark shot, not an ending. Settings shows this as a decimal (`0.6`) |
| `split_black_pixel_percent` | 10 | how black a frame has to be to count, as a percentage of its pixels (`blackdetect pix_th`, clamped 1..100) |
| `split_scan_window_seconds` | 240 | how much of the file each of the three scanned windows covers (clamped 30..1800). A file shorter than 900 s is scanned whole instead |
| `split_scan_timeout_seconds` | 2400 | allowance for one window scan (clamped 60..14400). A scan that runs out of time says so in the row's notes and falls back; it does not stop the run |
| `split_max_parts` | 4 | the most episodes one file is ever split into (clamped 2..8). A name claiming more - `S01E01-E12` - is a numbering slip in the release label, not twelve episodes |
| `split_encode_flagged` | `false` | encode a chunk whose cut was **estimated** (the `flag` rows) rather than measured from a black seam. Off, those chunks report `skipped` and wait: an estimate can sit a few seconds inside an episode, and several minutes of encoding is the wrong way to find that out. Settings label: **Encode estimated cuts** |
| `split_encode_timeout_seconds` | 7200 | how long one chunk's encode may run before HandBrakeCLI is killed and the chunk is `failed` (clamped 60..86400). A two-pass 720p half-hour episode is a few minutes; a film's part can be most of an hour. Settings label: **Encode max (s)** |
| `split_encode_passes` | 3 | how many times the batch goes back over the chunks that failed (clamped 1..10). Each extra pass pauses 15 s and checks the output folder answers first, which is what recovers a chunk that died on a share hiccup rather than a bad plan. Settings label: **Retry passes** |

The encode pass also reads ordinary rows of the Encoding dialog, which are not in
the `"advanced"` block because they are set once and then forgotten - and one more row
it does not read yet:

| Key | Default | Meaning |
|---|---|---|
| `split_handbrake_dir` | `""` | the folder holding `HandBrakeCLI.exe`. `""` means find it: `HandBrakeCLI.exe` through `SearchPathW` and a `PATH` walk, then `Program Files\HandBrake`, then `Program Files (x86)\HandBrake`. The CLI build of HandBrake 1.11.2 is installed at `C:\Program Files\HandBrake\HandBrakeCLI.exe` on this machine, so the field is normally empty; it exists for a different build (a portable exe, or the older 1.9.2 kept beside the Python pipeline) and its **...** folder picker sets it. A named folder that cannot be opened, or that holds no `HandBrakeCLI.exe`, is reported as the problem - the job does not go looking for a different encoder - and the Encoding dialog badges that row as soon as such a folder is typed in, in the same words the job will use. When nothing is found the job stops with one message and encodes nothing |
| `split_preset` | `BHP-720p` | the **name** of a preset in your own HandBrake GUI preset list, passed as `--preset-import-gui --preset "<name>"`, so the quality chosen in the GUI is the quality the batch uses and no encoder options are duplicated in this program. A name that is not in that list is HandBrake's error to report, and it lands in that chunk's log |
| `split_movie_preset` | `BHP-1080p` | the same kind of name, meant for a movie-sized cut. It is edited, stored and read back today; nothing encodes with it yet, so an encode batch uses `split_preset` for every chunk whichever kind it came from |

The looser second pass, used when a file cuts on a soft fade that never reaches
the strict threshold, has its thresholds fixed (`d=1.0`, `pix_th=0.25`, windows of
330 s at the head and 280 s at the tail, a seam at most 130 s from its target):
they are the values the reference pipeline settled on over 800 files, and four
more numbers in a settings dialog would not make them easier to choose.

## 15. Window state

Two keys belong to the window rather than to the library: they say how the grid and
the log were left, not what the program thinks about the files. The window reads
them at startup and rewrites them when the mouse lets go; deleting either one goes
back to the default. `--cli` reads the file and never writes it, so a command-line
run leaves both keys as the window left them.

| Key | Default | Meaning |
|---|---|---|
| `log_height` | 130 | height in pixels of the activity log pane. The divider between the grid and the log drags it. It is clamped between 60 and whatever room the window has left for the grid, so a height saved in a large window is reduced - not applied literally - in a small one |
| `grid_views` | `{}` | one entry per tab, keyed by the tab's name in lower case: `dashboard`, `inventory`, `cleanup`, `duplicates`, `tv`, `movies`, `review`, `apply`, `quarantine`, `plex`, `split files` |
| `grid_views.<tab>.sort_column` | none | the column that tab's grid was left sorted by, stored by **name**. A report with different columns, or a plan not built yet, simply has nothing to sort: the entry is ignored until its column comes back |
| `grid_views.<tab>.sort_ascending` | `true` | `false` is Z-A |
| `grid_views.<tab>.column_widths` | `{}` | column title -> width in pixels, as dragged or as fitted to content, between a 44 px floor and a 2,400 px ceiling. The numbers are stored as given and drawn as stored: a window narrower than they ask for scrolls the grid sideways rather than scaling them down, so a wide `file_path` column stays readable and widening the window simply shows more of the same widths. A resize never rewrites these numbers |

Values that are not numbers, or an entry that is not an object, are ignored rather
than fatal: the window's own defaults are a safer answer to a hand-edit than
anything the file could insist on. What the sort does *not* move is not stored
either: the Dashboard's **TOTAL** row is always the last row of its table, in
whichever order the rows above it are sorted.
