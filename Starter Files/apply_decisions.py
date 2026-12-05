r"""
apply_decisions.py - Apply a decisions file to queued files
=============================================================================
Reads data\decisions.json (written by you or by an LLM after reviewing
data\review_queue.json) and applies each decision to the matching file.

Decision format (see docs\REVIEW_QUEUE.md for the full reference):
    {
      "decisions": [
        {
          "id": 123,                    // inventory id from the queue
          "action": "rename" | "move" | "quarantine" | "delete" | "keep",
          "new_title": "Show Name",     // optional
          "season": 1,                  // optional
          "episode": 2,                 // optional
          "year": 2010,                 // optional
          "media_type": "TV",           // optional: TV | MOVIE | UNKNOWN
          "target_path": "H:\\TV\\...", // for move/rename: full destination
          "quarantine_reason": "Unresolved",  // for quarantine
          "confirm": true,              // REQUIRED for action "delete"
          "note": "free text"
        }
      ]
    }

Semantics:
  keep       - file stays where it is; marked RESOLVED.
  rename     - parsed fields updated in the inventory; file renamed in place
               (or to the basename of target_path when given).
  move       - parsed fields updated; file moved to target_path.
  quarantine - file moved to <QUARANTINE_DIR>\<Type>\<reason>\.
  delete     - file permanently deleted. Requires "confirm": true.

After rename/move the file is marked PARSED so the organizers can pick it
up on their next run.

Usage:
    python src\apply_decisions.py            # plan mode: shows what would
                                             # happen, changes nothing
    python src\apply_decisions.py --apply    # executes the decisions
=============================================================================
"""

import json
import os

import common
import config
from common import logger

SCRIPT = "apply_decisions"

VALID_ACTIONS = {"rename", "move", "quarantine", "delete", "keep"}


def load_decisions():
    if not os.path.exists(config.DECISIONS_FILE):
        logger.error(f"Decisions file not found: {config.DECISIONS_FILE}")
        logger.error("Write your decisions there first (format in "
                     "docs\\REVIEW_QUEUE.md).")
        return None
    with open(config.DECISIONS_FILE, "r", encoding="utf-8") as f:
        data = json.load(f)
    decisions = data.get("decisions", data if isinstance(data, list) else [])
    return decisions


def derive_name(decision, row, ext):
    """Builds a new filename from the decision's parsed fields."""
    title = decision.get("new_title") or row["parsed_title"] or "Unknown"
    season = decision.get("season", row["season"])
    episode = decision.get("episode", row["episode"])
    year = decision.get("year", row["year"])
    media_type = decision.get("media_type") or row["media_type"]

    if media_type == common.MEDIA_TV and season is not None \
            and episode is not None:
        name = f"{title} S{season:02d}E{episode:02d}{ext}"
    elif media_type == common.MEDIA_MOVIE and year:
        name = f"{title} ({year}){ext}"
    else:
        name = f"{title}{ext}"
    return common.sanitize_windows_name(name)


def main():
    log_path = common.setup_logger("apply_decisions")
    args, mode = common.parse_args(
        "Apply a decisions file to files in the review queue.")
    conn = common.init_db()
    common.banner(SCRIPT, mode, log_path)

    decisions = load_decisions()
    if decisions is None:
        conn.close()
        return

    applied = skipped = failed = 0
    for d in decisions:
        file_id = d.get("id")
        action = str(d.get("action", "")).lower()
        note = d.get("note", "")

        if file_id is None or action not in VALID_ACTIONS:
            logger.warning(f"Skipping invalid decision: {d}")
            skipped += 1
            continue

        row = conn.execute("SELECT * FROM media_files WHERE id = ?",
                           (file_id,)).fetchone()
        if row is None:
            logger.warning(f"Decision #{file_id}: no such inventory id.")
            skipped += 1
            continue
        row = dict(row)
        if not os.path.exists(row["file_path"]):
            logger.warning(f"Decision #{file_id}: file no longer exists: "
                           f"{row['file_path']}")
            common.update_file(conn, file_id, status=common.STATUS_RESOLVED)
            skipped += 1
            continue

        logger.info(f"Decision #{file_id} [{action}] {row['file_path']}"
                    + (f" ({note})" if note else ""))

        if action == "keep":
            common.update_file(conn, file_id, status=common.STATUS_RESOLVED,
                               review_reason=None)
            applied += 1
            continue

        if action == "delete":
            if not d.get("confirm"):
                logger.error(f"Decision #{file_id}: delete requires "
                             f'"confirm": true - skipped.')
                failed += 1
                continue
            if mode == "APPLY":
                try:
                    os.remove(common._long_path(row["file_path"]))
                    common.update_file(conn, file_id,
                                       status=common.STATUS_RESOLVED,
                                       review_reason=None)
                    common.log_action(conn, SCRIPT, mode, "DELETE",
                                      row["file_path"], note or "confirmed")
                    applied += 1
                except OSError as e:
                    logger.error(f"Decision #{file_id}: delete failed: {e}")
                    failed += 1
            continue

        if action == "quarantine":
            reason = d.get("quarantine_reason", "Unresolved")
            if reason not in config.QUARANTINE_REASONS:
                logger.error(f"Decision #{file_id}: unknown quarantine "
                             f"reason {reason!r}")
                failed += 1
                continue
            if mode == "APPLY":
                result = common.move_to_quarantine(
                    conn, SCRIPT, mode, row["file_path"],
                    d.get("media_type") or row["media_type"], reason,
                    file_id=file_id)
                applied += result["ok"]
                failed += 0 if result["ok"] else 1
            continue

        # rename / move: update parsed fields, then move the file.
        fields = {}
        if d.get("new_title"):
            fields["parsed_title"] = d["new_title"]
        if d.get("season") is not None:
            fields["season"] = d["season"]
        if d.get("episode") is not None:
            fields["episode"] = d["episode"]
        if d.get("year") is not None:
            fields["year"] = d["year"]
        if d.get("media_type"):
            fields["media_type"] = d["media_type"]
        if fields:
            common.update_file(conn, file_id, **fields)

        ext = os.path.splitext(row["file_path"])[1]
        if d.get("target_path"):
            dst_dir = os.path.dirname(d["target_path"])
            new_name = os.path.basename(d["target_path"])
        else:
            dst_dir = os.path.dirname(row["file_path"])
            new_name = derive_name(d, row, ext)

        if mode == "APPLY":
            result = common.safe_move(conn, SCRIPT, mode, row["file_path"],
                                      dst_dir, new_name, file_id=file_id)
            if result["ok"]:
                common.update_file(
                    conn, file_id, status=common.STATUS_PARSED,
                    review_reason=None, file_path=result["final_path"],
                    target_path=result["final_path"])
                applied += 1
            else:
                common.update_file(conn, file_id, status=common.STATUS_FAILED)
                failed += 1
        else:
            logger.info(f"  would move to: {os.path.join(dst_dir, new_name)}")
            applied += 1

    logger.info(f"Decisions: {applied} applied, {skipped} skipped, "
                f"{failed} failed (mode: {mode}).")
    if mode == "DRY_RUN":
        logger.info("DRY RUN: nothing was changed. Re-run with --apply "
                    "(and DRY_RUN = False in config.py).")
    else:
        common.remove_empty_dirs()

    print(json.dumps({"decisions": len(decisions), "applied": applied,
                      "skipped": skipped, "failed": failed, "mode": mode,
                      "log_file": log_path}, indent=2))
    conn.close()


if __name__ == "__main__":
    main()
