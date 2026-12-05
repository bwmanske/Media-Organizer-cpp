# External Integrations

All network I/O is HTTPS/JSON with UTF-8 bodies. Every integration is
optional-safe: missing credentials or unreachable services degrade
(warning + review queue) except where noted.

## ffprobe (required for scan)

- Located on `PATH`; scan fails fast with a clear error if missing.
- `ffprobe -v error -print_format json -show_format -show_streams <file>`
- Used: largest video stream height/codec, format bitrate/duration,
  stream language tags (audio/subtitle).
- Failure classifies the file (`ffprobe error` environmental,
  `File Corrupt` content error).

## TVDB API v4 (required for the tv job)

- Base `https://api4.thetvdb.com/v4`.
- `POST /login` body `{"apiKey": <TVDB_API_KEY>, "pin": <TVDB_PIN>}` →
  JWT in `data`; sent as `Authorization: Bearer`. **Login failure
  fails the tv job** (matches Python behavior).
- `GET /search?query=<title>&type=series` → candidate `tvdb_id`,
  `name`, `year`; candidates ordered exact-title → year-match → rest.
- Two-pass acceptance: exact strict title match first, then
  containment/fuzzy — against official name + English translation name
  + aliases (see core-algorithms §6).
- `GET /series/{id}/extended?meta=episodes` → episode numbers, names,
  season counts (season-completeness check).
- `GET /series/{id}/translations/eng` and
  `GET /series/{id}/extended?meta=translations` → English name +
  aliases; cached persistently (`tvdb_series_eng_cache`). Episode
  names cached in `tvdb_ep_cache`.
- ~200 ms throttle between GETs.

## TMDB API v3 (optional for movies)

- `GET https://api.themoviedb.org/3/search/movie?api_key=<TMDB_API_KEY>
  &query=<title>&year=<year>`
- Selection: normalized exact title (year-preferred), else year match,
  else first result; then the result is *validated* with
  `titlesMatchStrict` — no match → warning + review queue.
- No key → all movie files warn and go to review; job still succeeds.

## LLM (OpenAI-compatible; optional fallback parser)

- Availability: key present AND `GET {llm_base_url}/models` answers
  (probed once per run). Otherwise the fallback is skipped with a
  logged reason.
- `POST {llm_base_url}/chat/completions`: model = `llm_model`, single
  user message asking for strict JSON
  `{media_type, title, season, episode, year, confidence}`,
  `temperature 0.1`; bearer auth (extra routing headers harmless).
- Response content is markdown-fence-stripped, then JSON-parsed;
  failures cache `{}` so the API isn't re-hit for the same filename.
- Results below confidence 0.5 (or type-incomplete) still route to
  review.
