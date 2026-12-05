r"""
organize_tv.py - Organize TV episodes into complete-season directories
=============================================================================
For every TV file in the inventory that is still on disk:
  1. Looks up the show on TheTVDB v4 (official name, premiere year,
     episode counts per season, English episode names).
  2. Groups files by (official show, season).
  3. When a season is COMPLETE (every episode TheTVDB reports for that
     season is present), the episodes are moved into:
         <TV_DESTINATION_ROOT>\<Show> (<premiere year>) S<NN> E<NN>\
     with each file named:
         <Show> S<NN>E<NN> - <Episode Name>.<ext>
     If the files are already in a directory whose name carries the correct
     show name, the year / season / episode count in that directory name is
     verified; a wrong directory is renamed in place, and all files of the
     same show+season are consolidated into it.
  4. Incomplete seasons are left in place (config.ORGANIZE_PARTIAL_SEASONS
     can change this) and listed in the report with their missing episodes.
  5. Shows that cannot be matched on TheTVDB go to the review queue.

Usage:
    python src\organize_tv.py            # plan mode: writes a report
    python src\organize_tv.py --apply    # performs the moves
=============================================================================
"""

import json
import os
import re
import time
from datetime import datetime

import common
import config
from common import logger

SCRIPT = "organize_tv"

# Matches "<Show> (<year>) S<NN> E<NN>" directory names.
SEASON_DIR_RE = re.compile(
    r"^(?P<show>.+?)\s*\((?P<year>\d{4})\)\s*S(?P<season>\d{1,3})"
    r"\s+E(?P<eps>\d{1,4})$")


