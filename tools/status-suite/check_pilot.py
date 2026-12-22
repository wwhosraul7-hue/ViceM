#!/usr/bin/env python3
"""Evaluate the C2 observer-presence prerequisite, not shooting visuals/audio."""
import argparse
import hmac
import json
from pathlib import Path
import sys

from coverage_runner import load_matrix, load_run, Invalid
from pack_run import observations, digest

def evaluate(server, client):
    actor = "sync-shoot"
    if server[0].get("actor_count") != 1 or client[0].get("actor_count") != 1:
        return False, "Exact one-actor roster not confirmed."
    started = [r for r in server if r["stage"] == "go_sent"]
    if len(started) != 1 or started[0].get("actor") != actor or type(started[0].get("id")) is not int:
        return False, "Exactly one sync-shoot start was not recorded."
    if server[-1].get("reason") != "duration_elapsed" or client[-1].get("reason") != "duration_elapsed":
        return False, "The observer and server did not both record the scheduled end."
    if any(r["stage"] in {"actor_dropped", "invalid_roster"} for r in server):
        return False, "Actor disconnect or roster change interrupted calibration."
    pid, go_ms = started[0]["id"], started[0].get("ms")
    if type(go_ms) is not int:
        return False, "Server start has no sample-clock timestamp."
    def sequences(rows, field, side):
        count = {}
        for r in rows:
            if (r["stage"] == "actor_sample" and r.get("actor") == actor
                    and r.get("id") == pid and r.get(field) is True and type(r.get("seq")) is int
                    and (side != "server" or (type(r.get("ms")) is int and r["ms"] >= go_ms))):
                count[r["seq"]] = count.get(r["seq"], 0) + 1
        return {seq for seq, n in count.items() if n == 1}
    paired = sequences(server, "connected", "server") & sequences(client, "replica_present", "client")
    for seq in sorted(paired):
        if {seq, seq + 1, seq + 2} <= paired:
            return True, f"sync-shoot id {pid} server-connected and client replica present at sequences {seq}–{seq + 2}."
    return False, "Missing three consecutive paired visible-replica samples; no gameplay verdict."

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--matrix", type=Path, required=True)
    p.add_argument("--run", type=Path, required=True)
    args = p.parse_args()
    try:
        source, cases = load_matrix(args.matrix)
        parsed = load_run(args.run, source, cases)
        if ("C2", "observer_presence") in parsed["results"]:
            p.error("observer_presence already exists; use a new run rather than overwrite")
        run = json.loads(args.run.read_text(encoding="utf-8"))
        expected = ("server_log", "client_log", "markers")
        if any(key not in run["artifacts"] for key in expected):
            raise ValueError("pack the client log, server log and marker artifact first")
        rows = []
        for side in ("server", "client"):
            entry = run["artifacts"][side + "_log"]
            path = args.run.parent / entry["path"]
            if not hmac.compare_digest(digest(path), entry["sha256"].lower()):
                raise ValueError(f"{side} log changed after validation")
            rows.append(observations(path, run["run_id"], side)[0])
        passed, notes = evaluate(*rows)
        run["results"].append({"case_id": "C2", "check_id": "observer_presence",
            "verdict": "pass" if passed else "inconclusive", "reviewer": "check_pilot.py",
            "notes": notes, "artifacts": list(expected)})
        # Emit a separate manifest; do not mutate the evidence packet.
        print(json.dumps(run, indent=2, ensure_ascii=True))
        return 0
    except (Invalid, OSError, ValueError, KeyError) as exc:
        print(f"Cannot review pilot: {exc}", file=sys.stderr)
        return 2

if __name__ == "__main__":
    sys.exit(main())
