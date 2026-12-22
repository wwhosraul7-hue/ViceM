#!/usr/bin/env python3
"""Build and run selected portable VI:MP checks. Never assert in-game parity."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

# These are limited subsystem checks, not substitutes for the linked full scenarios.
CASES = {
    "aim": ("C1",),
    "anim": ("F7",),
    "arm": ("L5",),
    "blend": ("F3", "F15"),
    "burst": ("C3",),
    "combat": ("C4", "C16"),
    "crouch": ("F5",),
    "gait": ("F2", "F3"),
    "globalblips": ("I7",),
    "grime": ("L14",),
    "interp": ("V5", "V6", "Q1", "Q2", "Q3", "Q4", "Q5"),
    "jitter": ("Q3",),
    "look": ("L12",),
    "netlost": ("R7",),
    "npcowner": ("N2",),
    "outfit": ("L2", "L3"),
    "paxleave": ("V4", "V7"),
    "pending": ("V7",),
    "syncrates": ("Q9",),
    "throwsync": ("C9", "C10"),
}

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--repo", type=Path, default=Path(__file__).resolve().parents[2])
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--cxx", default="g++")
    parser.add_argument("--case", action="append", help="Limit to checks linked to a status ID")
    args = parser.parse_args()
    repo = args.repo.resolve()
    tests = {name: ids for name, ids in CASES.items() if not args.case or set(ids) & set(args.case)}
    if not tests:
        parser.error("No offline checks match the requested IDs")
    compiler = shutil.which(args.cxx)
    if compiler is None:
        parser.error(f"Compiler not found: {args.cxx}")
    paths = [repo / "client" / f"{name}_test.cpp" for name in tests]
    if any(not p.is_file() for p in paths):
        parser.error("Missing test sources: --repo must point to the VI:MP core checkout")
    try:
        args.out.mkdir(parents=True, exist_ok=False)
    except FileExistsError:
        parser.error("--out must be a new directory (do not overwrite runs)")

    def capture(argv, timeout=30):
        try:
            p = subprocess.run(argv, cwd=repo, text=True, errors="replace",
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=timeout)
            return p.returncode, p.stdout
        except subprocess.TimeoutExpired as e:
            out = e.stdout or b""
            if isinstance(out, bytes):
                out = out.decode(errors="replace")
            return 124, out + "\nTimed out\n"

    _, revision = capture(["git", "rev-parse", "HEAD"])
    _, status = capture(["git", "status", "--porcelain"])
    _, compiler_version = capture([compiler, "--version"])
    rows = []
    with tempfile.TemporaryDirectory(prefix="vimp-offline-") as temp:
        for (name, ids), source in zip(tests.items(), paths):
            exe = Path(temp) / (name + ".exe")
            build_exit, build_log = capture([compiler, "-std=c++17", "-O2", "-Wall", "-Wextra",
                                              str(source), "-o", str(exe)], timeout=120)
            test_exit, test_log = capture([str(exe)]) if build_exit == 0 else (None, "")
            outcome = ("build-error" if build_exit else ("pass" if test_exit == 0 else "fail"))
            log = args.out / f"{name}.txt"
            log.write_text(f"Build exit: {build_exit}\n{build_log}\nTest exit: {test_exit}\n{test_log}",
                           encoding="utf-8")
            rows.append({"test": name, "related_status_ids": list(ids), "outcome": outcome,
                         "log": log.name, "sha256": hashlib.sha256(log.read_bytes()).hexdigest(),
                         "test_source_sha256": hashlib.sha256(source.read_bytes()).hexdigest()})
            print(f"{outcome:11} {name} [{', '.join(ids)}]", flush=True)
    report = {"schema": 1, "scope": "offline_subsystem_only", "revision": revision.strip(),
              "working_tree_status": status.strip(), "compiler": compiler_version.splitlines()[0],
              "tests": rows}
    (args.out / "offline.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    return int(any(row["outcome"] != "pass" for row in rows))

if __name__ == "__main__":
    sys.exit(main())
