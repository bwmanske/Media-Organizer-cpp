r"""
scan_inventory.py - Catalog media files into the SQLite inventory
=============================================================================
Walks every root in config.SOURCE_DRIVES and, for each media file:
  1. Inspects it with ffprobe (resolution, bitrate, duration, languages).
  2. Parses its filename (guessit -> local LLM fallback -> review queue).
  3. Classifies it as TV / MOVIE / UNKNOWN.
  4. Scores its quality for duplicate ranking.
  5. Stores everything in the SQLite inventory (resumable: files already
     in the database with unchanged size/mtime are skipped).

Files that fail ffprobe are flagged for quarantine ("ffprobe error" or
"File Corrupt"). Files whose names cannot be resolved are placed in the
review queue for the LLM or the user.

Usage:
    python src\scan_inventory.py            # plan mode (default)
    python src\scan_inventory.py --apply    # same scan; marks quarantine
                                            # candidates (no moves happen
                                            # in this script - it only
                                            # catalogs and flags)
    python src\scan_inventory.py --refresh  # re-inspect ALL files even if
                                            # already in the database
=============================================================================
"""

import json
import os
import sys
from datetime import datetime

import common
import config
from common import logger


def scan_file(conn, llm, root_dir, full_path, force=False):
    """
    Inspects and catalogs one file. Returns the DB row id, or None when the
    file was skipped (already current in the database).
    """
    filename = os.path.basename(full_path)
    ext = os.path.splitext(filename)[1].lower()

    # Unrecognized media-like extensions: catalog as UNKNOWN, flag for
    # quarantine review, but do not run ffprobe on them.
    if ext in config.UNRECOGNIZED_MEDIA_EXTENSIONS:
        row = conn.execute(
            "SELECT id, file_size, file_mtime FROM media_files"
            " WHERE file_path = ?", (full_path,)).fetchone()
        if row and not force:
            return None
        size = os.path.getsize(full_path)
        mtime = os.path.getmtime(full_path)
        if row:
            conn.execute(
                "UPDATE media_files SET file_size = ?, file_mtime = ?,"
                " updated_at = ? WHERE id = ?",
                (size, mtime, datetime.now().isoformat(timespec="seconds"),
                 row["id"]))
            file_id = row["id"]
        else:
            conn.execute(
                "INSERT INTO media_files (drive_root, file_path, file_size,"
                " file_mtime, media_type, status, quarantine_reason,"
                " updated_at) VALUES (?, ?, ?, ?, ?, ?, ?, ?)",
                (root_dir, full_path, size, mtime, common.MEDIA_UNKNOWN,
                 common.STATUS_SCANNED, "Not a recognized file format",
                 datetime.now().isoformat(timespec="seconds")))
            file_id = conn.execute("SELECT last_insert_rowid()").fetchone()[0]
        conn.commit()
        logger.info(f"[SCAN] Unrecognized format: {full_path}")
        return file_id

    # Known video extension: full inspection.
    size = os.path.getsize(full_path)
    mtime = os.path.getmtime(full_path)

    row = conn.execute(
        "SELECT id, file_size, file_mtime, status FROM media_files"
        " WHERE file_path = ?", (full_path,)).fetchone()
    if row and not force and row["file_size"] == size \
            and abs((row["file_mtime"] or 0) - mtime) < 1:
        return None  # unchanged since last scan

    meta = common.get_ffprobe_metadata(full_path)
    score = common.calculate_quality_score(meta)

    # Quick hash for duplicate detection (skip tiny/broken files).
    qhash = ""
    if meta["ok"] and size >= config.MIN_VALID_FILE_SIZE:
        try:
            qhash = common.quick_hash(full_path)
        except OSError as e:
            logger.warning(f"[SCAN] Could not hash {full_path}: {e}")

    parsed = common.parse_filename(conn, llm, full_path)

    # Determine status + quarantine flag.
    status = common.STATUS_SCANNED
    quarantine_reason = None
    if not meta["ok"]:
        quarantine_reason = ("ffprobe error" if "ffprobe" in meta["error"]
                             else "File Corrupt")
    elif size < config.MIN_VALID_FILE_SIZE:
        quarantine_reason = "File Corrupt"
    elif parsed["needs_review"]:
        status = common.STATUS_NEEDS_REVIEW
    else:
        status = common.STATUS_PARSED

    now = datetime.now().isoformat(timespec="seconds")
    if row:
        conn.execute(
            "UPDATE media_files SET drive_root = ?, file_size = ?,"
            " file_mtime = ?, media_type = ?, parsed_title = ?, season = ?,"
            " episode = ?, year = ?, video_height = ?, bitrate = ?,"
            " duration = ?, video_codec = ?, audio_langs = ?, sub_langs = ?,"
            " quality_score = ?, quick_hash = ?, parse_source = ?,"
            " parse_confidence = ?, status = ?, quarantine_reason = ?,"
            " updated_at = ? WHERE id = ?",
            (root_dir, size, mtime, parsed["media_type"], parsed["title"],
             parsed["season"], parsed["episode"], parsed["year"],
             meta["height"], meta["bitrate"], meta["duration"],
             meta["video_codec"], ",".join(meta["audio"]),
             ",".join(meta["subs"]), score, qhash, parsed["source"],
             parsed["confidence"], status, quarantine_reason, now,
             row["id"]))
        file_id = row["id"]
    else:
        conn.execute(
            "INSERT INTO media_files (drive_root, file_path, file_size,"
            " file_mtime, media_type, parsed_title, season, episode, year,"
            " video_height, bitrate, duration, video_codec, audio_langs,"
            " sub_langs, quality_score, quick_hash, parse_source,"
            " parse_confidence, status, quarantine_reason, updated_at)"
            " VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?,"
            " ?, ?, ?, ?, ?)",
            (root_dir, full_path, size, mtime, parsed["media_type"],
             parsed["title"], parsed["season"], parsed["episode"],
             parsed["year"], meta["height"], meta["bitrate"],
             meta["duration"], meta["video_codec"],
             ",".join(meta["audio"]), ",".join(meta["subs"]), score, qhash,
             parsed["source"], parsed["confidence"], status,
             quarantine_reason, now))
        file_id = conn.execute("SELECT last_insert_rowid()").fetchone()[0]
    conn.commit()

    # Store review context for queued files.
    if status == common.STATUS_NEEDS_REVIEW:
        common.queue_for_review(
            conn, file_id,
            "Unparseable filename" if parsed["source"] == "NONE"
            else "Low-confidence parse",
            {"ffprobe": {k: meta[k] for k in
                         ("height", "bitrate", "duration", "video_codec",
                          "audio", "subs")}})

    tag = "OK" if status == common.STATUS_PARSED else status
    logger.info(f"[SCAN] {tag}: {full_path} "
                f"(type={parsed['media_type']}, title={parsed['title']!r}, "
                f"S{parsed['season']}E{parsed['episode']}, "
                f"source={parsed['source']})")
    return file_id


