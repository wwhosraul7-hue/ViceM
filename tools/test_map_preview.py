#!/usr/bin/env python3
"""Exercise the real standalone RMP inspector with original text-only fixtures."""

import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from xml.etree import ElementTree as ET

EXE = Path(sys.argv.pop(1)).resolve()
SVG_NS = "{http://www.w3.org/2000/svg}"
GOOD = """# Original numerical fixture (no game asset).
MAPLOADER_WORLD 3
A 1 0xF0F0A0B1C2D3E4F5 -14 20 1 45 0 original_corner
P 2 1000200300400500600 25 30 3 -90 0 synthetic_center 1 0 100
H 3 synthetic_hidden 2 6 0 0.5
R 4 synthetic_stage -2 -1 1 0.4 0 1 2 -1 180 0 synthetic_stage_copy
A 5 9999999 1 2 3 0 1 ignored_synthetic_vehicle
"""


class MapPreviewTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.folder = Path(self.tmp.name)

    def run_map(self, data, mode="--json", suffix=".rmp"):
        path = self.folder / ("plaza á" + suffix)
        path.write_bytes(data.encode("ascii") if isinstance(data, str) else data)
        return subprocess.run([str(EXE), mode, str(path)], capture_output=True, timeout=5, check=False)

    def test_layout_json_and_standalone_svg_are_deterministic(self):
        result = self.run_map(GOOD)
        self.assertEqual(result.returncode, 0, result.stderr)
        report = json.loads(result.stdout)
        self.assertEqual(report, {
            "schema": 1, "format": "rmp", "format_version": 3, "valid": True,
            "props": 3, "hides": 2, "ignored_vehicles": 1,
            "bounds_m": {"min": [-14, -1, -1], "max": [25, 30, 3]},
            "issue_count": 0, "error": None, "issues": [],
        })
        self.assertEqual(self.run_map(GOOD.replace("\n", "\r\n")).stdout, result.stdout)
        svg = self.run_map(GOOD, "--svg")
        self.assertEqual(svg.returncode, 0, svg.stderr)
        self.assertEqual(svg.stdout, self.run_map(GOOD, "--svg").stdout)
        self.assertNotIn(b"\r", svg.stdout)
        root = ET.fromstring(svg.stdout)
        self.assertEqual(root.tag, SVG_NS + "svg")
        marks = root.findall(f".//{SVG_NS}circle")
        self.assertEqual([m.attrib["class"] for m in marks], ["hide", "hide", "prop", "prop", "prop"])
        p, q = marks[2:4]
        self.assertLess(float(p.attrib["cx"]), float(q.attrib["cx"]))
        self.assertGreater(float(p.attrib["cy"]), float(q.attrib["cy"]))
        self.assertFalse(root.findall(f".//{SVG_NS}script"))
        self.assertFalse(root.findall(f".//{SVG_NS}image"))

    def test_line_diagnostics_for_truncation_header_and_values(self):
        bad = """# original negative checks
MAPLOADER_WORLD 3
P 1 50
A 2 0x1 0 0 0 0 unknown object
A 3 18446744073709551616 0 0 0 0 0 object
H 4 synthetic_hidden 1 2 3 1.9
R 5 synthetic_hidden 0 1 2 0.5 0 1 2 3 180 1 object
A 6 0x1 NaN 0 0 0 0 object
P 7 0x1 0 0 0 0 0 fixture 0oops 0 100
Q bogus
"""
        result = self.run_map(bad)
        self.assertEqual(result.returncode, 1)
        report = json.loads(result.stdout)
        self.assertFalse(report["valid"])
        self.assertEqual(report["issue_count"], 8)
        self.assertEqual([d["line"] for d in report["issues"]], list(range(3, 11)))
        self.assertEqual(report["issues"][-1]["code"], "unknown_row")
        self.assertEqual(report["props"], 0)
        error = self.run_map(bad, "--svg")
        self.assertEqual(error.returncode, 1)
        self.assertFalse(error.stdout)
        wrong_file = self.run_map("not this format\n")
        self.assertEqual(json.loads(wrong_file.stdout)["issues"], [{"line": 1, "code": "header"}])

    def test_binary_junk_in_numeric_fields_is_not_a_valid_placement(self):
        bad = self.run_map(b"MAPLOADER_WORLD 3\nA 1 0x1\x00junk 0 0 0 0 0 fixture\n"
                           b"A 2 0x1 0\x00junk 0 0 0 0 fixture\n"
                           b"A 3 0x1 0 0 0 0 0\x00junk fixture\n")
        self.assertEqual(bad.returncode, 1)
        report = json.loads(bad.stdout)
        self.assertEqual(report["issue_count"], 3)
        self.assertEqual(report["props"], 0)

    def test_old_versions_and_valid_empty_map(self):
        r1 = self.run_map("MAPLOADER_WORLD 1\nP 1 1 0 0 0 0 0 test 1 1 100\n")
        self.assertEqual(r1.returncode, 1)
        self.assertEqual(json.loads(r1.stdout)["issues"][0]["code"], "prop_requires_v2_or_v3")
        r2 = self.run_map("MAPLOADER_WORLD 2\nP 1 1 0 0 0 0 0 test 1 1 100\n")
        self.assertEqual(r2.returncode, 0)
        self.assertEqual(json.loads(r2.stdout)["props"], 1)
        empty = self.run_map("MAPLOADER_WORLD 3\n")
        self.assertIsNone(json.loads(empty.stdout)["bounds_m"])
        self.assertIn(b"No prop or hide placements", self.run_map("MAPLOADER_WORLD 3\n", "--svg").stdout)

    def test_report_size_and_file_limits(self):
        bad = self.run_map("MAPLOADER_WORLD 3\n" + "A bad\n" * 101)
        report = json.loads(bad.stdout)
        self.assertEqual(report["issue_count"], 101)
        self.assertEqual(len(report["issues"]), 48)
        big = self.run_map(b"x" * (8 * 1024 * 1024 + 1))
        self.assertEqual(big.returncode, 1)
        self.assertEqual(json.loads(big.stdout)["issues"], [{"line": 0, "code": "size_limit"}])
        other = self.run_map("not a placement document", suffix=".bin")
        self.assertEqual(other.returncode, 2)
        self.assertFalse(other.stdout)
        self.assertEqual(self.run_map(GOOD, suffix=".RMP").returncode, 0)
        self.assertEqual(self.run_map(GOOD, suffix=".拡張子").returncode, 2)

    def test_replacement_respects_budget_as_one_hide_one_prop(self):
        at_limit = "MAPLOADER_WORLD 3\n" + "A 1 1 0 0 0 0 0 test\n" * 16383
        result = self.run_map(at_limit + "R 2 synthetic_hide 0 0 0 0.5 0 0 0 0 0 0 synthetic_prop\n")
        report = json.loads(result.stdout)
        self.assertFalse(report["valid"])
        self.assertEqual((report["props"], report["hides"]), (16383, 0))
        self.assertEqual(report["issues"], [{"line": 16385, "code": "entry_limit"}])


if __name__ == "__main__":
    unittest.main()
