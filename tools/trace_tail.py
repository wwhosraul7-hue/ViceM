#!/usr/bin/env python3
"""Filter VI:MP client JSONL trace (docs/TRACE.md). Usage:
  python tools/trace_tail.py mods/vimp.trace.jsonl
  python tools/trace_tail.py run/vimp.trace.jsonl --type sample.vista --to-csv pista.csv
"""
import argparse
import csv
import json
import sys

VISTA_FIELDS = [
    "t_ms", "part", "me_x", "me_y", "copy_x", "copy_y", "want_x", "want_y", "cam_x", "cam_y", "cam_h"
]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("trace")
    ap.add_argument("--cat")
    ap.add_argument("--type")
    ap.add_argument("--level")
    ap.add_argument("--follow", action="store_true", help="tail -f style (Ctrl+C to stop)")
    ap.add_argument("--to-csv", metavar="FILE", help="export sample.vista rows to pista.csv")
    args = ap.parse_args()

    def match(ev):
        if args.cat and ev.get("cat") != args.cat:
            return False
        if args.type and ev.get("type") != args.type:
            return False
        if args.level and ev.get("level") != args.level:
            return False
        return True

    vista_rows = []

    def handle(line):
        line = line.strip()
        if not line:
            return
        try:
            ev = json.loads(line)
        except json.JSONDecodeError:
            return
        if not match(ev):
            return
        if args.to_csv and ev.get("type") == "sample.vista":
            d = ev.get("data") or {}
            vista_rows.append(
                {
                    "t_ms": int(d.get("t_wall_ms", ev.get("t_wall_ms", 0))),
                    "part": int(d.get("part", 0)),
                    "me_x": d.get("me_x", 0),
                    "me_y": d.get("me_y", 0),
                    "copy_x": d.get("copy_x", 0),
                    "copy_y": d.get("copy_y", 0),
                    "want_x": d.get("want_x", 0),
                    "want_y": d.get("want_y", 0),
                    "cam_x": d.get("cam_x", 0),
                    "cam_y": d.get("cam_y", 0),
                    "cam_h": d.get("cam_h", 0),
                }
            )
            return
        print(line)

    if args.follow:
        import time
        with open(args.trace, "r", encoding="utf-8", errors="replace") as f:
            f.seek(0, 2)
            while True:
                line = f.readline()
                if not line:
                    time.sleep(0.25)
                    continue
                handle(line)
    else:
        with open(args.trace, "r", encoding="utf-8", errors="replace") as f:
            for line in f:
                handle(line)

    if args.to_csv:
        with open(args.to_csv, "w", newline="", encoding="utf-8") as f:
            w = csv.DictWriter(f, fieldnames=VISTA_FIELDS)
            w.writeheader()
            for row in vista_rows:
                w.writerow(row)
        print(f"wrote {len(vista_rows)} vista rows to {args.to_csv}", file=sys.stderr)


if __name__ == "__main__":
    main()