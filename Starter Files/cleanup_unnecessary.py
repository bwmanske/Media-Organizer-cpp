r"""
cleanup_unnecessary.py - Find and quarantine unnecessary files
=============================================================================
Walks every root in config.SOURCE_DRIVES and flags files that are junk:
  - temp / partial / backup extensions   (.tmp, .part, .bak, ...)
  - junk name patterns                   (sample, trailer, preview, ...)
  - OS / application junk files          (Thumbs.db, desktop.ini, ...)
  - media files smaller than MIN_VALID_FILE_SIZE (empty / corrupt stubs)

Flagged files are quarantined to <QUARANTINE_DIR>\<Type>\Unnecessary file\.
Nothing is ever deleted.

Usage:
    python src\cleanup_unnecessary.py            # plan mode: writes a report
    python src\cleanup_unnecessary.py --apply    # quarantines the junk
=============================================================================
"""

import json
import os
import re

import common
import config
from common import logger

SCRIPT = "cleanup_unnecessary"

# Junk-name patterns compiled once with word boundaries. A boundary is any
# character that is NOT a letter or digit, so "." / "_" / "-" / space all
# separate words. This keeps "promo" from firing on "The Promotion" (a real
# episode title) while still catching a standalone "promo" token.
_JUNK_PATTERNS = [
    (p, re.compile(r"(?<![a-z0-9])" + re.escape(p) + r"(?![a-z0-9])"))
    for p in config.JUNK_NAME_PATTERNS
]


def classify_junk(filename: str, size: int):
    """
    Returns a junk reason string, or None when the file looks legitimate.
    """
    lower = filename.lower()
    ext = os.path.splitext(lower)[1]
    stem = os.path.splitext(lower)[0]

    if ext in config.JUNK_EXTENSIONS:
        return f"temp/partial/backup extension ({ext})"
    if lower in config.JUNK_FILENAMES:
        return "OS/application junk file"
    for pattern, rx in _JUNK_PATTERNS:
        if rx.search(stem):
            return f"junk name pattern ({pattern!r})"
    if ext in config.VIDEO_EXTENSIONS | config.UNRECOGNIZED_MEDIA_EXTENSIONS \
            and size < config.MIN_VALID_FILE_SIZE:
        return f"media file smaller than {config.MIN_VALID_FILE_SIZE} bytes"
    return None


def media_type_for(conn, file_path: str, ext: str) -> str:
    """
    Quarantine type directory for a junk file: use the inventory's
    classification when available, otherwise Movies/TV/UNKNOWN by extension.
    """
    row = conn.execute(
        "SELECT media_type FROM media_files WHERE file_path = ?",
        (file_path,)).fetchone()
    if row and row["media_type"] in (common.MEDIA_MOVIE, common.MEDIA_TV):
        return row["media_type"]
    if ext in config.VIDEO_EXTENSIONS | config.UNRECOGNIZED_MEDIA_EXTENSIONS:
        return common.MEDIA_UNKNOWN
    return common.MEDIA_UNKNOWN


def main():
    log_path = common.setup_logger("cleanup_unnecessary")
    args, mode = common.parse_args(
        "Find and quarantine unnecessary (junk) files.")
    conn = common.init_db()
    common.banner(SCRIPT, mode, log_path)

    plan_rows = []
    for root_dir in config.SOURCE_DRIVES:
        if not os.path.isdir(root_dir):
            logger.warning(f"[CLEAN] Path not found, skipping: {root_dir}")
            continue
        logger.info(f"[CLEAN] Scanning {root_dir} ...")
        for dirpath, _, filenames in os.walk(root_dir):
            for fname in filenames:
                full_path = os.path.join(dirpath, fname)
                try:
                    size = os.path.getsize(full_path)
                except OSError as e:
                    logger.warning(f"[CLEAN] Cannot stat {full_path}: {e}")
                    continue
                reason = classify_junk(fname, size)
                if reason is None:
                    continue
                ext = os.path.splitext(fname)[1].lower()
                media_type = media_type_for(conn, full_path, ext)
                # Prefer a quarantine reason the scan already assigned
                # (e.g. "File Corrupt") over the generic junk reason.
                db_row = conn.execute(
                    "SELECT quarantine_reason FROM media_files"
                    " WHERE file_path = ?", (full_path,)).fetchone()
                q_reason = ("Unnecessary file")
                if db_row and db_row["quarantine_reason"] \
                        in config.QUARANTINE_REASONS:
                    q_reason = db_row["quarantine_reason"]
                plan_rows.append({
                    "file_path": full_path,
                    "size": size,
                    "media_type": media_type,
                    "reason": reason,
                    "action": f"quarantine -> {q_reason}",
                    "quarantine_reason": q_reason,
                })
                logger.info(f"[CLEAN] Junk: {full_path} ({reason})")

    if plan_rows:
        csv_path, json_path = common.write_plan(
            SCRIPT, "junk", plan_rows,
            ["file_path", "size", "media_type", "reason", "action",
             "quarantine_reason"])
        logger.info(f"Plan written: {csv_path}")
        logger.info(f"               {json_path}")
    else:
        logger.info("No junk files found.")

    if mode == "APPLY":
        applied = failed = 0
        for row in plan_rows:
            q_reason = row.get("quarantine_reason", "Unnecessary file")
            # Look up the inventory id BEFORE the move (the path changes).
            db_row = conn.execute(
                "SELECT id FROM media_files WHERE file_path = ?",
                (row["file_path"],)).fetchone()
            result = common.move_to_quarantine(
                conn, SCRIPT, mode, row["file_path"], row["media_type"],
                q_reason, file_id=db_row["id"] if db_row else None)
            if result["ok"]:
                applied += 1
            else:
                failed += 1
                if db_row:
                    common.update_file(conn, db_row["id"],
                                       status=common.STATUS_FAILED)
        logger.info(f"Applied: {applied} quarantined, {failed} failed.")
        common.remove_empty_dirs()
    else:
        logger.info(f"DRY RUN: {len(plan_rows)} junk file(s) found, nothing "
                    "was moved. Re-run with --apply (and DRY_RUN = False in "
                    "config.py) to quarantine them.")

    print(json.dumps({"junk_files": len(plan_rows), "mode": mode,
                      "log_file": log_path}, indent=2))
    conn.close()


if __name__ == "__main__":
    main()
