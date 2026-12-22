#!/usr/bin/env python3
"""Export status metadata from a pinned VI-MP repository checkout (stdlib only)."""
import argparse
from collections import Counter
import json
from pathlib import Path
import re
import subprocess

STATUSES = {"Done", "Untested", "Partial", "Off", "Missing"}
ROW = re.compile(r"^\|\s*([A-Z]+[0-9]+)\s*\|")
SOURCE = "docs/SYNC-STATUS.md"

def export(markdown, revision):
    area = None
    areas = {}
    counts = Counter()
    seen = set()
    cases = []
    for line in markdown.splitlines():
        if line.startswith("## "):
            area = line[3:].strip()
        if not ROW.match(line):
            continue
        values = [part.strip() for part in line.strip().strip("|").split("|")]
        if len(values) != 5 or not area:
            raise ValueError(f"Invalid status table row: {line}")
        case_id, title, status, notes, score = values
        if case_id in seen or status not in STATUSES or not score.isdigit() or not 0 <= int(score) <= 100:
            raise ValueError(f"Invalid, unknown or duplicate status row: {line}")
        seen.add(case_id)
        counts[status.lower()] += 1
        areas[area] = areas.get(area, 0) + 1
        cases.append(dict(id=case_id, area=area, title=title, published_status=status.lower(),
                          published_pct=int(score), notes=notes))
    if not cases:
        raise ValueError("No status rows found")
    return dict(
        source=dict(url="https://vimp.app/status", revision=revision, path=SOURCE,
                    source_url=f"https://github.com/VI-MP/VI-MP/blob/{revision}/{SOURCE}"),
        published_summary=dict(
            total=len(cases), area_count=len(areas), by_area=areas, by_status=dict(counts),
            pct=sum(case["published_pct"] for case in cases)/len(cases),
            pct_default=sum(case["published_pct"] for case in cases
                            if case["published_status"] != "off")/len(cases),
        ),
        cases=cases,
    )

def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--repo", type=Path, required=True)
    ap.add_argument("--ref", required=True)
    args = ap.parse_args()
    git = ["git", "-C", str(args.repo)]
    revision = subprocess.check_output([*git, "rev-parse", "--verify", args.ref + "^{commit}"], text=True).strip()
    data = subprocess.check_output([*git, "show", f"{revision}:{SOURCE}"], encoding="utf-8")
    print(json.dumps(export(data, revision), indent=2, ensure_ascii=False))

if __name__ == "__main__":
    main()
