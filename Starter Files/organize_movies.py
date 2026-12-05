r"""
organize_movies.py - Organize movies into per-title directories
=============================================================================
For every movie file in the inventory that is still on disk:
  1. Looks the title (+ year when known) up on TMDB to get the official
     title and release year.
  2. Moves the file into:
         <MOVIE_DESTINATION_ROOT>\<Title> (<year>)\<Title> (<year>).<ext>
  3. If a group still contains multiple copies of the same movie, the
     highest-quality copy is kept and the rest are quarantined as
     "Duplicate" (find_duplicates.py normally handles this first).
  4. Movies that cannot be matched on TMDB go to the review queue.

Usage:
    python src\organize_movies.py            # plan mode: writes a report
    python src\organize_movies.py --apply    # performs the moves
=============================================================================
"""

import json
import os
import time

import common
import config
from common import logger

SCRIPT = "organize_movies"


class TMDBClient:
    """Search lookups against the TMDB v3 API."""

    BASE_URL = "https://api.themoviedb.org/3"

    def __init__(self, api_key: str):
        import requests
        self._requests = requests
        if api_key in ("", "YOUR_TMDB_API_KEY_HERE"):
            raise ValueError("TMDB_API_KEY is not set in config.py")
        self.api_key = api_key
        self.cache = {}

    def search_movie(self, title: str, year: int = None) -> dict:
        """
        Searches TMDB for a movie. Returns:
          {tmdb_id, title, year, candidates [top 5 titles]}
        or {} when nothing is found.
        """
        cache_key = (title, year)
        if cache_key in self.cache:
            return self.cache[cache_key]

        params = {"api_key": self.api_key, "query": title,
                  "include_adult": "false"}
        if year:
            params["year"] = year
        time.sleep(0.2)  # stay well under the API rate limit
        resp = self._requests.get(f"{self.BASE_URL}/search/movie",
                                  params=params, timeout=15)
        resp.raise_for_status()
        results = resp.json().get("results", [])
        if not results:
            self.cache[cache_key] = {}
            return {}

        best = common.pick_best_candidate(title, results, year)
        release = (best.get("release_date") or "")[:4]
        info = {
            "tmdb_id": best.get("id"),
            "title": best.get("title", title),
            "year": int(release) if release.isdigit() else year,
            "candidates": [r.get("title") for r in results[:5]],
        }
        self.cache[cache_key] = info
        return info


