# Configuration

Three layers, all resolved at startup (and on Settings save):

1. `config.json` — next to the executable. Safe to share/commit. All
   keys below unless marked secret-only.
2. `config_local.json` — next to the executable, gitignored. Secrets
   only: `TVDB_API_KEY`, `TVDB_PIN`, `TMDB_API_KEY`,
   `OPENROUTER_API_KEY`.
3. Environment variables with the same names as the secret keys.
   **Environment always wins over config_local.json.**

A reference copy ships as `config.example.json`. Missing files fall
back to the defaults below. All string paths accept and normalize long
paths; trailing separators on roots are trimmed.

## 1. Paths

| Key | Type | Default | Meaning |
|---|---|---|---|
| `source_drives` | string[] | — | roots to crawl (also used by cleanup/duplicates) |
| `tv_destination_root` | string | — | destination for organized TV |
| `movie_destination_root` | string | — | destination for organized movies |
| `quarantine_dir` | string | — | quarantine destination |
| `tmp_work_dir` | string | "" | optional scratch dir for moves (empty = direct move) |

Derived anchors (not configurable): `<root>/data/` holds
`media_inventory.db`, `logs/`, `reports/`, `review_queue.json`,
`review_queue.md`, `decisions.json`.

## 2. Safety flags

| Key | Default | Meaning |
|---|---|---|
| `dry_run` | `true` | plan-only for all destructive jobs |
| `remove_empty_source_dirs` | `true` | prune source dirs emptied by moves |
| `organize_partial_seasons` | `false` | organize a season even when not all episodes are present |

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

## 6. Quarantine vocabulary

`quarantine_reasons` (default): `Duplicate`, `File Corrupt`,
`ffprobe error`, `Not a recognized file format`, `Unnecessary file`,
`Unresolved`, `Name too long`. Jobs only use these values; the list is
configurable for localized deployments.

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
checkbox in the Settings tab.

| Key | Default | Meaning |
|---|---|---|
| `split_titles` | `true` | for `Show - Episode Title` names, the series guess is the part before the first ` - ` (the raw title matched TVDB for 38 of 719 such rows) |
| `folder_series` | `true` | fall back to the parent folder names: `Show (YYYY) S01 E24` yields `Show` |
| `folder_levels` | 2 | how many parent directories are consulted (0 = never, clamped to 0..5) |
| `raw_title_first` | `false` | query the raw file-name title before the derived names |
| `dupes_use_series` | `true` | group TV duplicates by derived series + S/E rather than raw title + S/E (26 TV groups → 265 with this on) |
| `parse_folder_seasons` | `true` | take the season (and year) from a `Show (YYYY) S01 E24` directory, so episode-only names resolve |

Order of series-name guesses: split title, then the nearest plausible folder
(`Unsorted`, `TV`, `HDTV`, ... never count as a series), then the raw title —
up to 4 distinct guesses per (series, year) group, deduplicated. The winning
query and `tvdb_id=` are logged, and all guesses are recorded in the review
context (`series_candidates`) when a group needs review.

## 10. LLM fallback

| Key | Default | Meaning |
|---|---|---|
| `use_llm_fallback` | `true` | enable stage-2 parsing |
| `llm_base_url` | `https://openrouter.ai/api/v1` | OpenAI-compatible endpoint |
| `llm_model` | `nvidia/nemotron-3-ultra-550b-a55b:free` | model id |
| `llm_timeout` | 300 s | request timeout |
| (secret) `OPENROUTER_API_KEY` | — | bearer token |