def main():
    log_path = common.setup_logger("scan_inventory")
    args, mode = common.parse_args(
        "Catalog media files from SOURCE_DRIVES into the SQLite inventory.")
    refresh = "--refresh" in sys.argv[1:]

    conn = common.init_db()
    common.banner("scan_inventory", mode, log_path)
    common.require_ffprobe()

    llm = common.LLMClient()
    if config.USE_LLM_FALLBACK and not llm.available():
        logger.warning("LLM fallback is enabled but the server is not "
                       "reachable; ambiguous filenames will go straight to "
                       "the review queue.")

    scanned = skipped = 0
    for root_dir in config.SOURCE_DRIVES:
        if not os.path.isdir(root_dir):
            logger.warning(f"[SCAN] Path not found, skipping: {root_dir}")
            continue
        logger.info(f"[SCAN] Crawling {root_dir} ...")
        for dirpath, _, filenames in os.walk(root_dir):
            for fname in filenames:
                ext = os.path.splitext(fname)[1].lower()
                if ext not in config.VIDEO_EXTENSIONS \
                        and ext not in config.UNRECOGNIZED_MEDIA_EXTENSIONS:
                    continue
                full_path = os.path.join(dirpath, fname)
                try:
                    result = scan_file(conn, llm, root_dir, full_path,
                                       force=refresh)
                except Exception as e:  # noqa: BLE001
                    logger.error(f"[SCAN] Error on {full_path}: {e}")
                    continue
                if result is None:
                    skipped += 1
                else:
                    scanned += 1

    # Summary.
    summary = {}
    for row in conn.execute(
            "SELECT media_type, status, COUNT(*) AS n FROM media_files"
            " GROUP BY media_type, status"):
        summary[f"{row['media_type']} / {row['status']}"] = row["n"]
    total = conn.execute("SELECT COUNT(*) FROM media_files").fetchone()[0]

    logger.info("-" * 70)
    logger.info(f"Scan complete: {scanned} processed, {skipped} skipped "
                f"(unchanged), {total} total in inventory.")
    for key in sorted(summary):
        logger.info(f"  {key}: {summary[key]}")
    logger.info(f"Log file: {log_path}")

    print(json.dumps({"scanned": scanned, "skipped": skipped,
                      "total_in_inventory": total, "summary": summary,
                      "log_file": log_path}, indent=2))
    conn.close()


if __name__ == "__main__":
    main()
