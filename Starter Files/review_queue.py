r"""
review_queue.py - Generate and display the review queue
=============================================================================
The review queue is the hand-off point for files the scripts could not
resolve automatically (unparseable names, low-confidence parses, missing
metadata matches, missing API keys, ...).

  --generate (default)  Rebuilds data\review_queue.json (machine-readable,
                        for LLMs) and data\review_queue.md (human-readable)
                        from the inventory.
  --show                Prints the current queue to the console.

To resolve queued files, write a decisions file (data\decisions.json - see
docs\REVIEW_QUEUE.md for the exact format) and run:
    python src\apply_decisions.py --apply
=============================================================================
"""

import json
import os
import sys

import common
import config
from common import logger

SCRIPT = "review_queue"


def show_queue():
    if not os.path.exists(config.REVIEW_QUEUE_JSON):
        print("No review queue yet. Run: python src\\review_queue.py --generate")
        return
    with open(config.REVIEW_QUEUE_JSON, "r", encoding="utf-8") as f:
        data = json.load(f)
    print(f"Review queue: {data['count']} file(s)  "
          f"(generated {data['generated_at']})")
    print("-" * 78)
    for e in data["entries"]:
        p = e["parsed"]
        print(f"#{e['id']}  [{e['media_type']}]  {e['file_path']}")
        print(f"     parsed: title={p['title']!r} S={p['season']} "
              f"E={p['episode']} year={p['year']} "
              f"(source={p['source']}, conf={p['confidence']})")
        print(f"     reason: {e['reason']}")
        if e["context"]:
            print(f"     context: {json.dumps(e['context'], ensure_ascii=False)}")
        print()


def main():
    log_path = common.setup_logger("review_queue")
    args, mode = common.parse_args(
        "Generate or display the review queue of unresolved files.")
    conn = common.init_db()
    common.banner(SCRIPT, mode, log_path)

    if "--show" in sys.argv[1:]:
        show_queue()
        conn.close()
        return

    json_path, md_path, count = common.generate_review_queue(conn)
    logger.info(f"Review queue generated: {count} file(s)")
    logger.info(f"  JSON: {json_path}")
    logger.info(f"  MD:   {md_path}")
    print(json.dumps({"queued_files": count, "json": json_path,
                      "markdown": md_path, "log_file": log_path}, indent=2))
    conn.close()


if __name__ == "__main__":
    main()
