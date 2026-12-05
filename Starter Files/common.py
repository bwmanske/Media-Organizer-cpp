"""
common.py - Shared library for Media-Organizer scripts
=============================================================================
Provides: logging, SQLite inventory, ffprobe inspection, hashing, quality
scoring, the local LLM client, filename parsing, NTFS-safe file moves,
quarantine handling, the review queue, and plan/report writers.

Every script in src/ imports this module plus config.py.
=============================================================================
"""

import csv
import hashlib
import json
import logging
import os
import re
import shutil
import sqlite3
import subprocess
import sys
from datetime import datetime
from pathlib import Path

import config

logger = logging.getLogger("media_organizer")

# ---------------------------------------------------------------------------
# Status lifecycle & media types
# ---------------------------------------------------------------------------
STATUS_SCANNED = "SCANNED"            # seen on disk, ffprobe done
STATUS_PARSED = "PARSED"              # name parsed, type known
STATUS_NEEDS_REVIEW = "NEEDS_REVIEW"  # queued for LLM/user resolution
STATUS_PLANNED = "PLANNED"            # included in an applied plan
STATUS_MOVED = "MOVED"                # moved to its organized location
STATUS_QUARANTINED = "QUARANTINED"    # moved to the quarantine folder
STATUS_RESOLVED = "RESOLVED"          # resolved via decisions file
STATUS_FAILED = "FAILED"              # an operation failed on this file

MEDIA_MOVIE = "MOVIE"
MEDIA_TV = "TV"
MEDIA_UNKNOWN = "UNKNOWN"

QUARANTINE_TYPE_DIRS = {
    MEDIA_MOVIE: "Movies",
    MEDIA_TV: "TV",
    MEDIA_UNKNOWN: "UNKNOWN",
}

# ---------------------------------------------------------------------------
# Logging
# ---------------------------------------------------------------------------

def setup_logger(script_name: str) -> str:
    """
    Configures logging to both the console and a timestamped .log file in
    config.LOG_DIRECTORY. Returns the log file path. Every run - dry run or
    real - produces a log file.
    """
    os.makedirs(config.LOG_DIRECTORY, exist_ok=True)
    # Microseconds included so two runs of the same script within one
    # second never overwrite each other's log.
    timestamp = datetime.now().strftime("%Y-%m-%d_%H-%M-%S-%f")
    log_path = os.path.join(config.LOG_DIRECTORY, f"{script_name}-{timestamp}.log")

    logger.setLevel(logging.INFO)
    fmt = logging.Formatter("%(asctime)s [%(levelname)s] %(message)s",
                            "%Y-%m-%d %H:%M:%S")
    file_handler = logging.FileHandler(log_path, encoding="utf-8")
    file_handler.setFormatter(fmt)
    console_handler = logging.StreamHandler()
    console_handler.setFormatter(fmt)
    logger.addHandler(file_handler)
    logger.addHandler(console_handler)
    return log_path


# ---------------------------------------------------------------------------
# SQLite inventory
# ---------------------------------------------------------------------------

def init_db() -> sqlite3.Connection:
    """Creates/opens the SQLite inventory database and returns a connection."""
    os.makedirs(os.path.dirname(config.DB_PATH), exist_ok=True)
    conn = sqlite3.connect(config.DB_PATH)
    conn.row_factory = sqlite3.Row
    cur = conn.cursor()
    cur.executescript("""
        CREATE TABLE IF NOT EXISTS media_files (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            drive_root TEXT,
            file_path TEXT UNIQUE,
            file_size INTEGER,
            file_mtime REAL,
            media_type TEXT,
            parsed_title TEXT,
            season INTEGER,
            episode INTEGER,
            year INTEGER,
            video_height INTEGER,
            bitrate INTEGER,
            duration REAL,
            video_codec TEXT,
            audio_langs TEXT,
            sub_langs TEXT,
            quality_score REAL,
            quick_hash TEXT,
            parse_source TEXT,
            parse_confidence REAL,
            tvdb_id INTEGER,
            tmdb_id INTEGER,
            official_name TEXT,
            official_year INTEGER,
            episode_name TEXT,
            status TEXT DEFAULT 'SCANNED',
            target_path TEXT,
            quarantine_reason TEXT,
            review_reason TEXT,
            updated_at TEXT
        );
        CREATE TABLE IF NOT EXISTS llm_cache (
            filename TEXT PRIMARY KEY,
            result_json TEXT,
            created_at TEXT
        );
        CREATE TABLE IF NOT EXISTS tvdb_ep_cache (
            episode_id INTEGER PRIMARY KEY,
            eng_name TEXT,
            created_at TEXT
        );
        CREATE TABLE IF NOT EXISTS tvdb_series_eng_cache (
            series_id INTEGER PRIMARY KEY,
            eng_name TEXT,
            eng_aliases TEXT,
            created_at TEXT
        );
        CREATE TABLE IF NOT EXISTS actions_log (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            timestamp TEXT,
            script TEXT,
            mode TEXT,
            action TEXT,
            file_path TEXT,
            detail TEXT,
            success INTEGER
        );
        CREATE INDEX IF NOT EXISTS idx_media_status ON media_files(status);
        CREATE INDEX IF NOT EXISTS idx_media_type ON media_files(media_type);
        CREATE INDEX IF NOT EXISTS idx_media_path ON media_files(file_path);
    """)
    conn.commit()
    return conn


