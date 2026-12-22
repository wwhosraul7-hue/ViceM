#!/usr/bin/env python3
"""Stage explicit local evidence for review; never assign a gameplay verdict."""
import argparse
from datetime import datetime
import hashlib
import json
from pathlib import Path
import re
import shutil
import sys

PREFIX = "[synctest-evidence] "
RUN_ID = re.compile(r"[A-Za-z0-9][A-Za-z0-9_-]{0,63}\Z")

def observations(path, run_id, side):
    rows = []
    with path.open(encoding="utf-8", errors="replace") as handle:
        for n, line in enumerate(handle, 1):
            _, sep, payload = line.partition(PREFIX)
            if not sep:
                continue
            try:
                row = json.loads(payload)
            except json.JSONDecodeError as exc:
                raise ValueError(f"{side} malformed evidence on line {n}") from exc
            if not isinstance(row, dict) or row.get("run_id") != run_id or row.get("side") != side:
                continue
            if type(row.get("schema")) is not int or row["schema"] != 1:
                raise ValueError(f"{side} unsupported marker schema on line {n}")
            rows.append(row)
    stages = [r.get("stage") for r in rows]
    if stages.count("begin") != 1 or stages.count("end") != 1:
        raise ValueError(f"{side} log needs exactly one begin and end for {run_id}")
    if stages.index("begin") >= stages.index("end"):
        raise ValueError(f"{side} log has out-of-order begin/end")
    markers = rows[stages.index("begin"):stages.index("end")+1]
    samples = [r.get("seq") for r in markers if r.get("stage") in ("sample", "world_sample")]
    if any(type(n) is not int or n < 0 for n in samples) or samples != sorted(set(samples)):
        raise ValueError(f"{side} log has invalid or repeated sample sequence")
    return markers, set(samples)

def digest(path):
    h = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("run-id", "started-at", "client", "server", "bot", "profile"):
        parser.add_argument("--" + key, required=True)
    for key in ("matrix", "client-log", "server-log", "out"):
        parser.add_argument("--" + key, type=Path, required=True)
    parser.add_argument("--video", type=Path, help="Optional local .mp4 or .webm with game audio")
    parser.add_argument("--bot-log", type=Path, help="Optional stdout captured from the isolated bot process")
    args = parser.parse_args()
    try:
        if not RUN_ID.fullmatch(args.run_id):
            raise ValueError("run ID must use letters, digits, underscores or hyphens (up to 64 chars)")
        if args.client_log.samefile(args.server_log):
            raise ValueError("client and server logs must be different files")
        if args.video and (args.video.suffix.lower() not in (".mp4", ".webm") or
                           not args.video.is_file() or args.video.stat().st_size == 0):
            raise ValueError("--video must be a nonempty .mp4 or .webm file")
        if datetime.fromisoformat(args.started_at.replace("Z", "+00:00")).tzinfo is None:
            raise ValueError("--started-at must include a timezone")
        if args.bot_log and (not args.bot_log.is_file() or args.bot_log.stat().st_size == 0):
            raise ValueError("--bot-log must be a nonempty file")
        matrix_source = json.loads(args.matrix.read_text(encoding="utf-8"))["source"]
        server, server_seq = observations(args.server_log, args.run_id, "server")
        client, client_seq = observations(args.client_log, args.run_id, "client")
        args.out.mkdir(parents=True, exist_ok=False)
        paths = {"client_log": args.out / "client.log", "server_log": args.out / "server.log",
                 "markers": args.out / "markers.json"}
        shutil.copyfile(args.client_log, paths["client_log"])
        shutil.copyfile(args.server_log, paths["server_log"])
        paths["markers"].write_text(json.dumps({
            "schema": 1, "run_id": args.run_id, "matched_sample_seq": sorted(server_seq & client_seq),
            "unmatched_server_seq": sorted(server_seq - client_seq),
            "unmatched_client_seq": sorted(client_seq - server_seq),
            "server": server, "client": client,
        }, indent=2) + "\n", encoding="utf-8")
        if args.video:
            paths["video"] = args.out / ("capture" + args.video.suffix.lower())
            shutil.copyfile(args.video, paths["video"])
        if args.bot_log:
            paths["bot_log"] = args.out / "bot.log"
            shutil.copyfile(args.bot_log, paths["bot_log"])
        manifest = {
            "run_id": args.run_id, "matrix_revision": matrix_source["revision"],
            "started_at": args.started_at,
            "target": {key: getattr(args, key) for key in ("client", "server", "bot", "profile")},
            "artifacts": {key: {"path": path.name, "sha256": digest(path)} for key, path in paths.items()},
            "results": [],
        }
        (args.out / "run.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
        print(f"Staged {args.run_id}; {len(server_seq & client_seq)} matching samples. No verdicts.")
    except (OSError, ValueError, KeyError, TypeError) as exc:
        print(f"Cannot stage run: {exc}", file=sys.stderr)
        return 2
    return 0

if __name__ == "__main__":
    sys.exit(main())