def main():
    log_path = common.setup_logger("organize_movies")
    args, mode = common.parse_args(
        "Organize movies into '<Title> (Year)' directories.")
    conn = common.init_db()
    common.banner(SCRIPT, mode, log_path)

    # Files queued only because the API key was missing are retried once a
    # key is available.
    rows = common.get_files(
        conn, "media_type = ? AND (status IN (?, ?) OR (status = ? AND"
        " review_reason = ?))",
        (common.MEDIA_MOVIE, common.STATUS_PARSED, common.STATUS_PLANNED,
         common.STATUS_NEEDS_REVIEW, "No TMDB API key"))
    rows = [r for r in rows if os.path.exists(r["file_path"])]
    logger.info(f"Considering {len(rows)} movie files on disk.")
    if not rows:
        logger.info("Nothing to do.")
        conn.close()
        return

    # --- TMDB availability -------------------------------------------------
    if config.TMDB_API_KEY in ("", "YOUR_TMDB_API_KEY_HERE"):
        logger.warning("TMDB_API_KEY is not set in config.py. All movie "
                       "files are being placed in the review queue.")
        for r in rows:
            common.queue_for_review(conn, r["id"], "No TMDB API key",
                                    {"parsed_title": r["parsed_title"]})
        common.generate_review_queue(conn)
        logger.info("Review queue updated. Set the key and re-run.")
        conn.close()
        return

    try:
        tmdb = TMDBClient(config.TMDB_API_KEY)
    except Exception as e:  # noqa: BLE001
        logger.error(f"TMDB setup failed: {e}")
        conn.close()
        return

    # --- Resolve every unique (title, year) --------------------------------
    movie_by_key = {}
    for r in rows:
        title = r["official_name"] or r["parsed_title"]
        year = r["official_year"] or r["year"]
        key = (title, year)
        if not title or key in movie_by_key:
            continue
        try:
            info = tmdb.search_movie(title, year)
        except Exception as e:  # noqa: BLE001
            logger.warning(f"TMDB search failed for {title!r}: {e}")
            info = {}
        if not info:
            logger.warning(f"[TMDB] No match for {title!r} (year={year})")
            for row in rows:
                if ((row["official_name"] or row["parsed_title"]) == title
                        and (row["official_year"] or row["year"]) == year):
                    common.queue_for_review(
                        conn, row["id"], "No metadata match",
                        {"parsed_title": title, "year": year})
            movie_by_key[key] = None
            continue
        if not common.titles_match_strict(title, info["title"],
                                          year, info["year"]):
            logger.warning(f"[TMDB] Ambiguous match for {title!r}: "
                           f"candidates {info['candidates']}")
            for row in rows:
                if ((row["official_name"] or row["parsed_title"]) == title
                        and (row["official_year"] or row["year"]) == year):
                    common.queue_for_review(
                        conn, row["id"], "Ambiguous metadata match",
                        {"parsed_title": title, "year": year,
                         "candidates": info["candidates"]})
            movie_by_key[key] = None
            continue
        movie_by_key[key] = info
        logger.info(f"[TMDB] {title!r} -> {info['title']} ({info['year']})")

    # --- Group files by (official title, year) ------------------------------
    groups = {}
    group_info = {}
    for r in rows:
        title = r["official_name"] or r["parsed_title"]
        year = r["official_year"] or r["year"]
        info = movie_by_key.get((title, year))
        if info is None:
            continue
        key = (info["title"], info["year"])
        groups.setdefault(key, []).append(r)
        group_info[key] = info

    plan_rows = []
    moves = 0
    quarantined = 0
    for (title, year), files in sorted(groups.items()):
        info = group_info[(title, year)]
        dir_name = common.sanitize_windows_name(
            config.MOVIE_DIR_TEMPLATE.format(title=title, year=year))
        target_dir = os.path.join(config.MOVIE_DESTINATION_ROOT, dir_name)

        # Multiple copies of the same movie: keep the best, quarantine rest.
        files = sorted(files, key=lambda f: (
            -(f["quality_score"] or 0), -(f["file_size"] or 0),
            f["file_path"]))
        keeper, extras = files[0], files[1:]

        for extra in extras:
            plan_rows.append({
                "title": title, "year": year, "status": "DUPLICATE",
                "files": (f"{extra['file_path']} -> quarantine "
                          f"(Duplicate)"),
            })
            logger.info(f"[PLAN] Duplicate copy: {extra['file_path']}")
            if mode == "APPLY":
                result = common.move_to_quarantine(
                    conn, SCRIPT, mode, extra["file_path"],
                    common.MEDIA_MOVIE, "Duplicate", file_id=extra["id"])
                if result["ok"]:
                    quarantined += 1
                else:
                    common.update_file(conn, extra["id"],
                                       status=common.STATUS_FAILED)

        ext = os.path.splitext(keeper["file_path"])[1]
        new_name = common.sanitize_windows_name(
            config.MOVIE_FILE_TEMPLATE.format(title=title, year=year,
                                              ext=ext))
        dst = os.path.join(target_dir, new_name)
        already = (os.path.dirname(keeper["file_path"]) == target_dir
                   and os.path.basename(keeper["file_path"]) == new_name)
        plan_rows.append({
            "title": title, "year": year,
            "status": "ALREADY ORGANIZED" if already else "MOVE",
            "files": f"{keeper['file_path']} -> {dst}",
        })
        if not already:
            moves += 1
            if mode == "APPLY":
                result = common.safe_move(
                    conn, SCRIPT, mode, keeper["file_path"], target_dir,
                    new_name, file_id=keeper["id"])
                if result["ok"]:
                    common.update_file(
                        conn, keeper["id"], status=common.STATUS_MOVED,
                        file_path=result["final_path"],
                        target_path=result["final_path"],
                        official_name=title, official_year=year,
                        tmdb_id=info["tmdb_id"])
                else:
                    common.update_file(conn, keeper["id"],
                                       status=common.STATUS_FAILED)
        else:
            common.update_file(
                conn, keeper["id"], status=common.STATUS_MOVED,
                target_path=keeper["file_path"], official_name=title,
                official_year=year, tmdb_id=info["tmdb_id"])

    if plan_rows:
        csv_path, json_path = common.write_plan(
            SCRIPT, "movie_plan", plan_rows,
            ["title", "year", "status", "files"])
        logger.info(f"Plan written: {csv_path}")
        logger.info(f"               {json_path}")

    duplicates = len(plan_rows) - moves
    if mode == "DRY_RUN":
        logger.info(f"DRY RUN: {moves} move(s) and {duplicates} duplicate(s)"
                    " planned, nothing was changed. Re-run with --apply "
                    "(and DRY_RUN = False in config.py).")
    else:
        logger.info(f"Applied: {moves} move(s), {quarantined} duplicate(s) "
                    "quarantined.")
        common.remove_empty_dirs()

    print(json.dumps({"movie_files": len(rows), "groups": len(groups),
                      "moves": moves, "duplicates": duplicates,
                      "mode": mode, "log_file": log_path}, indent=2))
    conn.close()


if __name__ == "__main__":
    main()
