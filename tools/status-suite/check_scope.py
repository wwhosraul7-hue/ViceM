#!/usr/bin/env python3
"""Review bounded, same-run replica evidence for R5, R6 and R7."""
import argparse
from collections import Counter
import json
import math
from pathlib import Path
import sys

from coverage_runner import Invalid, load_matrix, load_run
from pack_run import observations

PILOT_CASES = ("R5", "R6", "R7")
# Capture comfortably beyond the default 300/350 m boundaries to allow ordinary position error.
NEAR_M, FAR_M = 290.0, 360.0
STABLE_SAMPLES = 3

def index(rows):
    indexed, counts = {}, Counter()
    for r in rows:
        if r["stage"] == "actor_sample" and r.get("actor") == "sync-turn" and type(r.get("seq")) is int:
            seq = r["seq"]
            indexed[seq] = r
            counts[seq] += 1
    return {n: r for n, r in indexed.items() if counts[n] == 1}

def stable(seqs, after=0):
    return next((n for n in sorted(seqs) if n > after and
                 all(n + i in seqs for i in range(STABLE_SAMPLES))), None)

def evaluate(case, server, client):
    if (server[0].get("actor_count") != 1 or client[0].get("actor_count") != 1
            or server[-1].get("reason") != "duration_elapsed" or client[-1].get("reason") != "duration_elapsed"
            or any(r["stage"] == "invalid_roster" for r in server)):
        return False, "Clean scheduled run with exactly one actor not confirmed."
    starts = [r for r in server if r["stage"] == "go_sent"]
    if (len(starts) != 1 or starts[0].get("actor") != "sync-turn"
            or type(starts[0].get("id")) is not int or type(starts[0].get("ms")) is not int):
        return False, "Single sync-turn start and actor ID not observed."
    pid, start = starts[0]["id"], starts[0]["ms"]
    sr, cr = index(server), index(client)
    paired = {n: (sr[n], cr[n]) for n in sr.keys() & cr.keys()
              if type(sr[n].get("ms")) is int and sr[n]["ms"] >= start}
    near, far, gone = set(), set(), set()
    drops = [r for r in server if r["stage"] == "actor_dropped" and r.get("id") == pid
             and type(r.get("ms")) is int]
    for n, (s, c) in paired.items():
        if s.get("connected") is True and s.get("id") == pid and c.get("id") == pid:
            d = s.get("distance_m")
            if type(d) not in (int, float) or not math.isfinite(d) or d < 0:
                continue
            if d <= NEAR_M and c.get("replica_probe") is True and c.get("replica_present") is True:
                near.add(n)
            if d >= FAR_M and c.get("replica_probe") is True and c.get("replica_present") is False:
                far.add(n)
        elif (len(drops) == 1 and s["ms"] > drops[0]["ms"] and s.get("connected") is False
              and c.get("id") == 0 and c.get("probe_id") == pid and c.get("replica_probe") is True
              and c.get("listed") is False and c.get("replica_present") is False):
            gone.add(n)
    first = stable(near)
    if first is None:
        return False, "Did not observe three contiguous near replicas after the actor started."
    if case == "R5":
        if server[0].get("mode") != "arm":
            return False, "R5 must arm the resource before the bot joins."
        joined = [r for r in server if r["stage"] == "actor_present"
                  and r.get("actor") == "sync-turn" and r.get("id") == pid
                  and type(r.get("ms")) is int and 0 <= r["ms"] <= start]
        if not joined:
            return False, "Server did not record the actor joining after arm."
        return True, f"Near actor id {pid} joined; matching replicas at samples {first}–{first + 2}."
    if case == "R6":
        exited = stable(far, after=first + 2)
        returned = None if exited is None else stable(near, after=exited + 2)
        if drops or returned is None:
            return False, "Need stable near → far → returned samples without disconnecting the actor."
        return True, f"Replica near, absent beyond {FAR_M:g} m and visible again (sequences {first}, {exited}, {returned})."
    gone_at = stable(gone, after=first + 2)
    if gone_at is None:
        return False, "Did not independently observe the old actor ID absent after its recorded drop."
    return True, f"Connected replica was present; old actor id {pid} absent at samples {gone_at}–{gone_at + 2}."

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--matrix", type=Path, required=True)
    p.add_argument("--run", type=Path, required=True)
    p.add_argument("--case", choices=PILOT_CASES, required=True)
    args = p.parse_args()
    try:
        source, cases = load_matrix(args.matrix)
        result = load_run(args.run, source, cases)
        cid = args.case
        if (cid, "scope_witness") in result["results"]:
            raise ValueError("scope_witness already exists; preserve earlier judgments")
        run = json.loads(args.run.read_text(encoding="utf-8"))
        refs = ("client_log", "server_log", "markers")
        rows = [observations(args.run.parent / run["artifacts"][side + "_log"]["path"],
                             run["run_id"], side)[0] for side in ("server", "client")]
        if any(key not in run["artifacts"] for key in refs):
            raise ValueError("pack the markers and both logs first")
        passed, notes = evaluate(cid, *rows)
        run["results"].append({"case_id": cid, "check_id": "scope_witness",
                 "verdict": "pass" if passed else "inconclusive",
                 "reviewer": "check_scope.py", "notes": notes, "artifacts": list(refs)})
        print(json.dumps(run, indent=2, ensure_ascii=True))
        return 0
    except (Invalid, KeyError, OSError, ValueError) as exc:
        print(f"Cannot review observer scope: {exc}", file=sys.stderr)
        return 2

if __name__ == "__main__":
    sys.exit(main())
