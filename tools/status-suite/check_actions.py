#!/usr/bin/env python3
"""Correlate opt-in C2 records; never update a gameplay result or infer A/V."""
import argparse
from collections import Counter, defaultdict
import json
from pathlib import Path
import re
import sys

from coverage_runner import Invalid, load_matrix, load_run
from pack_run import PREFIX, RUN_ID, observations

TRACE = "[synctest-action] "
ROW = re.compile(r"schema=1 run=([A-Za-z0-9_-]{1,64}) stage=([a-z_]+) actor=([0-9]{1,5}) wire_ms=([0-9]{1,10}) value=([0-9]{1,5})\Z")
LIMIT = 512
STAGES = {
    "bot": {"emit"},
    "server": {"relay", "reject", "no_observer"},
    "client": {"recv", "submit", "skip", "expire", "unsupported", "evict", "no_replica"},
}


def trace_rows(path, run, side, actor):
    """Bound live captures to the Lua run window; the bot uses an isolated process."""
    rows = []
    record_count = 0
    in_window = side == "bot"
    with path.open(encoding="utf-8", errors="replace") as log:
        for line in log:
            _, found, marker = line.partition(PREFIX)
            if found and side != "bot":
                row = json.loads(marker)
                if isinstance(row, dict) and row.get("run_id") == run and row.get("side") == side:
                    if row.get("stage") == "begin":
                        in_window = True
                    if row.get("stage") == "end":
                        break
                continue
            _, found, row = line.partition(TRACE)
            if not in_window or not found:
                continue
            row = row.strip()
            if f"run={run}" not in row.split():
                continue
            matched = ROW.fullmatch(row)
            if not matched:
                raise ValueError(f"{side}: invalid or unsupported action trace record")
            _, stage, identity, tick, value = matched.groups()
            identity, tick, value = map(int, (identity, tick, value))
            record_count += 1
            if stage == "overflow" or record_count > LIMIT:
                raise ValueError(f"{side}: action trace capacity reached")
            if (stage not in STAGES[side] or not 0 < identity <= 65535 or not 0 <= tick <= 0xFFFFFFFF
                    or value > 65535 or (stage == "relay" and value != 1) or (stage != "relay" and value != 0)):
                raise ValueError(f"{side}: inconsistent trace record")
            if identity == actor:
                rows.append((tick, stage))
    return rows


def correlate(rows):
    indexed = {}
    for side, side_rows in rows.items():
        grouped = defaultdict(list)
        for tick, stage in side_rows:
            grouped[tick].append(stage)
        indexed[side] = grouped
    keys = dict.fromkeys(tick for side in ("bot", "server", "client") for tick in indexed[side])
    actions = []
    for tick in keys:
        bot, server, client = (indexed[side][tick] for side in ("bot", "server", "client"))
        terminal = client[1] if len(client) == 2 else None
        if (len(bot) > 1 or len(server) > 1 or len(client) > 2 or len(set(client)) < len(client)
                or (client and client[0] != "recv") or terminal == "recv"):
            status = "ambiguous"
        elif not bot or (client and server and server != ["relay"]):
            status = "ambiguous"
        elif server in (["reject"], ["no_observer"]):
            status = server[0]
        elif not server or not client or terminal is None:
            status = "incomplete"
        else:
            status = terminal
        actions.append({"wire_ms": tick, "bot": bot, "server": server, "observer": client, "status": status})
    return actions


def evaluate(paths, run_id):
    if not RUN_ID.fullmatch(run_id):
        raise ValueError("invalid action run ID")
    server, _ = observations(paths["server"], run_id, "server")
    client, _ = observations(paths["client"], run_id, "client")
    starts = [r for r in server if r["stage"] == "go_sent"]
    if (server[0].get("actor_count") != 1 or client[0].get("actor_count") != 1 or len(starts) != 1
            or starts[0].get("actor") != "sync-shoot" or type(starts[0].get("id")) is not int
            or not 0 < starts[0]["id"] <= 65535 or server[-1].get("reason") != "duration_elapsed"
            or client[-1].get("reason") != "duration_elapsed"
            or any(r["stage"] in {"actor_dropped", "invalid_roster"} for r in server)):
        raise ValueError("C2 requires a completed, unchanged one-shooter run")
    actor = starts[0]["id"]
    rows = {side: trace_rows(path, run_id, side, actor) for side, path in paths.items()}
    actions = correlate(rows)
    counts = Counter(r["status"] for r in actions)
    return {"schema": 1, "run_id": run_id, "case": "C2", "actor": actor,
            "outcome": ("no_trace" if not actions else
                        "submissions_correlated" if set(counts) == {"submit"} else "review_required"),
            "counts": dict(counts), "actions": actions, "audiovisual": "not_evaluated"}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--matrix", type=Path, required=True)
    parser.add_argument("--run", type=Path, required=True)
    args = parser.parse_args()
    try:
        source, cases = load_matrix(args.matrix)
        checked = load_run(args.run, source, cases)
        run = json.loads(args.run.read_text(encoding="utf-8"))
        paths = {side: args.run.parent / run["artifacts"][side + "_log"]["path"] for side in STAGES}
        print(json.dumps(evaluate(paths, checked["run_id"]), indent=2))
        return 0
    except (Invalid, KeyError, OSError, ValueError) as exc:
        print(f"Cannot correlate action trace: {exc}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
