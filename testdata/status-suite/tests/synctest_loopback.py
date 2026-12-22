#!/usr/bin/env python3
"""Smoke-test the resource in a real VI:MP server on localhost with two bots.

Usage: python3 tests/synctest_loopback.py /path/to/vimp-server /path/to/vimp-bot
No game, rendering, remote server, or Windows access involved. Observer Lua is unit-tested separately.
"""
from contextlib import ExitStack
import json
import os
from pathlib import Path
import queue
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import time

PREFIX = "[synctest-evidence] "
RESOURCE = Path(__file__).resolve().parents[1] / "resources" / "synctest"


def stop(proc):
    if proc.poll() is None:
        proc.terminate()
        try:
            proc.wait(2)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait(2)
    for f in (proc.stdin, proc.stdout):
        if f:
            f.close()


def process(stack, cwd, argv, *, action_trace=None):
    env = os.environ.copy()
    env.pop("VIMP_SYNCTEST_ACTION_RUN", None)
    if action_trace:
        env["VIMP_SYNCTEST_ACTION_RUN"] = action_trace
    proc = subprocess.Popen(argv, cwd=cwd, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, text=True, env=env)
    stack.callback(stop, proc)
    pending = queue.Queue()
    log = []
    def read():
        for line in proc.stdout:
            log.append(line.strip())
            pending.put(line)
        pending.put(None)
    threading.Thread(target=read, daemon=True).start()
    return proc, pending, log


def until(stream, predicate, seconds=12):
    _, pending, log = stream
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        try:
            line = pending.get(timeout=max(0.01, deadline - time.monotonic()))
        except queue.Empty:
            break
        if line is None:
            break
        if result := predicate(line):
            return result
    raise RuntimeError("Expected output wasn't seen. Recent log:\n" + "\n".join(log[-30:]))


def stage(name):
    def match(line):
        if PREFIX not in line:
            return None
        obj = json.loads(line.split(PREFIX, 1)[1])
        return obj if obj.get("stage") == name else None
    return match


def main(argv):
    server, bot = (str(Path(x).resolve(strict=True)) for x in argv)
    with ExitStack() as stack:
        cwd = Path(stack.enter_context(tempfile.TemporaryDirectory(prefix="vimp-synctest-")))
        res = cwd / "resources" / "synctest"
        shutil.copytree(RESOURCE, res)
        shutil.copyfile(RESOURCE.parents[1] / "server.cfg", cwd / "server.cfg")
        # Determine a local-only ephemeral address. No writes to either repository.
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
            sock.bind(("127.0.0.1", 0))
            addr = f"127.0.0.1:{sock.getsockname()[1]}"
        sv = process(stack, cwd, [server, "--cfg", "server.cfg", "--bind", addr], action_trace="loopback-c2")
        until(sv, lambda line: "started synctest" in line)
        loc = "-2860.3,-273.1,4.7"
        obs = process(stack, cwd, [bot, "--server", addr, "--center", loc, "--speed", "0", "--radius", "0",
                                   "--names", "test-observer", "--count", "1", "--seconds", "20"])
        match = until(obs, lambda line: re.search(r"test-observer: welcome, id (\d+)", line))
        observer = match.group(1)
        shot = process(stack, cwd, [bot, "--server", addr, "--synctest", "--lanes", "shoot", "--seconds", "12"],
                       action_trace="loopback-c2")
        until(shot, lambda line: re.search(r"sync-shoot: welcome, id (\d+)", line))
        def command(s):
            sv[0].stdin.write(s + "\n")
            sv[0].stdin.flush()
        # The server can process initial observer poses after it announces the connection.
        for _ in range(5):
            command(f"synctest_suite start loopback-c2 {observer} shoot 7")
            result = until(sv, lambda line: stage("begin")(line) or ("position unavailable" if "position unavailable" in line else None))
            if isinstance(result, dict):
                break
            time.sleep(0.1)
        assert isinstance(result, dict) and result["actor_count"] == 1 and result["run_id"] == "loopback-c2"

        actor = until(sv, stage("go_sent"))
        assert actor["actor"] == "sync-shoot"
        until(shot, lambda line: "synctest: shoot " in line)
        command("synctest_suite mark capture_start")
        marker = until(sv, stage("mark"))
        assert marker["label"] == "capture_start"
        row = until(sv, lambda line: r if (r := stage("actor_sample")(line)) and r.get("position_known") else None)
        assert row["actor"] == "sync-shoot" and row["connected"] and 0 < row["distance_m"] < 250
        finish = until(sv, stage("end"))
        assert finish["reason"] == "duration_elapsed" and finish["started"] and finish["samples"] >= 3
        assert not any("error:" in line for line in sv[2]), sv[2]
        def action(stream, phase):
            pat = r"\[synctest-action\] schema=1 run=loopback-c2 stage=" + phase + r" actor=(\d+) wire_ms=(\d+) value=(\d+)"
            return [(int(match[1]), int(match[2]), int(match[3]))
                    for line in stream[2] if (match := re.search(pat, line))]
        emitted, relayed = action(shot, "emit"), action(sv, "relay")
        assert len(emitted) >= 3 and len(relayed) >= 3, (emitted, relayed, sv[2])
        assert {(who, tick) for who, tick, value in emitted if value == 0} == {
            (who, tick) for who, tick, value in relayed if value == 1}
        assert all(who == actor["id"] for who, _, _ in emitted)
        print("Loopback suite passed: exact shoot bot, evidence, and matching real bot/server action keys; not gameplay.")


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    main(sys.argv[1:])
