"""Check the published release rows and failure modes without building a benchmark."""
import json
from pathlib import Path
import runpy
import unittest

ROOT = Path(__file__).resolve().parents[1]
REPORT = runpy.run_path(str(ROOT / "benchmarks/matrix_report.py"))


class HeaderTests(unittest.TestCase):
    def test_installed_headers_and_umbrellas(self):
        REPORT["check_header_inventory"]()


class MatrixTests(unittest.TestCase):
    def setUp(self):
        self.rows = json.loads((ROOT / "docs/codec-matrix-v2.json").read_text())["benchmarks"]

    def validate(self):
        return REPORT["validate"]({"benchmarks": self.rows})

    def test_published_rows_and_old_names(self):
        expected = REPORT["render"](self.validate())
        report = (ROOT / "docs/codec-matrix-v2.md").read_text(encoding="utf-8")
        self.assertEqual(expected, report.split("## Measurements\n\n")[1])
        old = json.loads((ROOT / "docs/codec-matrix.json").read_text())
        self.assertLessEqual({row["run_name"] for row in old["benchmarks"]},
                             {row["run_name"] for row in self.rows})

    def test_missing_direction(self):
        omitted = self.rows[0]["run_name"]
        self.rows = [row for row in self.rows if row["run_name"] != omitted]
        with self.assertRaisesRegex(ValueError, "Missing"):
            self.validate()

    def test_missing_repetition(self):
        del self.rows[0]
        with self.assertRaisesRegex(ValueError, "Missing sample"):
            self.validate()

    def test_duplicate_repetition(self):
        self.rows.append(self.rows[0])
        with self.assertRaisesRegex(ValueError, "Duplicate"):
            self.validate()

    def test_inconsistent_median(self):
        median = next(row for row in self.rows if row.get("aggregate_name") == "median")
        median["bytes_per_second"] *= 2
        with self.assertRaisesRegex(ValueError, "median bytes_per_second"):
            self.validate()

    def test_inconsistent_ratio(self):
        self.rows[0]["encoded_bytes"] += 1
        with self.assertRaises(ValueError):
            self.validate()


if __name__ == "__main__":
    unittest.main()