def log_action(conn: sqlite3.Connection, script: str, mode: str, action: str,
               file_path: str, detail: str, success: bool = True):
    """Writes an entry to the actions_log audit table (and the run log)."""
    conn.execute(
        "INSERT INTO actions_log (timestamp, script, mode, action, file_path,"
        " detail, success) VALUES (?, ?, ?, ?, ?, ?, ?)",
        (datetime.now().isoformat(timespec="seconds"), script, mode, action,
         file_path, detail, 1 if success else 0))
    conn.commit()
    level = logging.INFO if success else logging.ERROR
    logger.log(level, f"[{mode}] {action}: {file_path} :: {detail}")


def update_file(conn: sqlite3.Connection, file_id: int, **fields):
    """Updates arbitrary columns on a media_files row."""
    if not fields:
        return
    fields["updated_at"] = datetime.now().isoformat(timespec="seconds")
    sets = ", ".join(f"{k} = ?" for k in fields)
    vals = list(fields.values()) + [file_id]
    conn.execute(f"UPDATE media_files SET {sets} WHERE id = ?", vals)
    conn.commit()


def get_files(conn: sqlite3.Connection, where: str = "1=1",
              params: tuple = ()) -> list:
    """Returns media_files rows matching a WHERE clause as dicts."""
    cur = conn.execute(f"SELECT * FROM media_files WHERE {where} ORDER BY id",
                       params)
    return [dict(r) for r in cur.fetchall()]


# ---------------------------------------------------------------------------
# ffprobe inspection
# ---------------------------------------------------------------------------

def ffprobe_available() -> bool:
    """True if ffprobe is on the PATH."""
    return shutil.which("ffprobe") is not None


def _bad_meta(error: str) -> dict:
    """Failure result with the same keys as a successful probe, so
    callers can always index meta["height"] etc. without a KeyError."""
    return {"ok": False, "height": 0, "bitrate": 0, "duration": 0.0,
            "video_codec": "", "audio": [], "subs": [], "error": error}


def get_ffprobe_metadata(file_path: str) -> dict:
    """
    Runs ffprobe on a file. Returns a dict:
      ok (bool), height, bitrate, duration, video_codec,
      audio (list of langs), subs (list of langs), error (str)
    ok is False when ffprobe fails or the file has no usable video stream.
    """
    cmd = ["ffprobe", "-v", "quiet", "-print_format", "json",
           "-show_format", "-show_streams", file_path]
    try:
        # ffprobe emits UTF-8 (tags may contain CJK/French text); the
        # Windows locale default (cp1252) would crash the reader thread.
        result = subprocess.run(cmd, capture_output=True, text=True,
                                encoding="utf-8", errors="replace",
                                timeout=180)
        data = json.loads(result.stdout)
    except FileNotFoundError:
        return _bad_meta("ffprobe not found on PATH")
    except subprocess.TimeoutExpired:
        return _bad_meta("ffprobe timed out after 180s")
    except Exception as e:  # noqa: BLE001
        return _bad_meta(str(e))

    height = 0
    bitrate = 0
    duration = 0.0
    codec = ""
    audio = set()
    subs = set()

    for stream in data.get("streams", []):
        codec_type = stream.get("codec_type")
        lang = (stream.get("tags") or {}).get("language", "und").lower()
        if codec_type == "video":
            height = max(height, int(stream.get("height") or 0))
            codec = codec or stream.get("codec_name", "")
        elif codec_type == "audio":
            audio.add(lang)
        elif codec_type == "subtitle":
            subs.add(lang)

    fmt = data.get("format", {})
    try:
        bitrate = int(fmt.get("bit_rate") or 0)
    except (TypeError, ValueError):
        bitrate = 0
    try:
        duration = float(fmt.get("duration") or 0)
    except (TypeError, ValueError):
        duration = 0.0

    ok = height > 0 and duration > 0
    error = "" if ok else "no video stream or zero duration (file corrupt?)"
    return {
        "ok": ok,
        "height": height,
        "bitrate": bitrate,
        "duration": duration,
        "video_codec": codec,
        "audio": sorted(audio),
        "subs": sorted(subs),
        "error": error,
    }


# ---------------------------------------------------------------------------
# Hashing & quality scoring
# ---------------------------------------------------------------------------

