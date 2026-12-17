"""Summarize one n_log JSONL file for the A smoke tests (A04, D06).

Prints:
  lines N
  event NAME COUNT DISTINCT_TIDS
  reason EVENT REASON COUNT
Exits 1 if a line is not one JSON object with the common fields, or if
two lines of the file come from different processes.
Usage: python3 a_log_summary.py FILE.log
"""
from collections import defaultdict
import json
import sys

COMMON = ("schema", "ts_utc", "mono_ns", "run_id", "role", "pid", "tid", "level", "event")


def main(path):
    count = defaultdict(int)
    tids = defaultdict(set)
    reasons = defaultdict(int)
    pids = set()
    lines = 0
    with open(path, encoding="utf-8") as f:
        for lines, text in enumerate(f, 1):
            rec = json.loads(text)
            missing = [k for k in COMMON if k not in rec]
            if missing or rec["schema"] != 1:
                sys.exit(f"{path}:{lines}: missing {missing} or bad schema")
            pids.add(rec["pid"])
            count[rec["event"]] += 1
            tids[rec["event"]].add(rec["tid"])
            if "reason" in rec:
                reasons[(rec["event"], rec["reason"])] += 1
    if len(pids) > 1:
        sys.exit(f"{path}: lines from {len(pids)} processes")
    print("lines", lines)
    for name in sorted(count):
        print("event", name, count[name], len(tids[name]))
    for (name, reason), n in sorted(reasons.items()):
        print("reason", name, reason, n)


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    main(sys.argv[1])