class TVDBClient:
    """Handles authentication and metadata lookups on TheTVDB v4."""

    def __init__(self, api_key: str, pin: str = "", conn=None):
        import requests
        self._requests = requests
        # TheTVDB moved the v4 API off the main site; the REST endpoints now
        # live under https://api4.thetvdb.com/v4 (login at /v4/login).
        self.base_url = "https://api4.thetvdb.com/v4"
        self.token = self._login(api_key, pin)
        self.headers = {"Authorization": f"Bearer {self.token}"}
        self.series_cache = {}
        self.eng_ep_cache = {}
        self.eng_series_cache = {}
        self.conn = conn  # optional DB for the persistent name caches

    def _login(self, api_key: str, pin: str) -> str:
        if api_key in ("", "YOUR_THETVDB_V4_API_KEY_HERE"):
            raise ValueError("TVDB_API_KEY is not set in config.py")
        payload = {"apikey": api_key}
        if pin:
            payload["pin"] = pin
        resp = self._requests.post(f"{self.base_url}/login", json=payload,
                                   timeout=15)
        resp.raise_for_status()
        return resp.json()["data"]["token"]

    def _get(self, path: str, params: dict = None) -> dict:
        time.sleep(0.2)  # stay well under the API rate limit
        resp = self._requests.get(f"{self.base_url}{path}",
                                  headers=self.headers, params=params,
                                  timeout=15)
        resp.raise_for_status()
        return resp.json()

    def lookup_series(self, title: str, year: int = None) -> dict:
        """
        Searches TheTVDB for a series and returns the matching series' info:
          {tvdb_id, name, eng_name, eng_aliases, year,
           season_counts {season: n}, episodes_map {(season, episode): ep},
           candidates [top 5 names], matched (bool)}
        or {} when nothing is found.

        Matching is keyed on the series ID, not the name alone: every search
        result is tried (best first) and the first whose OFFICIAL name,
        OFFICIAL ENGLISH name, or an English alias matches the query (with
        the year) is accepted. This consolidates name variants (e.g.
        "Dr. STONE" and "Dr.STONE" both resolve to the same tvdb_id) and lets
        an English filename match a show whose TVDB name is in another
        language. The accepted series' English name is used for the organized
        output. When no candidate matches, the best candidate's identity is
        returned with matched=False so the caller can queue it for review.

        Matching runs in two passes: an exact name match is always preferred
        over a containment/fuzzy one. This matters because a parody or
        spin-off that merely contains the query (e.g. "Mobile Suit
        Gundam-san") can rank above the real series in the API results when
        the real series' official name is in another language; the exact
        pass finds the real series first.
        """
        cache_key = (title, year)
        if cache_key in self.series_cache:
            return self.series_cache[cache_key]

        data = self._get("/search", {"query": title, "type": "series"})
        results = data.get("data", [])
        if not results:
            self.series_cache[cache_key] = {}
            return {}

        candidates = [r.get("name") for r in results[:5]]
        ordered = self._order_candidates(title, results, year)
        # English-name lookups are cached (persistent + in-memory); a small
        # local cache avoids re-fetching between the two passes below.
        eng_local = {}

        def eng_for(tvdb_id):
            if tvdb_id not in eng_local:
                eng_local[tvdb_id] = self.get_series_english(tvdb_id)
            return eng_local[tvdb_id]

        # Two passes: first accept only an EXACT name match (official,
        # English, or alias), then fall back to containment/fuzzy matches.
        # This stops a parody or spin-off that merely contains the query
        # (e.g. "Mobile Suit Gundam-san") from being accepted before the
        # real series, whose official name is in another language and whose
        # exact English name ranks lower in the API results.
        for exact_only in (True, False):
            for cand in ordered:
                tvdb_id = cand.get("tvdb_id")
                official_name = cand.get("name", title)
                cand_year = cand.get("year")
                eng = eng_for(tvdb_id)
                if not self._title_matches_series(title, official_name, eng,
                                                  year, cand_year,
                                                  exact_only=exact_only):
                    continue
                ext = self._get(f"/series/{tvdb_id}/extended",
                                {"meta": "episodes"})
                season_counts = {}
                episodes_map = {}
                for ep in (ext.get("data") or {}).get("episodes", []):
                    s_num = ep.get("seasonNumber")
                    e_num = ep.get("number")
                    if s_num and s_num > 0 and e_num is not None:
                        season_counts[s_num] = season_counts.get(s_num, 0) + 1
                        episodes_map[(s_num, e_num)] = ep
                info = {
                    "tvdb_id": tvdb_id,
                    "name": official_name,
                    "eng_name": eng["eng_name"],
                    "eng_aliases": eng["eng_aliases"],
                    "year": cand_year,
                    "season_counts": season_counts,
                    "episodes_map": episodes_map,
                    "candidates": candidates,
                    "matched": True,
                }
                self.series_cache[cache_key] = info
                return info

        # No candidate matched: return the best candidate's identity (for the
        # review-queue context) but flag it as unmatched.
        best = ordered[0]
        info = {
            "tvdb_id": best.get("tvdb_id"),
            "name": best.get("name", title),
            "eng_name": "",
            "eng_aliases": [],
            "year": best.get("year"),
            "season_counts": {},
            "episodes_map": {},
            "candidates": candidates,
            "matched": False,
        }
        self.series_cache[cache_key] = info
        return info

    def _order_candidates(self, title: str, results: list,
                          year: int = None) -> list:
        """
        Orders search results to try best-first:
          1. exact normalized name matches (ties broken by year),
          2. the first results whose year matches the query year,
          3. the remaining results in the API's order.
        """
        def norm(s):
            return re.sub(r"[^a-z0-9]", "", (s or "").lower())

        def result_year(r):
            y = r.get("year")
            if y:
                return str(y)[:4]
            return str(r.get("release_date") or "")[:4]

        q = norm(title)
        exact = [r for r in results
                 if norm(r.get("name") or r.get("title")) == q]
        if year:
            exact.sort(key=lambda r: 0 if result_year(r) == str(year) else 1)
        remaining = [r for r in results if r not in exact]
        year_match = [r for r in remaining
                      if year and result_year(r) == str(year)]
        rest = [r for r in remaining if r not in year_match]
        return exact + year_match + rest

    def _title_matches_series(self, title: str, official_name: str,
                              eng: dict, year: int = None,
                              cand_year: int = None,
                              exact_only: bool = False) -> bool:
        """
        True when the query title matches the series' official name, its
        official English name, or any English alias (with the year). This is
        what lets an English filename match a show whose TVDB name is in
        another language, and lets name variants resolve to one series.
        exact_only restricts the test to exact normalized matches (used for
        the first matching pass, so a containment match on a parody or
        spin-off cannot win over an exact match that ranks lower).
        """
        names = [official_name]
        if eng.get("eng_name"):
            names.append(eng["eng_name"])
        names.extend(eng.get("eng_aliases") or [])
        for name in names:
            if common.titles_match_strict(title, name, year, cand_year,
                                          exact_only=exact_only):
                return True
        return False

    def get_series_english(self, tvdb_id: int) -> dict:
        """
        Fetches the official English name and English aliases for a series.
        Returns {"eng_name": str, "eng_aliases": [str, ...]}. Results are
        cached in the tvdb_series_eng_cache table so re-runs skip the API
        calls; only definitive results are persisted (a 404 = no English
        translation is cached as empty, transient failures are not).
        """
        if tvdb_id in self.eng_series_cache:
            return self.eng_series_cache[tvdb_id]

        if self.conn is not None and tvdb_id is not None:
            row = self.conn.execute(
                "SELECT eng_name, eng_aliases FROM tvdb_series_eng_cache"
                " WHERE series_id = ?", (tvdb_id,)).fetchone()
            if row is not None:
                try:
                    aliases = json.loads(row["eng_aliases"] or "[]")
                except (TypeError, json.JSONDecodeError):
                    aliases = []
                result = {"eng_name": row["eng_name"] or "",
                          "eng_aliases": aliases}
                self.eng_series_cache[tvdb_id] = result
                return result

        eng_name = ""
        eng_aliases = []
        definitive = True
        try:
            data = self._get(f"/series/{tvdb_id}/translations/eng")
            eng_name = (data.get("data") or {}).get("name") or ""
        except Exception as e:  # noqa: BLE001 - 404 = no eng translation
            status = getattr(getattr(e, "response", None), "status_code", None)
            if status != 404:
                definitive = False
            eng_name = ""
        try:
            ext = self._get(f"/series/{tvdb_id}/extended",
                            {"meta": "translations"})
            for a in (ext.get("data") or {}).get("aliases") or []:
                if a.get("language") == "eng" and a.get("name"):
                    eng_aliases.append(a["name"])
        except Exception as e:  # noqa: BLE001
            status = getattr(getattr(e, "response", None), "status_code", None)
            if status != 404:
                definitive = False

        eng_name = (eng_name or "").strip()
        result = {"eng_name": eng_name, "eng_aliases": eng_aliases}
        self.eng_series_cache[tvdb_id] = result
        if definitive and self.conn is not None and tvdb_id is not None:
            self.conn.execute(
                "INSERT OR REPLACE INTO tvdb_series_eng_cache (series_id,"
                " eng_name, eng_aliases, created_at) VALUES (?, ?, ?, ?)",
                (tvdb_id, eng_name, json.dumps(eng_aliases),
                 datetime.now().isoformat(timespec="seconds")))
            self.conn.commit()
        return result

    def get_english_episode_name(self, episode_id: int,
                                 fallback_data: dict) -> str:
        """
        Fetches the verified English episode name. Returns "" when no valid
        English title exists. Results are cached in the tvdb_ep_cache table
        so re-runs do not repeat the per-episode API calls; only definitive
        results (a name, or a 404 = no English translation) are persisted,
        never transient network failures.
        """
        if episode_id in self.eng_ep_cache:
            return self.eng_ep_cache[episode_id]

        if self.conn is not None and episode_id is not None:
            row = self.conn.execute(
                "SELECT eng_name FROM tvdb_ep_cache WHERE episode_id = ?",
                (episode_id,)).fetchone()
            if row is not None:
                self.eng_ep_cache[episode_id] = row["eng_name"]
                return row["eng_name"]

        eng_name = ""
        definitive = True
        try:
            data = self._get(f"/episodes/{episode_id}/translations/eng")
            eng_name = (data.get("data") or {}).get("name") or ""
        except Exception as e:  # noqa: BLE001 - 404s are expected for some eps
            status = getattr(getattr(e, "response", None), "status_code", None)
            if status != 404:
                definitive = False  # transient failure: retry on next run
            eng_name = ""

        if not eng_name and (fallback_data or {}).get("nameLanguage") == "eng":
            eng_name = (fallback_data or {}).get("name") or ""

        eng_name = (eng_name or "").strip()
        if eng_name.upper() in {"TBA", "TBD", "TO BE ANNOUNCED"}:
            eng_name = ""
        self.eng_ep_cache[episode_id] = eng_name

        if definitive and self.conn is not None and episode_id is not None:
            self.conn.execute(
                "INSERT OR REPLACE INTO tvdb_ep_cache (episode_id, eng_name,"
                " created_at) VALUES (?, ?, ?)",
                (episode_id, eng_name,
                 datetime.now().isoformat(timespec="seconds")))
            self.conn.commit()
        return eng_name