def quick_hash(file_path: str, head_bytes: int = 1_000_000,
               tail_bytes: int = 1_000_000) -> str:
    """
    SHA-256 over the first and last 1 MB of a file. Fast enough for a
    multi-TB library and a very strong duplicate signal when combined with
    file size.
    """
    h = hashlib.sha256()
    size = os.path.getsize(file_path)
    with open(file_path, "rb") as f:
        h.update(f.read(head_bytes))
        if size > head_bytes + tail_bytes:
            f.seek(-tail_bytes, os.SEEK_END)
            h.update(f.read(tail_bytes))
    return h.hexdigest()


def calculate_quality_score(meta: dict) -> float:
    """Scores a media file using the weights defined in config.py."""
    score = 0.0
    score += meta.get("height", 0) * config.SCORE_WEIGHT_HEIGHT
    score += (meta.get("bitrate", 0) / 1_000_000) * config.SCORE_WEIGHT_BITRATE_MBPS
    if any(lang in config.PREFERRED_LANGUAGES for lang in meta.get("audio", [])):
        score += config.SCORE_BONUS_PREFERRED_AUDIO
    if any(lang in config.PREFERRED_LANGUAGES for lang in meta.get("subs", [])):
        score += config.SCORE_BONUS_PREFERRED_SUBS
    return round(score, 2)


# ---------------------------------------------------------------------------
# Local LLM client (OpenAI-compatible: LM Studio, Ollama, ...)
# ---------------------------------------------------------------------------

def _to_int(value):
    try:
        return int(value)
    except (TypeError, ValueError):
        return None


def _to_float(value, default=0.0):
    try:
        return float(value)
    except (TypeError, ValueError):
        return default


class LLMClient:
    """
    Thin wrapper around an OpenAI-compatible chat endpoint (OpenRouter by
    default; LM Studio / Ollama also work) used to resolve filenames that
    rule-based parsing cannot handle.
    """

    def __init__(self):
        self.enabled = config.USE_LLM_FALLBACK
        self._client = None
        self._checked = False
        self._reachable = False

    def _get_client(self):
        if self._client is None:
            from openai import OpenAI
            # max_retries=0: the OpenAI client retries timeouts twice by
            # default, which would multiply the per-filename timeout. We
            # handle "unreachable" ourselves via available().
            self._client = OpenAI(
                base_url=config.LLM_BASE_URL,
                api_key=config.LLM_API_KEY or "not-needed",
                timeout=config.LLM_TIMEOUT,
                max_retries=0,
                # Optional attribution headers (OpenRouter).
                default_headers={
                    "HTTP-Referer": "https://github.com/bwmanske/Media-Organizer",
                    "X-Title": "Media-Organizer",
                })
        return self._client

    def available(self) -> bool:
        """True if the LLM is enabled, keyed, and the server answers (once)."""
        if not self.enabled:
            return False
        if not config.LLM_API_KEY:
            logger.warning(
                "LLM_API_KEY is not set (OPENROUTER_API_KEY environment "
                "variable or src\\config_local.py). LLM fallback disabled; "
                "ambiguous filenames go straight to the review queue.")
            return False
        if not self._checked:
            try:
                self._get_client().models.list()
                self._reachable = True
            except Exception as e:  # noqa: BLE001
                logger.warning(
                    f"LLM not reachable at {config.LLM_BASE_URL}: {e}")
                self._reachable = False
            self._checked = True
        return self._reachable

    def _chat_json(self, prompt: str) -> dict:
        """Sends a prompt and parses a JSON object out of the reply."""
        try:
            resp = self._get_client().chat.completions.create(
                model=config.LLM_MODEL,
                messages=[{"role": "user", "content": prompt}],
                temperature=0.1,
            )
            raw = (resp.choices[0].message.content or "").strip()
            raw = re.sub(r"^```(?:json)?\s*|\s*```$", "", raw,
                         flags=re.MULTILINE).strip()
            result = json.loads(raw)
            return result if isinstance(result, dict) else {}
        except Exception as e:  # noqa: BLE001
            logger.warning(f"LLM call failed: {e}")
            return {}

    def parse_filename(self, filename: str) -> dict:
        """
        Asks the LLM to classify a filename and extract its details.
        Returns {media_type, title, season, episode, year, confidence}
        or {} when the LLM could not produce a usable answer.
        """
        prompt = (
            f"Analyze this media filename: '{filename}'\n"
            "Decide whether it is a TV episode, a movie, or unknown, and "
            "extract the details.\n"
            "Respond ONLY with valid JSON using exactly these keys:\n"
            '  "media_type": "TV" | "MOVIE" | "UNKNOWN",\n'
            '  "title": string (best-guess show or movie title),\n'
            '  "season": integer or null,\n'
            '  "episode": integer or null,\n'
            '  "year": integer or null (release year, movies preferred),\n'
            '  "confidence": number 0.0-1.0 (confidence in the title).'
        )
        res = self._chat_json(prompt)
        if not res or not res.get("title"):
            return {}
        media_type = str(res.get("media_type", "UNKNOWN")).upper()
        if media_type not in (MEDIA_TV, MEDIA_MOVIE, MEDIA_UNKNOWN):
            media_type = MEDIA_UNKNOWN
        return {
            "media_type": media_type,
            "title": str(res.get("title")),
            "season": _to_int(res.get("season")),
            "episode": _to_int(res.get("episode")),
            "year": _to_int(res.get("year")),
            "confidence": _to_float(res.get("confidence"), 0.5),
        }


