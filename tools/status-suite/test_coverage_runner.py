import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

SCRIPT = Path(__file__).with_name("coverage_runner.py")
REV = "test-pin"
TARGET = {"client": "test-client", "server": "test-server", "bot": "test-bot", "profile": "TEST_FIXTURE_ONLY"}


class CliTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.base = Path(self.tmp.name)
        def check(id, mode="automated", state="implemented", evidence=None):
            return {"id": id, "mode": mode, "state": state, "criteria": f"criterion for {id}",
                    "evidence": evidence or ["server_log"]}
        self.matrix = self.write("matrix.json", {"source": {"url": "https://example.test", "revision": REV, "count": 4},
            "cases": [
                {"id": "A1", "title": "public done", "area": "A", "published_status": "done", "checks": [],
                 "bot_stimulus": {"scenario": "fixture", "state": "implemented"}},
                {"id": "A2", "title": "hybrid", "area": "A", "published_status": "partial",
                 "checks": [check("auto"), check("review", "manual", evidence=["client_log", "server_log", "video"])]},
                {"id": "B1", "title": "automation", "area": "B", "published_status": "missing", "checks": [check("smoke")]},
                {"id": "B2", "title": "planned", "area": "B", "published_status": "untested", "checks": [check("todo", state="planned")]},
            ]})

    def write(self, name, data):
        pth = self.base / name
        pth.write_text(json.dumps(data), encoding="utf-8")
        return pth

    def fixture(self, name, results=(), kinds=("client_log", "server_log", "video"), **overrides):
        artifacts = {}
        for kind in kinds:
            pth = self.base / f"{name}-{kind}.test"
            pth.write_text("SYNTHETIC TEST FIXTURE ONLY: " + kind)
            artifacts[kind] = {"path": pth.name, "sha256": hashlib.sha256(pth.read_bytes()).hexdigest()}
        return self.write(f"{name}.json", {"run_id": name, "matrix_revision": REV, "started_at": "2026-01-01T12:00:00Z",
                                          "target": TARGET, "artifacts": artifacts, "results": list(results), **overrides})

    def result(self, cid, tid, verdict="pass", artifacts=("server_log",)):
        return {"case_id": cid, "check_id": tid, "verdict": verdict, "artifacts": list(artifacts),
                "reviewer": "TEST_FIXTURE_ONLY", "notes": "TEST_FIXTURE_ONLY"}

    def cli(self, *args, exit=0):
        result = subprocess.run([sys.executable, str(SCRIPT), "--matrix", str(self.matrix), *map(str, args)],
                                text=True, capture_output=True)
        self.assertEqual(result.returncode, exit, result.stderr)
        return result.stdout if not exit else result.stderr

    def report(self, *runs):
        args = [a for r in runs for a in ("--run", r)]
        return json.loads(self.cli("report", "--json", *args))["groups"]

    def test_list_and_select_plan(self):
        self.assertIn("A1\tA\tdone", self.cli("list"))
        self.assertEqual("review", json.loads(self.cli("plan", "--case", "A2"))["cases"][0]["checks"][1]["id"])
        self.assertIn("unknown case", self.cli("plan", "--case", "none", exit=2))

    def test_without_runs_no_pass_and_denominators_separate(self):
        metrics = self.report()[0]["metrics"]
        self.assertEqual({"count": 3, "total": 4, "percent": 75.0}, metrics["mapped"])
        self.assertEqual(2, metrics["fully_automatable"]["count"])
        self.assertEqual(2, metrics["implemented"]["count"])
        self.assertEqual(1, metrics["implemented_stimuli"]["count"])
        self.assertEqual(0, metrics["passed"]["count"])
        self.assertIsNone(metrics["passed_among_verified"]["percent"])

    def test_blank_manifest_does_not_claim_results(self):
        out = self.cli("init-run", "--run-id", "r1", "--client", "c", "--server", "s", "--bot", "b", "--profile", "staging")
        run = self.write("init.json", json.loads(out))
        self.assertIn("0 check results", self.cli("validate", "--run", run))
        self.assertEqual(0, self.report(run)[0]["metrics"]["verified"]["count"])

    def test_same_run_all_required_checks_even_manual(self):
        run = self.fixture("a", [self.result("A2", "auto"), self.result("A2", "review",
                           artifacts=("server_log", "client_log", "video"))])
        self.assertIn("2 check results", self.cli("validate", "--run", run))
        group = self.report(run)[0]
        self.assertEqual(1, group["metrics"]["passed"]["count"])
        self.assertEqual("pass", group["cases"][1]["verdict"])

    def test_partial_runs_do_not_mix(self):
        a = self.fixture("a", [self.result("A2", "auto")])
        b = self.fixture("b", [self.result("A2", "review", artifacts=("server_log", "client_log", "video"))],
                         started_at="2026-01-01T12:30:00+00:00")
        row = self.report(a, b)[0]["cases"][1]
        self.assertEqual("b", row["selected_run"])
        self.assertEqual("inconclusive", row["verdict"])

    def test_groups_separate_targets_and_fail_counts(self):
        a = self.fixture("a", [self.result("B1", "smoke")])
        b = self.fixture("b", [self.result("B1", "smoke", "fail")], target={**TARGET, "client": "other"})
        groups = self.report(a, b)
        self.assertEqual(2, len(groups))
        self.assertEqual({0, 1}, {g["metrics"]["passed"]["count"] for g in groups})
        self.assertEqual({1}, {g["metrics"]["verified"]["count"] for g in groups})

    def test_missing_required_artifacts_is_invalid(self):
        run = self.fixture("a", [self.result("A2", "review")])
        self.assertIn("missing required artifacts", self.cli("validate", "--run", run, exit=2))

    def test_artifact_changed_after_record(self):
        run = self.fixture("a", [self.result("B1", "smoke")])
        (self.base / "a-server_log.test").write_text("changed")
        self.assertIn("SHA-256 mismatch", self.cli("validate", "--run", run, exit=2))

    def test_planned_cannot_be_promoted_by_evidence(self):
        run = self.fixture("a", [self.result("B2", "todo")])
        self.assertIn("planned check", self.cli("validate", "--run", run, exit=2))

    def test_different_matrix_revision_and_missing_reviewer(self):
        run = self.fixture("a", matrix_revision="not-the-pin")
        self.assertIn("matrix revision", self.cli("validate", "--run", run, exit=2))
        run = self.fixture("b", [{**self.result("B1", "smoke"), "reviewer": ""}])
        self.assertIn("reviewer", self.cli("validate", "--run", run, exit=2))

    def test_run_cannot_link_to_outside_paths(self):
        run = self.fixture("a")
        data = json.loads(run.read_text())
        data["artifacts"]["video"]["path"] = "../another-run.mp4"
        run = self.write("a.json", data)
        self.assertIn("inside the run directory", self.cli("validate", "--run", run, exit=2))

    def test_inconclusive_never_counts_as_verification(self):
        run = self.fixture("a", [self.result("B1", "smoke", "inconclusive", ())], kinds=())
        self.assertEqual(0, self.report(run)[0]["metrics"]["verified"]["count"])


if __name__ == "__main__":
    unittest.main()