def parse_season_dir_name(dirname: str):
    """
    Parses a '<Show> (<year>) S<NN> E<NN>' directory name.
    Returns {show, year, season, eps} or None.
    """
    m = SEASON_DIR_RE.match(dirname)
    if not m:
        return None
    return {"show": m.group("show"), "year": int(m.group("year")),
            "season": int(m.group("season")), "eps": int(m.group("eps"))}


def season_dir_name(show: str, year: int, season: int, ep_count: int) -> str:
    return common.sanitize_windows_name(
        config.TV_SEASON_DIR_TEMPLATE.format(show=show, year=year,
                                             season=season,
                                             ep_count=ep_count))


def episode_file_name(show: str, season: int, episode: int,
                      episode_name: str, ext: str) -> str:
    name = config.TV_EPISODE_FILE_TEMPLATE.format(
        show=show, season=season, episode=episode,
        episode_name=episode_name or config.UNKNOWN_EPISODE_NAME, ext=ext)
    return common.sanitize_windows_name(name)


def main():
    log_path = common.setup_logger("organize_tv")
    args, mode = common.parse_args(
        "Organize complete TV seasons into '<Show> (Year) Sxx Exx' "
        "directories.")
    conn = common.init_db()
    common.banner(SCRIPT, mode, log_path)

    # Files queued only because the API key was missing are retried once a
    # key is available.
    rows = common.get_files(
        conn, "media_type = ? AND (status IN (?, ?) OR (status = ? AND"
        " review_reason = ?))",
        (common.MEDIA_TV, common.STATUS_PARSED, common.STATUS_PLANNED,
         common.STATUS_NEEDS_REVIEW, "No TVDB API key"))
    rows = [r for r in rows if os.path.exists(r["file_path"])]
    logger.info(f"Considering {len(rows)} TV files on disk.")
    if not rows:
        logger.info("Nothing to do.")
        conn.close()
        return

    # --- TheTVDB availability -------------------------------------------
    if config.TVDB_API_KEY in ("", "YOUR_THETVDB_V4_API_KEY_HERE"):
        logger.warning("TVDB_API_KEY is not set in config.py. All TV files "
                       "are being placed in the review queue.")
        for r in rows:
            common.queue_for_review(conn, r["id"], "No TVDB API key",
                                    {"parsed_title": r["parsed_title"]})
        common.generate_review_queue(conn)
        logger.info("Review queue updated. Set the key and re-run.")
        conn.close()
        return

    try:
        tvdb = TVDBClient(config.TVDB_API_KEY, config.TVDB_PIN, conn)
    except Exception as e:  # noqa: BLE001
        logger.error(f"TheTVDB login failed: {e}")
        conn.close()
        return

    # --- Resolve every unique (title, year) --------------------------------
    series_by_key = {}
    for r in rows:
        title = r["official_name"] or r["parsed_title"]
        year = r["year"]
        key = (title, year)
        if not title or key in series_by_key:
            continue
        try:
            info = tvdb.lookup_series(title, year)
        except Exception as e:  # noqa: BLE001
            logger.warning(f"TheTVDB lookup failed for {title!r}: {e}")
            info = {}
        if not info or not info.get("matched", True):
            if not info:
                logger.warning(f"[TVDB] No match for {title!r} (year={year})")
                reason = "No metadata match"
                ctx = {"parsed_title": title, "year": year}
            else:
                logger.warning(f"[TVDB] Ambiguous match for {title!r}: "
                               f"candidates {info['candidates']}")
                reason = "Ambiguous metadata match"
                ctx = {"parsed_title": title, "year": year,
                       "candidates": info["candidates"]}
            for row in rows:
                if ((row["official_name"] or row["parsed_title"]) == title
                        and row["year"] == year):
                    common.queue_for_review(conn, row["id"], reason, ctx)
            series_by_key[key] = None
            continue
        series_by_key[key] = info
        out_name = info.get("eng_name") or info["name"]
        logger.info(f"[TVDB] {title!r} -> {out_name} ({info['year']}) "
                    f"tvdb_id={info['tvdb_id']}")

    # --- Group files by (tvdb_id, season) ---------------------------------
    # Keying on the series ID (not the name) consolidates name variants:
    # "Dr. STONE" and "Dr.STONE" both resolve to the same tvdb_id and are
    # organized together under one (English) show name.
    groups = {}
    group_info = {}
    for r in rows:
        title = r["official_name"] or r["parsed_title"]
        info = series_by_key.get((title, r["year"]))
        if info is None or r["season"] is None or r["episode"] is None:
            continue
        key = (info["tvdb_id"], r["season"])
        groups.setdefault(key, []).append(r)
        group_info[key] = info

    plan_rows = []
    moves = 0
    for (tvdb_id, season), files in sorted(groups.items()):
        info = group_info[(tvdb_id, season)]
        # English name for the output; fall back to the official name.
        show = info.get("eng_name") or info["name"]
        year = info["year"]
        expected = info["season_counts"].get(season)
        have = sorted({f["episode"] for f in files
                       if f["episode"] is not None})
        missing = ([e for e in range(1, (expected or 0) + 1)
                    if e not in have] if expected else None)
        complete = (expected is not None and missing == [])

        if not complete and not config.ORGANIZE_PARTIAL_SEASONS:
            plan_rows.append({
                "show": show, "year": year, "season": season,
                "status": "INCOMPLETE - left in place",
                "have": len(have), "expected": expected,
                "missing_episodes": ",".join(map(str, missing or [])),
                "files": " | ".join(f["file_path"] for f in files),
            })
            logger.info(f"[PLAN] {show} S{season:02d}: incomplete "
                        f"({len(have)}/{expected}), left in place. "
                        f"Missing: {missing}")
            continue

        # Determine the target season directory.
        # 1) Prefer a directory that already has the exact correct name.
        # 2) Else a directory with the right show name but wrong year /
        #    season / episode count -> rename it in place.
        # 3) Else create it under TV_DESTINATION_ROOT.
        correct_name = season_dir_name(show, year, season, expected or 0)
        target_dir = None
        for f in files:
            parent = os.path.dirname(f["file_path"])
            if os.path.basename(parent) == correct_name:
                target_dir = parent
                logger.info(f"[PLAN] {show} S{season:02d}: existing "
                            f"directory verified correct: {target_dir}")
                break
        if target_dir is None:
            for f in files:
                parent = os.path.dirname(f["file_path"])
                parsed_dir = parse_season_dir_name(os.path.basename(parent))
                if not (parsed_dir
                        and common.titles_match(parsed_dir["show"], show)):
                    continue
                if (parsed_dir["year"] == year
                        and parsed_dir["season"] == season
                        and parsed_dir["eps"] == (expected or 0)):
                    target_dir = parent
                    logger.info(f"[PLAN] {show} S{season:02d}: existing "
                                f"directory verified correct: {target_dir}")
                else:
                    target_dir = os.path.join(os.path.dirname(parent),
                                              correct_name)
                    plan_rows.append({
                        "show": show, "year": year, "season": season,
                        "status": "RENAME DIRECTORY",
                        "have": len(have), "expected": expected,
                        "missing_episodes": "",
                        "files": (f"{os.path.basename(parent)} -> "
                                  f"{correct_name}"),
                    })
                    logger.info(f"[PLAN] {show} S{season:02d}: directory "
                                f"name wrong ({os.path.basename(parent)!r}),"
                                f" will rename to {correct_name!r}")
                break
        if target_dir is None:
            target_dir = os.path.join(config.TV_DESTINATION_ROOT,
                                      correct_name)

        # In apply mode, perform the in-place directory rename first.
        if mode == "APPLY" and not os.path.isdir(target_dir):
            for f in files:
                parent = os.path.dirname(f["file_path"])
                if os.path.basename(parent) == correct_name:
                    break
                parsed_dir = parse_season_dir_name(os.path.basename(parent))
                if not (parsed_dir
                        and common.titles_match(parsed_dir["show"], show)):
                    continue
                try:
                    os.rename(common._long_path(parent),
                              common._long_path(target_dir))
                    logger.info(f"[APPLY] Renamed directory: {parent} -> "
                                f"{target_dir}")
                except OSError as e:
                    logger.error(f"[APPLY] Directory rename failed: "
                                 f"{parent} -> {target_dir} :: {e}")
                break

        # Plan the file moves.
        for f in files:
            ep = f["episode"]
            ep_data = info["episodes_map"].get((season, ep), {})
            ep_name = f["episode_name"] or tvdb.get_english_episode_name(
                ep_data.get("id"), ep_data)
            ext = os.path.splitext(f["file_path"])[1]
            new_name = episode_file_name(show, season, ep, ep_name, ext)
            dst = os.path.join(target_dir, new_name)
            already = (os.path.dirname(f["file_path"]) == target_dir
                       and os.path.basename(f["file_path"]) == new_name)
            plan_rows.append({
                "show": show, "year": year, "season": season,
                "status": "ALREADY ORGANIZED" if already else "MOVE",
                "have": len(have), "expected": expected,
                "missing_episodes": "",
                "files": f"{f['file_path']} -> {dst}",
            })
            if not already:
                moves += 1
                if mode == "APPLY":
                    result = common.safe_move(
                        conn, SCRIPT, mode, f["file_path"], target_dir,
                        new_name, file_id=f["id"])
                    if result["ok"]:
                        common.update_file(
                            conn, f["id"], status=common.STATUS_MOVED,
                            file_path=result["final_path"],
                            target_path=result["final_path"],
                            official_name=show, official_year=year,
                            episode_name=ep_name, tvdb_id=info["tvdb_id"])
                    else:
                        common.update_file(conn, f["id"],
                                           status=common.STATUS_FAILED)
            else:
                common.update_file(
                    conn, f["id"], status=common.STATUS_MOVED,
                    target_path=f["file_path"], official_name=show,
                    official_year=year, episode_name=ep_name,
                    tvdb_id=info["tvdb_id"])

    if plan_rows:
        csv_path, json_path = common.write_plan(
            SCRIPT, "tv_plan", plan_rows,
            ["show", "year", "season", "status", "have", "expected",
             "missing_episodes", "files"])
        logger.info(f"Plan written: {csv_path}")
        logger.info(f"               {json_path}")

    if mode == "DRY_RUN":
        logger.info(f"DRY RUN: {moves} move(s) planned, nothing was moved. "
                    "Re-run with --apply (and DRY_RUN = False in config.py).")
    else:
        logger.info(f"Applied: {moves} move(s) executed.")
        common.remove_empty_dirs()

    print(json.dumps({"tv_files": len(rows), "groups": len(groups),
                      "moves": moves, "mode": mode,
                      "log_file": log_path}, indent=2))
    conn.close()


if __name__ == "__main__":
    main()