def llm_cache_get(conn: sqlite3.Connection, filename: str):
    """Returns the cached LLM result for a filename, or None."""
    row = conn.execute("SELECT result_json FROM llm_cache WHERE filename = ?",
                       (filename,)).fetchone()
    if row is None:
        return None
    try:
        return json.loads(row["result_json"])
    except (TypeError, json.JSONDecodeError):
        return None


def llm_cache_put(conn: sqlite3.Connection, filename: str, result: dict):
    """Stores an LLM result (or {} for a failed parse) in the cache."""
    conn.execute(
        "INSERT OR REPLACE INTO llm_cache (filename, result_json, created_at)"
        " VALUES (?, ?, ?)",
        (filename, json.dumps(result),
         datetime.now().isoformat(timespec="seconds")))
    conn.commit()


# ---------------------------------------------------------------------------
# Filename parsing (guessit -> LLM -> review queue)
# ---------------------------------------------------------------------------

def year_from_dirs(file_path: str):
    """
    Extracts a (YYYY) year from the directory components of a path, scanning
    outermost -> innermost and returning the first plausible match. Used to
    give TV files a year for metadata disambiguation when the filename
    carries none (the show directory is conventionally '<Show> (YYYY)').
    Returns None when no directory component has a (YYYY) year.
    """
    dirs = os.path.dirname(file_path)
    for part in (p for p in dirs.split(os.sep) if p):
        m = re.search(r"\((\d{4})\)", part)
        if m:
            y = int(m.group(1))
            if 1900 <= y <= 2100:
                return y
    return None


def parse_filename(conn: sqlite3.Connection, llm: LLMClient,
                   file_path: str) -> dict:
    """
    Parses a media filename in three stages:
      1. guessit (rule-based, fast)
      2. local LLM fallback (cached per filename)
      3. if still unresolved, the caller queues the file for review
    Returns a dict:
      media_type, title, season, episode, year, source, confidence,
      needs_review (bool)
    """
    filename = os.path.basename(file_path)
    from guessit import guessit

    guess = guessit(filename)
    title = guess.get("title")
    season = guess.get("season")
    episode = guess.get("episode")
    year = guess.get("year")
    if isinstance(season, list):
        season = season[0] if season else None
    if isinstance(episode, list):
        episode = episode[0] if episode else None

    have_tv = season is not None and episode is not None
    have_movie = year is not None and not have_tv

    if title and (have_tv or have_movie):
        if have_tv:
            # TV: keep a year for metadata disambiguation. Prefer a year
            # from the filename; fall back to the show directory's (YYYY).
            tv_year = year if year is not None else year_from_dirs(file_path)
        else:
            tv_year = year
        return {
            "media_type": MEDIA_TV if have_tv else MEDIA_MOVIE,
            "title": title,
            "season": season,
            "episode": episode,
            "year": tv_year,
            "source": "RULE",
            "confidence": 1.0,
            "needs_review": False,
        }

    # Stage 2: LLM fallback for ambiguous names.
    if llm is not None and llm.available():
        cached = llm_cache_get(conn, filename)
        if cached is not None:
            res, source = cached, "LLM-CACHE"
        else:
            logger.info(f"[LLM] Parsing ambiguous file: {filename}")
            res = llm.parse_filename(filename)
            llm_cache_put(conn, filename, res)
            source = "LLM"
        if res and res.get("title"):
            media_type = res["media_type"]
            confidence = res.get("confidence", 0.5)
            needs_review = (media_type == MEDIA_UNKNOWN
                            or confidence < 0.5
                            or (media_type == MEDIA_TV
                                and (res.get("season") is None
                                     or res.get("episode") is None))
                            or (media_type == MEDIA_MOVIE
                                and res.get("year") is None))
            return {
                "media_type": media_type,
                "title": res.get("title"),
                "season": res.get("season"),
                "episode": res.get("episode"),
                "year": res.get("year"),
                "source": source,
                "confidence": confidence,
                "needs_review": needs_review,
            }

    # Stage 3: nothing worked.
    return {
        "media_type": MEDIA_UNKNOWN,
        "title": title,
        "season": season,
        "episode": episode,
        "year": year,
        "source": "NONE",
        "confidence": 0.0,
        "needs_review": True,
    }


# ---------------------------------------------------------------------------
# NTFS / Windows path-length safety
# ---------------------------------------------------------------------------

