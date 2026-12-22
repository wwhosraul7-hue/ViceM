"""Log plumbing regression only: synthetic fixtures are not gameplay evidence."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
MATRIX = HERE / "status-matrix.json"

class C2Pipeline(unittest.TestCase):
    def run_cli(self, script, *args):
        process = subprocess.run([sys.executable, str(HERE / script), "--matrix", str(MATRIX), *args],
                                 capture_output=True, text=True, encoding="utf-8")
        self.assertEqual(process.returncode, 0, process.stderr)
        return process.stdout

    def test_complete_markers_are_not_a_gameplay_pass(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            for side in ("server", "client"):
                rows = [{"stage":"begin","actor_count":1}]
                if side == "server":
                    rows.append({"stage":"go_sent","actor":"sync-shoot","id":7,"ms":20})
                for n in (1, 2, 3):
                    rows.extend([{"stage":"sample","seq":n}, {"stage":"actor_sample",
                       "actor":"sync-shoot", "id":7,"seq":n,"ms":n*500,
                       "connected" if side == "server" else "replica_present":True}])
                rows.append({"stage":"end","reason":"duration_elapsed"})
                (root / (side + ".log")).write_text("".join("[log] [synctest-evidence] " + json.dumps(
                    {**r, "schema":1, "side":side, "run_id":"synthetic-C2-fixture"}) + "\n" for r in rows),
                    encoding="utf-8")
            out = root / "run"
            self.run_cli("pack_run.py", "--run-id", "synthetic-C2-fixture", "--started-at", "2026-01-01T00:00:00Z",
                         "--client", "fixture", "--server", "fixture", "--bot", "fixture", "--profile", "synthetic",
                         "--client-log", str(root / "client.log"), "--server-log", str(root / "server.log"),
                         "--out", str(out))
            verdicts = self.run_cli("check_pilot.py", "--run", str(out / "run.json"))
            self.assertEqual(json.loads(verdicts)["results"][0]["verdict"], "pass")
            review = out / "review.json"
            review.write_text(verdicts, encoding="utf-8")
            report = json.loads(self.run_cli("coverage_runner.py", "report", "--run", str(review), "--json"))
            self.assertEqual(report["groups"][0]["metrics"]["passed"]["count"], 0)
            self.assertEqual(report["groups"][0]["metrics"]["verified"]["count"], 0)
            self.assertEqual(report["groups"][0]["metrics"]["verdicts"]["inconclusive"], 1)

if __name__ == "__main__":
    unittest.main()
