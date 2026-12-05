r"""
find_duplicates.py - Detect and resolve duplicate media files
=============================================================================
Finds duplicates among files that are still on disk (status PARSED or
PLANNED) using two passes:

  Pass 1 - identical content: files with the same size AND the same
           quick hash (SHA-256 of first+last 1 MB) are the same file.
  Pass 2 - same episode/movie: TV files grouped by
           (title, season, episode) and movies by (title, year).
           The official name from TheTVDB/TMDB is used when available.

Within each duplicate group the file with the highest quality score
(resolution, bitrate, preferred audio/subtitle languages - see config.py)
is KEPT; the rest are quarantined to <QUARANTINE_DIR>\<Type>\Duplicate\.
Nothing is ever deleted.

Usage:
    python src\find_duplicates.py            # plan mode: writes a report
    python src\find_duplicates.py --apply    # quarantines the losing copies
=============================================================================
"""

import json
import os

import common
import config
from common import logger

SCRIPT = "find_duplicates"


def rank_key(row):
    """Sort key: best quality first, then larger file, then stable path."""
    return (-(row["quality_score"] or 0), -(row["file_size"] or 0),
            row["file_path"])


def build_groups(rows):
    """
    Returns a list of groups. Each group is a dict:
      {kind: 'HASH' | 'TV' | 'MOVIE', key: str, files: [row, ...]}
    only groups with 2+ files are returned.
    """
    groups = []
    seen_paths = set()

    # Pass 1: identical content.
    by_hash = {}
    for r in rows:
        if r["quick_hash"] and r["file_size"]:
            by_hash.setdefault((r["file_size"], r["quick_hash"]), []).append(r)
    for (size, qhash), files in by_hash.items():
        if len(files) < 2:
            continue
        groups.append({"kind": "HASH",
                       "key": f"size={size} hash={qhash[:16]}...",
                       "files": files})
        seen_paths.update(f["file_path"] for f in files)

    # Pass 2: same episode / same movie (skip files already grouped by hash).
    by_name = {}
    for r in rows:
        if r["file_path"] in seen_paths:
            continue
        title = r["official_name"] or r["parsed_title"]
        if not title:
            continue
        if r["media_type"] == common.MEDIA_TV \
                and r["season"] is not None and r["episode"] is not None:
            key = ("TV", title, r["season"], r["episode"])
        elif r["media_type"] == common.MEDIA_MOVIE and r["year"] is not None:
            key = ("MOVIE", title, r["year"])
        else:
            continue
        by_name.setdefault(key, []).append(r)
    for key, files in by_name.items():
        if len(files) < 2:
            continue
        kind = key[0]
        groups.append({"kind": kind,
                       "key": " / ".join(str(k) for k in key[1:]),
                       "files": files})
    return groups


def main():
    log_path = common.setup_logger("find_duplicates")
    args, mode = common.parse_args(
        "Detect duplicates and quarantine the lower-quality copies.")
    conn = common.init_db()
    common.banner(SCRIPT, mode, log_path)

    rows = common.get_files(
        conn, "status IN (?, ?) AND media_type != ?",
        (common.STATUS_PARSED, common.STATUS_PLANNED, common.MEDIA_UNKNOWN))
    # Only files that still exist on disk.
    rows = [r for r in rows if os.path.exists(r["file_path"])]
    logger.info(f"Considering {len(rows)} files on disk.")

    groups = build_groups(rows)
    plan_rows = []
    keep_count = quarantine_count = 0

    for g in groups:
        files = sorted(g["files"], key=rank_key)
        keeper = files[0]
        losers = files[1:]
        keep_count += 1
        quarantine_count += len(losers)
        plan_rows.append({
            "group": g["kind"],
            "key": g["key"],
            "keep": keeper["file_path"],
            "keep_score": keeper["quality_score"],
            "quarantine": " | ".join(f["file_path"] for f in losers),
            "quarantine_count": len(losers),
            "media_type": keeper["media_type"],
        })
        logger.info(f"[PLAN] {g['kind']} group '{g['key']}': keep "
                    f"{keeper['file_path']} (score {keeper['quality_score']}),"
                    f" quarantine {len(losers)}")
        for f in losers:
            logger.info(f"        -> {f['file_path']} "
                        f"(score {f['quality_score']})")

    if plan_rows:
        csv_path, json_path = common.write_plan(
            SCRIPT, "duplicates", plan_rows,
            ["group", "key", "keep", "keep_score", "quarantine",
             "quarantine_count", "media_type"])
        logger.info(f"Plan written: {csv_path}")
        logger.info(f"               {json_path}")
    else:
        logger.info("No duplicates found.")

    if mode == "APPLY":
        applied = failed = 0
        for g in groups:
            files = sorted(g["files"], key=rank_key)
            for loser in files[1:]:
                result = common.move_to_quarantine(
                    conn, SCRIPT, mode, loser["file_path"],
                    loser["media_type"], "Duplicate", file_id=loser["id"])
                if result["ok"]:
                    applied += 1
                else:
                    failed += 1
                    common.update_file(conn, loser["id"],
                                       status=common.STATUS_FAILED)
        logger.info(f"Applied: {applied} quarantined, {failed} failed.")
        common.remove_empty_dirs()
    else:
        logger.info("DRY RUN: no files were moved. Re-run with --apply "
                    "(and DRY_RUN = False in config.py) to quarantine the "
                    "listed copies.")

    print(json.dumps({"duplicate_groups": len(groups),
                      "files_to_keep": keep_count,
                      "files_to_quarantine": quarantine_count,
                      "mode": mode, "log_file": log_path}, indent=2))
    conn.close()


if __name__ == "__main__":
    main()