def _long_path(p: str) -> str:
    """
    Prefixes a Windows path with the \\?\\ extended-length marker so the
    Win32 API can address paths longer than MAX_PATH.
    """
    if os.name == "nt" and len(p) > config.MAX_PATH_LENGTH:
        ap = os.path.abspath(p)
        if not ap.startswith("\\\\?\\"):
            return "\\\\?\\" + ap
    return p


def check_path_lengths(path: str) -> list:
    """
    Returns a list of human-readable violations for a path:
    full path over MAX_PATH_LENGTH, or any name component over
    MAX_NAME_LENGTH. Empty list means the path is safe.
    """
    violations = []
    if len(path) > config.MAX_PATH_LENGTH:
        violations.append(
            f"full path is {len(path)} chars (limit {config.MAX_PATH_LENGTH})")
    for part in Path(path).parts:
        if len(part) > config.MAX_NAME_LENGTH:
            shown = part if len(part) <= 60 else part[:57] + "..."
            violations.append(
                f"name component '{shown}' is {len(part)} chars "
                f"(limit {config.MAX_NAME_LENGTH})")
    return violations


def shorten_name(name: str, max_len: int) -> str:
    """
    Truncates a filename (keeping its extension) so the result is at most
    max_len characters.
    """
    if len(name) <= max_len:
        return name
    stem, ext = os.path.splitext(name)
    ext_budget = len(ext) if config.NAME_SHORTEN_KEEP_EXTENSION else 0
    stem_budget = max_len - ext_budget
    if stem_budget <= 0:
        return name[:max_len]
    return stem[:stem_budget] + ext


def sanitize_windows_name(name: str) -> str:
    """Removes characters illegal in Windows file/folder names."""
    name = re.sub(r'[<>:"/\\|?*]', "", name)
    name = name.strip().rstrip(".")
    return name


def titles_match(query: str, candidate: str) -> bool:
    """Loose check that two titles refer to the same show/movie.

    Used for matching existing on-disk directory names against official
    names, where the two sides may be in different scripts (e.g. an
    English directory name vs a Japanese official name) and a weak
    overlap is still a useful signal.
    """
    def norm(s):
        return re.sub(r"[^a-z0-9]", "", (s or "").lower())
    q, c = norm(query), norm(candidate)
    if not q or not c:
        return False
    if q in c or c in q:
        return True
    q_tokens = set(re.findall(r"[a-z0-9]+", q))
    c_tokens = set(re.findall(r"[a-z0-9]+", c))
    if not q_tokens:
        return False
    return len(q_tokens & c_tokens) / len(q_tokens) >= 0.6


def titles_match_strict(query: str, candidate: str,
                        year: int = None, candidate_year: int = None,
                        exact_only: bool = False) -> bool:
    """Strict check that an API result is the same title as the query.

    Used when accepting a metadata match, where a wrong acceptance
    silently mis-organizes a whole show/movie. Stricter than
    titles_match():
      - exact normalized match, or
      - one contains the other, the shorter is at least 8 characters and a
        substantial part of the longer. The threshold is directional: when
        the QUERY is the shorter string the candidate carries extra content,
        which often marks a different show, so the query must be >= 0.8 of
        the candidate (rejects "Medalist" vs "The Medalists", "Mobile Suit
        Gundam" vs "Mobile Suit Gundam GQuuuuuuX"); when the CANDIDATE is
        shorter the query carries extra content (a season/part), so >= 0.6
        is enough. Both directions reject "Wicked" vs "Wicked City" and
        "Tom & Jerry" vs "Tom & Jerry The Movie", or
      - high token overlap in BOTH directions (rejects "To Love" vs
        "Ready to Love").
    When both years are known they must also agree, which is the only
    signal that separates e.g. "The Office" (2005) from "The Office"
    (2001) or "Samurai Girls" (2024) from "Samurai Girl" (2008).

    exact_only restricts the name test to an exact normalized match (the
    containment/token-overlap fallbacks are skipped). The TV organizer uses
    it for a first matching pass so a parody or spin-off that merely
    contains the query cannot win over an exact match that ranks lower in
    the API results; the year check still applies in both modes.
    """
    def norm(s):
        return re.sub(r"[^a-z0-9]", "", (s or "").lower())
    q, c = norm(query), norm(candidate)
    if not q or not c:
        return False
    name_ok = (q == c)
    if not name_ok and exact_only:
        return False
    if not name_ok:
        if len(q) <= len(c):
            # The query is the shorter (or equal) string, so the candidate
            # carries extra content. This is the dangerous direction: the
            # extra content often marks a *different* show ("Medalist" vs
            # "The Medalists", "Mobile Suit Gundam" vs "Mobile Suit Gundam
            # GQuuuuuuX", "Bodyguard" vs "Bodyguard Girl"). Require the query
            # to be most of the candidate before accepting.
            short, long, threshold = q, c, 0.8
        else:
            # The candidate is the shorter string, so the query carries extra
            # content (a season, a part, a subtitle). Safer to match
            # leniently.
            short, long, threshold = c, q, 0.6
        if len(short) >= 8 and short in long and len(short) / len(long) >= threshold:
            name_ok = True
    if not name_ok:
        q_tokens = set(re.findall(r"[a-z0-9]+", q))
        c_tokens = set(re.findall(r"[a-z0-9]+", c))
        if q_tokens and c_tokens:
            inter = len(q_tokens & c_tokens)
            name_ok = (inter / len(q_tokens) >= 0.8
                       and inter / len(c_tokens) >= 0.8)
    if not name_ok:
        return False
    if year and candidate_year:
        try:
            if int(year) != int(candidate_year):
                return False
        except (TypeError, ValueError):
            pass
    return True


