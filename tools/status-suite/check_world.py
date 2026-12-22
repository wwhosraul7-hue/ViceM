#!/usr/bin/env python3
"""Evaluate the narrow W9 clock/weather readback witness from a staged run."""
import argparse
import json
from pathlib import Path
import sys
from collections import Counter

from coverage_runner import Invalid, load_matrix, load_run
from pack_run import observations

PHASES = ("day", "night")

def by_sequence(rows, phase):
    candidates = [r for r in rows if r["stage"] == "world_sample" and r.get("phase") == phase
                  and type(r.get("seq")) is int and r["seq"] >= 0]
    counts = Counter(r["seq"] for r in candidates)
    return {r["seq"]: r for r in candidates if counts[r["seq"]] == 1}

def evaluate(server, client):
    if (server[-1].get("reason") != "duration_elapsed" or client[-1].get("reason") != "duration_elapsed"
            or len([r for r in server if r["stage"] == "world_restore" and r.get("status_id") == "W9"]) != 1):
        return False, "Scheduled end on both sides and the server's restore marker are required."
    targets = [r for r in server if r["stage"] == "world_target" and r.get("status_id") == "W9"]
    if [r.get("phase") for r in targets] != list(PHASES):
        return False, "Need exactly one day and one night target in that order."
    observations_by_phase = []
    for goal in targets:
        phase = goal["phase"]
        hour, minute, weather = (goal.get(k) for k in ("hour", "minute", "expected_weather_hash"))
        if (type(hour) is not int or not 0 <= hour <= 23 or type(minute) is not int or not 0 <= minute <= 59
                or type(weather) is not int or weather & 0xFFFFFFFF == 0):
            return False, f"{phase}: invalid configured clock/weather target."
        ss, cs = by_sequence(server, phase), by_sequence(client, phase)
        agreement = set()
        for seq in ss.keys() & cs.keys():
            r = cs[seq]
            observed_weather = r.get("weather_hash")
            if (r.get("clock_probed") is True and r.get("weather_probed") is True and
                    type(r.get("hour")) is int and r["hour"] == hour and type(r.get("minute")) is int
                    and r["minute"] == minute and type(observed_weather) is int
                    and observed_weather & 0xFFFFFFFF == weather & 0xFFFFFFFF):
                agreement.add(seq)
        pair = next((seq for seq in sorted(agreement) if seq + 1 in agreement), None)
        if pair is None:
            return False, f"{phase}: need two consecutive paired native readbacks at the target."
        observations_by_phase.append(f"{phase} {hour:02}:{minute:02} at seq {pair}–{pair+1}")
    if (targets[0]["hour"], targets[0]["minute"]) == (targets[1]["hour"], targets[1]["minute"]):
        return False, "Day and night clock targets never change."
    if targets[0]["expected_weather_hash"] & 0xFFFFFFFF == targets[1]["expected_weather_hash"] & 0xFFFFFFFF:
        return False, "Day and night weather targets never change."
    return True, "Matching native readback: " + "; ".join(observations_by_phase) + ". Not a render verdict."

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--matrix", type=Path, required=True)
    p.add_argument("--run", type=Path, required=True)
    args = p.parse_args()
    try:
        source, cases = load_matrix(args.matrix)
        parsed = load_run(args.run, source, cases)
        if ("W9", "native_world_readback") in parsed["results"]:
            raise ValueError("world readback already exists")
        run = json.loads(args.run.read_text(encoding="utf-8"))
        refs = ("client_log", "server_log", "markers")
        if any(ref not in run["artifacts"] for ref in refs):
            raise ValueError("pack the markers and both logs first")
        rows = [observations(args.run.parent / run["artifacts"][side + "_log"]["path"],
                             run["run_id"], side)[0] for side in ("server", "client")]
        passed, notes = evaluate(*rows)
        run["results"].append({"case_id": "W9", "check_id": "native_world_readback",
            "verdict": "pass" if passed else "inconclusive", "reviewer": "check_world.py",
            "notes": notes, "artifacts": list(refs)})
        print(json.dumps(run, indent=2, ensure_ascii=True))
        return 0
    except (Invalid, KeyError, OSError, ValueError) as exc:
        print(f"Cannot review world readback: {exc}", file=sys.stderr)
        return 2

if __name__ == "__main__":
    sys.exit(main())
