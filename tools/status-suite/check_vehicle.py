#!/usr/bin/env python3
"""Review bounded D10/D12 native state transitions; never judge rendering."""
import argparse
import json
import math
from pathlib import Path
import sys
from collections import Counter

from coverage_runner import Invalid, load_matrix, load_run
from pack_run import observations

ACTOR = {"D10": "sync-vehhealth", "D12": "sync-tyrewindow"}

def double_sample(rows, predicate, after=-1):
    seqs = {n for n, r in rows.items() if n > after and predicate(r)}
    return next((n+1 for n in sorted(seqs) if n+1 in seqs), None)

def evaluate(case, server, client):
    actor = ACTOR[case]
    if (server[0].get("actor_count") != 1 or client[0].get("actor_count") != 1
            or server[-1].get("reason") != "duration_elapsed" or client[-1].get("reason") != "duration_elapsed"
            or any(r["stage"] in ("invalid_roster", "actor_dropped") for r in server)):
        return False, "Need an uninterrupted one-actor run."
    starts = [r for r in server if r["stage"] == "go_sent"]
    if len(starts) != 1 or starts[0].get("actor") != actor or type(starts[0].get("id")) is not int:
        return False, "The expected scenario did not start exactly once."
    pid = starts[0]["id"]
    known = {r["seq"] for r in server if r["stage"] == "actor_sample" and r.get("actor") == actor
             and r.get("id") == pid and r.get("connected") is True and type(r.get("seq")) is int}
    samples = [r for r in client if r["stage"] == "vehicle_sample" and r.get("status_id") == case
               and r.get("actor") == actor and r.get("id") == pid and r.get("vehicle_probed") is True
               and type(r.get("seq")) is int and r["seq"] in known
               and type(r.get("vehicle")) is int and r["vehicle"] != 0]
    if len({r["vehicle"] for r in samples}) != 1:
        return False, "One stable observer vehicle handle is needed."
    counts = Counter(r["seq"] for r in samples)
    rows = {r["seq"]: r for r in samples if counts[r["seq"]] == 1}
    if case == "D12":
        after = -1
        for tyre, intact in [(False, True), (True, True), (True, False)]:
            after = double_sample(rows, lambda r: r.get("tyre_slot") == r.get("window_slot") == 0
                                  and r.get("tyre_burst") is tyre and r.get("window_intact") is intact, after)
            if after is None:
                return False, "Expected intact → tyre → tyre plus window sequence was not fully observed."
        return True, f"Slot zero tyre and window states read back independently through seq {after}; render not judged."

    def good(r):
        vals = [r.get(key) for key in ("body_health", "engine_health")]
        return all(type(v) in (int, float) and math.isfinite(v) for v in vals)
    # Compare relative changes so the probe does not equate wire bytes with game units.
    for base_seq, b in sorted(rows.items()):
        next_row = rows.get(base_seq+1)
        if not (good(b) and next_row and good(next_row)):
            continue
        body, engine = b["body_health"], b["engine_health"]
        same = lambda r: good(r) and abs(r["body_health"]-body) <= 2 and abs(r["engine_health"]-engine) <= 2
        if not same(next_row):
            continue
        damaged_body = double_sample(rows, lambda r: good(r) and r["body_health"] < body-10
                                     and abs(r["engine_health"]-engine) <= 2, base_seq+1)
        if damaged_body is None:
            continue
        damaged_both = double_sample(rows, lambda r: good(r) and r["body_health"] < body-10
                                     and r["engine_health"] < engine-10, damaged_body)
        if damaged_both is None:
            continue
        restored = double_sample(rows, same, damaged_both)
        if restored is not None:
            return True, f"Stable baseline, independent body/engine changes and recovery observed through seq {restored}."
    return False, "Body and engine changes and recovery were not all confirmed on the same vehicle."

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--matrix", type=Path, required=True)
    p.add_argument("--run", type=Path, required=True)
    p.add_argument("--case", choices=tuple(ACTOR), required=True)
    args = p.parse_args()
    try:
        source, cases = load_matrix(args.matrix)
        parsed = load_run(args.run, source, cases)
        if (args.case, "vehicle_native_readback") in parsed["results"]:
            raise ValueError("readback already exists")
        run = json.loads(args.run.read_text(encoding="utf-8"))
        refs = ("client_log", "server_log", "markers")
        if any(ref not in run["artifacts"] for ref in refs):
            raise ValueError("pack the markers and both logs first")
        data = [observations(args.run.parent / run["artifacts"][side + "_log"]["path"],
                             run["run_id"], side)[0] for side in ("server", "client")]
        passed, notes = evaluate(args.case, *data)
        run["results"].append({"case_id": args.case, "check_id": "vehicle_native_readback",
            "verdict": "pass" if passed else "inconclusive", "reviewer": "check_vehicle.py",
            "notes": notes, "artifacts": list(refs)})
        print(json.dumps(run, indent=2, ensure_ascii=True))
        return 0
    except (Invalid, KeyError, OSError, ValueError) as exc:
        print(f"Cannot review vehicle readback: {exc}", file=sys.stderr)
        return 2

if __name__ == "__main__":
    sys.exit(main())