def pick_best_candidate(query: str, results: list, year: int = None):
    """
    Chooses the best API search result for a title query.

    Scans every result (not just the first) and prefers, in order:
      1. an exact normalized name match (ties broken by year),
      2. the first result whose year matches the query year,
      3. the first result.
    Returns the chosen result dict, or None when results is empty.
    """
    if not results:
        return None
    def norm(s):
        return re.sub(r"[^a-z0-9]", "", (s or "").lower())
    def result_year(r):
        # TVDB results carry "year"; TMDB results carry "release_date".
        y = r.get("year")
        if y:
            return str(y)[:4]
        return str(r.get("release_date") or "")[:4]
    q = norm(query)
    exact = [r for r in results if norm(r.get("name") or r.get("title")) == q]
    if exact:
        if year:
            for r in exact:
                if result_year(r) == str(year):
                    return r
        return exact[0]
    if year:
        for r in results:
            if result_year(r) == str(year):
                return r
    return results[0]


def safe_move(conn: sqlite3.Connection, script: str, mode: str,
              src: str, dst_dir: str, new_name: str,
              file_id: int = None) -> dict:
    """
    Moves src into dst_dir under new_name, enforcing NTFS/Win32 path limits.

    Strategy:
      1. Validate the target path. If too long, shorten the filename.
      2. If the SOURCE path is too long to address, stage the file in
         config.TMP_WORK_DIR (short path), rename it there, then move it
         to the final destination.
      3. Every workaround, failure, and 'still too long' result is logged
         (run log + actions_log). Failures return ok=False.

    Returns {ok, final_path, notes (list of str)}.
    """
    notes = []
    os.makedirs(dst_dir, exist_ok=True)
    dst = os.path.join(dst_dir, new_name)

    # 1. Validate / shorten the target.
    violations = check_path_lengths(dst)
    if violations:
        notes.append("target too long: " + "; ".join(violations))
        new_name = shorten_name(new_name, config.MAX_NAME_LENGTH)
        dst = os.path.join(dst_dir, new_name)
        # If the full path is still over the limit (deep destination
        # directory), shorten further until it fits.
        over = len(dst) - config.MAX_PATH_LENGTH
        if over > 0:
            new_name = shorten_name(new_name, len(new_name) - over)
            dst = os.path.join(dst_dir, new_name)
            notes.append(f"shortened further for full-path limit: {new_name}")
        violations = check_path_lengths(dst)
        if violations:
            notes.append("STILL TOO LONG after shortening: "
                         + "; ".join(violations))
            logger.error(f"[{mode}] safe_move FAILED (name still too long): "
                         f"{src} -> {dst}")
            if file_id is not None:
                log_action(conn, script, mode, "MOVE_FAILED", src,
                           "name still too long: " + "; ".join(violations),
                           success=False)
            return {"ok": False, "final_path": None, "notes": notes}
        notes.append(f"shortened name to fit: {new_name}")

    # Avoid clobbering an existing file at the destination.
    if os.path.exists(_long_path(dst)):
        stem, ext = os.path.splitext(new_name)
        i = 1
        while os.path.exists(_long_path(os.path.join(dst_dir,
                                                     f"{stem} ({i}){ext}"))):
            i += 1
        new_name = f"{stem} ({i}){ext}"
        dst = os.path.join(dst_dir, new_name)
        notes.append(f"destination existed, renamed to: {new_name}")

    # 2. Stage through the temp dir when the source path is too long.
    src_too_long = len(src) > config.MAX_PATH_LENGTH
    staged = None
    if src_too_long:
        os.makedirs(config.TMP_WORK_DIR, exist_ok=True)
        staged = os.path.join(config.TMP_WORK_DIR,
                              os.path.basename(src))
        notes.append(f"source path too long ({len(src)} chars), staging via "
                     f"{config.TMP_WORK_DIR}")
        try:
            shutil.move(_long_path(src), staged)
            src = staged
        except Exception as e:  # noqa: BLE001
            notes.append(f"staging move FAILED: {e}")
            logger.error(f"[{mode}] safe_move FAILED (staging): {src} :: {e}")
            if file_id is not None:
                log_action(conn, script, mode, "MOVE_FAILED", src,
                           f"staging move failed: {e}", success=False)
            return {"ok": False, "final_path": None, "notes": notes}

    # 3. Final move.
    try:
        shutil.move(_long_path(src), _long_path(dst))
    except Exception as e:  # noqa: BLE001
        notes.append(f"final move FAILED: {e}")
        logger.error(f"[{mode}] safe_move FAILED: {src} -> {dst} :: {e}")
        if file_id is not None:
            log_action(conn, script, mode, "MOVE_FAILED", src,
                       str(e), success=False)
        return {"ok": False, "final_path": None, "notes": notes}

    for note in notes:
        logger.warning(f"[{mode}] safe_move note: {note}")
    if file_id is not None:
        log_action(conn, script, mode, "MOVE", src,
                   f"-> {dst}" + (f" (notes: {'; '.join(notes)})"
                                  if notes else ""), success=True)
    return {"ok": True, "final_path": dst, "notes": notes}


