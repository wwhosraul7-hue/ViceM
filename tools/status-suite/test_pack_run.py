import json
from pathlib import Path
import tempfile
import unittest

from pack_run import observations, PREFIX

class ObservationTest(unittest.TestCase):
    def log(self, rows):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        path = Path(directory.name) / "test.log"
        path.write_text("".join("[time] " + PREFIX + json.dumps(row) + "\n" for row in rows), encoding="utf-8")
        return path

    def marker(self, stage, **more):
        return {"schema": 1, "run_id": "C2-learn", "side": "server", "stage": stage, **more}

    def test_only_pairs_requested_run_and_side(self):
        m = self.marker
        rows, seq = observations(self.log([m("begin"), m("sample", seq=1),
            m("sample", seq=300, side="client"), m("sample", seq=301, run_id="other"),
            m("actor_sample", seq=1), m("sample", seq=2), m("end")]), "C2-learn", "server")
        self.assertEqual(seq, {1, 2})
        self.assertEqual(len(rows), 5)

    def test_missing_or_wrong_begin_end_is_rejected(self):
        m = self.marker
        for bad in [[m("begin")], [m("end"), m("begin")], [m("begin"), m("end", run_id="other")]]:
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                observations(self.log(bad), "C2-learn", "server")

    def test_repeated_samples_are_rejected(self):
        m = self.marker
        with self.assertRaisesRegex(ValueError, "repeated"):
            observations(self.log([m("begin"), m("sample", seq=5), m("sample", seq=5), m("end")]),
                         "C2-learn", "server")

if __name__ == "__main__":
    unittest.main()
