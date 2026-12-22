import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

from check_actions import correlate, evaluate, trace_rows

HERE = Path(__file__).resolve().parent


def trace(stage, tick=19, actor=8, run="C2-test", value=None):
    if value is None:
        value = int(stage == "relay")
    return f"[synctest-action] schema=1 run={run} stage={stage} actor={actor} wire_ms={tick} value={value}\n"


def marker(side, stage, **payload):
    return "[synctest-evidence] " + json.dumps(
        dict(run_id="C2-test", schema=1, side=side, stage=stage, **payload)
    ) + "\n"


class ActionEvidence(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.paths = {side: self.root / f"{side}.log" for side in ("bot", "server", "client")}

    def logs(self, bot, server, client, *, end="duration_elapsed"):
        self.paths["bot"].write_text(bot)
        self.paths["server"].write_text(marker("server", "begin", actor_count=1)
                                        + marker("server", "go_sent", actor="sync-shoot", id=8)
                                        + server + marker("server", "end", reason=end))
        self.paths["client"].write_text(marker("client", "begin", actor_count=1)
                                        + client + marker("client", "end", reason=end))
        return self.paths

    def test_complete_trace_is_not_audiovisual_evidence(self):
        run = evaluate(self.logs(trace("emit"), trace("relay"), trace("recv") + trace("submit")), "C2-test")
        self.assertEqual(run["outcome"], "submissions_correlated")
        self.assertEqual(run["counts"], {"submit": 1})
        self.assertEqual(run["audiovisual"], "not_evaluated")
        self.assertNotIn("results", run)

    def test_missing_duplicate_and_out_of_order(self):
        rows = {"bot": [(1, "emit"), (2, "emit"), (3, "emit"), (3, "emit"), (4, "emit"), (5, "emit")],
                "server": [(2, "relay"), (3, "relay"), (4, "relay"), (5, "relay")],
                "client": [(2, "recv"), (4, "submit"), (4, "recv"), (5, "recv"), (5, "recv")]}
        self.assertEqual([row["status"] for row in correlate(rows)],
                         ["incomplete", "incomplete", "ambiguous", "ambiguous", "ambiguous"])

    def test_non_submissions_remain_distinguishable(self):
        for stage in ("expire", "unsupported", "skip", "evict", "no_replica", "reject", "no_observer"):
            with self.subTest(stage=stage):
                s, c = (trace(stage), "") if stage in ("reject", "no_observer") else (trace("relay"), trace("recv") + trace(stage))
                run = evaluate(self.logs(trace("emit"), s, c), "C2-test")
                self.assertEqual(run["outcome"], "review_required")
                self.assertEqual(run["counts"], {stage: 1})

    def test_malformed_wrong_schema_overflow_or_interrupted_not_success(self):
        for invalid in (trace("relay", value=0), trace("relay", value=2), trace("relay", tick=2**32),
                        trace("relay").replace("schema=1", "schema=2"), trace("overflow", actor=0, tick=0)):
            with self.subTest(invalid=invalid), self.assertRaises(ValueError):
                evaluate(self.logs(trace("emit"), invalid, ""), "C2-test")
        with self.assertRaisesRegex(ValueError, "completed"):
            evaluate(self.logs(trace("emit"), trace("relay"), "", end="interrupted"), "C2-test")

    def test_ignore_other_run_and_actor_and_outside_window(self):
        self.logs("", "", "")
        path = self.paths["client"]
        original = path.read_text()
        path.write_text(trace("recv", tick=51) + original.replace(
            marker("client", "end", reason="duration_elapsed"),
            trace("recv", tick=50, run="C2-other") + trace("recv", actor=9) + marker("client", "end", reason="duration_elapsed"))
            + trace("recv", tick=52))
        self.assertEqual(trace_rows(path, "C2-test", "client", 8), [])

    def test_packed_cli_roundtrip_and_tamper(self):
        self.logs(trace("emit"), trace("relay"), trace("recv") + trace("submit"))
        matrix = HERE / "status-matrix.json"
        bundle = self.root / "bundle"
        cmd = [sys.executable, str(HERE / "pack_run.py"), "--matrix", str(matrix), "--run-id", "C2-test",
               "--started-at", "2026-12-18T12:00:00Z", "--profile", "loopback", "--client", "test-client",
               "--server", "test-server", "--bot", "test-bot", "--out", str(bundle)]
        for side, path in self.paths.items():
            cmd += [f"--{side}-log", str(path)]
        subprocess.run(cmd, check=True, capture_output=True)
        cmd = [sys.executable, str(HERE / "check_actions.py"), "--matrix", str(matrix), "--run", str(bundle / "run.json")]
        passed = subprocess.run(cmd, check=True, capture_output=True)
        self.assertEqual(json.loads(passed.stdout)["counts"], {"submit": 1})
        (bundle / "bot.log").write_text("changed")
        rejected = subprocess.run(cmd, capture_output=True)
        self.assertEqual(rejected.returncode, 2)
        self.assertIn(b"SHA-256 mismatch", rejected.stderr)


if __name__ == "__main__":
    unittest.main()