# ---------------------------------------------------------------------------
# Quarantine
# ---------------------------------------------------------------------------

def quarantine_dir_for(media_type: str, reason: str) -> str:
    r"""
    Returns <QUARANTINE_DIR>\<Movies|TV|UNKNOWN>\<Reason>.
    Raises ValueError for a reason not in config.QUARANTINE_REASONS.
    """
    if reason not in config.QUARANTINE_REASONS:
        raise ValueError(f"Unknown quarantine reason: {reason!r}. "
                         f"Allowed: {config.QUARANTINE_REASONS}")
    type_dir = QUARANTINE_TYPE_DIRS.get(media_type, "UNKNOWN")
    return os.path.join(config.QUARANTINE_DIR, type_dir,
                        sanitize_windows_name(reason))


def move_to_quarantine(conn: sqlite3.Connection, script: str, mode: str,
                       src: str, media_type: str, reason: str,
                       file_id: int = None) -> dict:
    """
    Moves a file into the quarantine tree. Returns the same shape as
    safe_move: {ok, final_path, notes}.
    """
    qdir = quarantine_dir_for(media_type, reason)
    result = safe_move(conn, script, mode, src, qdir,
                       os.path.basename(src), file_id=file_id)
    if result["ok"] and file_id is not None:
        # file_path always tracks the file's current location on disk.
        update_file(conn, file_id, status=STATUS_QUARANTINED,
                    quarantine_reason=reason, file_path=result["final_path"],
                    target_path=result["final_path"])
    return result


# ---------------------------------------------------------------------------
# Review queue (the LLM / user hand-off point)
# ---------------------------------------------------------------------------

def queue_for_review(conn: sqlite3.Connection, file_id: int, reason: str,
                     context: dict = None):
    """Marks a file NEEDS_REVIEW and stores the reason + context."""
    update_file(conn, file_id, status=STATUS_NEEDS_REVIEW,
                review_reason=reason,
                target_path=json.dumps(context or {}))


def generate_review_queue(conn: sqlite3.Connection) -> tuple:
    """
    Writes config.REVIEW_QUEUE_JSON and config.REVIEW_QUEUE_MD from all
    NEEDS_REVIEW files. Returns (json_path, md_path, count).
    """
    rows = get_files(conn, "status = ?", (STATUS_NEEDS_REVIEW,))
    entries = []
    for r in rows:
        try:
            context = json.loads(r["target_path"]) if r["target_path"] else {}
        except (TypeError, json.JSONDecodeError):
            context = {}
        entries.append({
            "id": r["id"],
            "file_path": r["file_path"],
            "file_size": r["file_size"],
            "media_type": r["media_type"],
            "parsed": {
                "title": r["parsed_title"],
                "season": r["season"],
                "episode": r["episode"],
                "year": r["year"],
                "source": r["parse_source"],
                "confidence": r["parse_confidence"],
            },
            "reason": r["review_reason"],
            "context": context,
            "suggested_action": ("rename", "move", "quarantine", "delete",
                                 "keep"),
            "added_at": r["updated_at"],
        })

    os.makedirs(os.path.dirname(config.REVIEW_QUEUE_JSON), exist_ok=True)
    with open(config.REVIEW_QUEUE_JSON, "w", encoding="utf-8") as f:
        json.dump({"generated_at": datetime.now().isoformat(timespec="seconds"),
                   "count": len(entries), "entries": entries}, f,
                  indent=2, ensure_ascii=False)

    lines = [
        "# Review Queue",
        "",
        f"Generated: {datetime.now().isoformat(timespec='seconds')}  ",
        f"Files needing resolution: **{len(entries)}**",
        "",
        "Resolve each file by writing a `decisions.json` (see docs/REVIEW_QUEUE.md)",
        "and running `python src\\apply_decisions.py --apply`.",
        "",
    ]
    for e in entries:
        p = e["parsed"]
        lines += [
            f"## #{e['id']} - {os.path.basename(e['file_path'])}",
            "",
            f"- **Path:** `{e['file_path']}`",
            f"- **Size:** {e['file_size']:,} bytes",
            f"- **Type:** {e['media_type']}",
            (f"- **Parsed:** title={p['title']!r} season={p['season']} "
             f"episode={p['episode']} year={p['year']} "
             f"(source: {p['source']}, confidence: {p['confidence']})"),
            f"- **Reason:** {e['reason']}",
        ]
        if e["context"]:
            lines.append(f"- **Context:** {json.dumps(e['context'], ensure_ascii=False)}")
        lines.append("")
    with open(config.REVIEW_QUEUE_MD, "w", encoding="utf-8") as f:
        f.write("\n".join(lines))

    return config.REVIEW_QUEUE_JSON, config.REVIEW_QUEUE_MD, len(entries)


# ---------------------------------------------------------------------------
# Plan / report writers
# ---------------------------------------------------------------------------

def write_plan(script: str, name: str, rows: list, columns: list) -> tuple:
    """
    Writes a timestamped CSV + JSON plan to config.REPORTS_DIR.
    rows: list of dicts; columns: ordered list of keys.
    Returns (csv_path, json_path).
    """
    os.makedirs(config.REPORTS_DIR, exist_ok=True)
    stamp = datetime.now().strftime("%Y-%m-%d_%H-%M-%S")
    base = os.path.join(config.REPORTS_DIR, f"{script}_{name}_{stamp}")
    csv_path, json_path = base + ".csv", base + ".json"

    with open(csv_path, "w", encoding="utf-8", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=columns, extrasaction="ignore")
        writer.writeheader()
        for row in rows:
            writer.writerow(row)
    with open(json_path, "w", encoding="utf-8") as f:
        json.dump({"script": script, "name": name,
                   "generated_at": stamp, "count": len(rows),
                   "rows": rows}, f, indent=2, ensure_ascii=False)
    return csv_path, json_path


def remove_empty_dirs():
    """
    Deletes empty subdirectories under the source drives after files have
    been moved. Never deletes the source roots themselves, the
    destination roots, or the quarantine root. Only active when
    config.REMOVE_EMPTY_SOURCE_DIRS is True.
    """
    if not config.REMOVE_EMPTY_SOURCE_DIRS:
        return
    protected = {os.path.abspath(p) for p in
                 (config.TV_DESTINATION_ROOT,
                  config.MOVIE_DESTINATION_ROOT,
                  config.QUARANTINE_DIR,
                  config.TMP_WORK_DIR)}
    removed = 0
    for root_dir in config.SOURCE_DRIVES:
        root_abs = os.path.abspath(root_dir)
        if not os.path.isdir(root_dir):
            continue
        for dirpath, dirnames, filenames in os.walk(root_dir,
                                                    topdown=False):
            if os.path.abspath(dirpath) == root_abs:
                continue
            if os.path.abspath(dirpath) in protected:
                continue
            if dirnames or filenames:
                continue
            try:
                os.rmdir(dirpath)
                removed += 1
                logger.info(f"[TIDY] Removed empty directory: {dirpath}")
            except OSError as e:
                logger.warning(f"[TIDY] Could not remove {dirpath}: {e}")
    if removed:
        logger.info(f"[TIDY] Removed {removed} empty director(y/ies).")


# ---------------------------------------------------------------------------
# CLI helpers
# ---------------------------------------------------------------------------

def parse_args(description: str):
    """
    Standard argument parsing for all scripts.
      --dry-run : plan only (this is the default behavior)
      --apply   : execute changes (refused while config.DRY_RUN is True)
      --verbose : debug-level console output
    Returns (args, mode) where mode is 'DRY_RUN' or 'APPLY'.
    """
    import argparse
    parser = argparse.ArgumentParser(description=description)
    parser.add_argument("--dry-run", action="store_true",
                        help="plan only, change nothing (default)")
    parser.add_argument("--apply", action="store_true",
                        help="execute the planned changes")
    parser.add_argument("--verbose", action="store_true",
                        help="enable debug output")
    args = parser.parse_args()

    if args.verbose:
        logger.setLevel(logging.DEBUG)

    if args.apply:
        if config.DRY_RUN:
            print("ERROR: config.DRY_RUN is True. The scripts will not "
                  "change any files.")
            print("Review the generated reports, then set DRY_RUN = False "
                  "in src\\config.py and re-run with --apply.")
            sys.exit(3)
        mode = "APPLY"
    else:
        mode = "DRY_RUN"
    return args, mode


def require_ffprobe():
    """Exits with instructions if ffprobe is missing."""
    if not ffprobe_available():
        logger.critical(
            "ffprobe was not found on the PATH. Install FFmpeg "
            "(winget install Gyan.FFmpeg), restart your terminal, and "
            "re-run. See docs\\PREREQUISITES.md.")
        sys.exit(2)


def banner(script: str, mode: str, log_path: str):
    """Prints the standard run banner."""
    logger.info("=" * 70)
    logger.info(f"{script} starting - mode: {mode}")
    logger.info(f"Log file: {log_path}")
    logger.info("=" * 70)
