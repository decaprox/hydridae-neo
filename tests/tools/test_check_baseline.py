#!/usr/bin/env python3
"""Tests of tests/perf/check_baseline.py (card M0-04: the check must fail on a broken baseline).

The cases start from a small valid baseline, break one thing and expect the checker to name it.
Run directly: python3 -I tests/tools/test_check_baseline.py
"""
import copy
import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

PERF = Path(__file__).resolve().parents[1] / "perf"
SCRIPT = PERF / "check_baseline.py"
sys.path.insert(0, str(PERF))
import check_baseline  # noqa: E402

COMMIT = "485399ea401fcf3b9fb0d9b7698605488c173c94"

VALID = {
    "schema": 1,
    "date": "2026-11-30",
    "regression_threshold_pct": 20,
    "oracle": {"commit": COMMIT, "rustc": "rustc 1.97.1", "profile": "release"},
    "machine": {
        "hostname": "box", "cpu": "Some CPU", "logical_cpus": 12, "ram_gib": 11.0, "os": "Debian",
        "kernel": "7.3.4", "cpu_governor": "powersave", "cpu_sets": {"single": "10", "quad": "2,4,6,8"},
    },
    "benchmarks": {
        "bench_a": {
            "status": "measured",
            "command": "hy-bench a",
            "metrics": {
                "rate": {
                    "value": 6e6, "unit": "1/s", "better": "higher",
                    "target": {"op": ">=", "value": 5e6, "source": "01 §10"}, "meets_target": True,
                },
            },
        },
        "bench_b": {
            "status": "target-only",
            "reason": "needs a window and a GPU, which the oracle machine does not have here",
            "metrics": {"fps": {"unit": "1/s", "better": "higher",
                                "target": {"op": ">=", "value": 60, "source": "01 §10"}}},
        },
    },
}
EXPECTED = ["bench_a", "bench_b"]


class CheckBaseline(unittest.TestCase):
    def broken(self, edit):
        doc = copy.deepcopy(VALID)
        edit(doc)
        return check_baseline.check(doc, EXPECTED)

    def assertProblem(self, problems, text):
        self.assertTrue(any(text in p for p in problems), f"{text!r} not in {problems}")

    def test_valid_baseline_passes(self):
        self.assertEqual(check_baseline.check(VALID, EXPECTED), [])

    def test_missing_benchmark(self):
        self.assertProblem(self.broken(lambda d: d["benchmarks"].pop("bench_b")), "bench_b: missing")

    def test_wrong_commit(self):
        def edit(d):
            d["oracle"]["commit"] = "deadbeef" * 5
        self.assertProblem(self.broken(edit), "oracle.commit")

    def test_short_commit(self):
        def edit(d):
            d["oracle"]["commit"] = "485399e"
        self.assertProblem(self.broken(edit), "oracle.commit")

    def test_machine_missing(self):
        self.assertProblem(self.broken(lambda d: d["machine"].pop("cpu")), "machine.cpu")

    def test_negative_value(self):
        def edit(d):
            d["benchmarks"]["bench_a"]["metrics"]["rate"]["value"] = -1
        self.assertProblem(self.broken(edit), "bench_a.rate: value")

    def test_measured_metric_without_value(self):
        def edit(d):
            m = d["benchmarks"]["bench_a"]["metrics"]["rate"]
            del m["value"], m["target"], m["meets_target"]
        self.assertProblem(self.broken(edit), "measured metric without value")

    def test_meets_target_must_agree(self):
        def edit(d):
            d["benchmarks"]["bench_a"]["metrics"]["rate"]["meets_target"] = False
        self.assertProblem(self.broken(edit), "meets_target disagrees")

    def test_target_only_needs_reason_and_target(self):
        def no_reason(d):
            d["benchmarks"]["bench_b"]["reason"] = ""
        self.assertProblem(self.broken(no_reason), "needs a reason")

        def no_target(d):
            del d["benchmarks"]["bench_b"]["metrics"]["fps"]["target"]
        self.assertProblem(self.broken(no_target), "needs a target")

    def test_unknown_status(self):
        def edit(d):
            d["benchmarks"]["bench_a"]["status"] = "done"
        self.assertProblem(self.broken(edit), "status must be")

    def test_spec_table_is_parsed(self):
        names = check_baseline.spec_benchmarks()
        self.assertIn("bench_cascade_chain", names)
        self.assertIn("bench_video", names)
        self.assertEqual(len(names), len(set(names)))

    def test_script_exit_status(self):
        def status(path):
            r = subprocess.run([sys.executable, "-I", str(SCRIPT), str(path)],
                               capture_output=True, text=True, check=False)
            return r.returncode, r.stdout + r.stderr

        with tempfile.TemporaryDirectory() as tmp:
            full = copy.deepcopy(VALID)  # every benchmark of the real 08 §7 table
            full["benchmarks"] = {n: VALID["benchmarks"]["bench_a"] for n in check_baseline.spec_benchmarks()}
            path = Path(tmp) / "full.json"
            path.write_text(json.dumps(full))
            self.assertEqual(status(path), (0, ""))

            path = Path(tmp) / "two.json"  # VALID has two benchmarks only: the others are missing
            path.write_text(json.dumps(VALID))
            code, text = status(path)
            self.assertEqual(code, 1, text)
            self.assertIn("bench_cascade_chain: missing", text)

            path = Path(tmp) / "empty.json"
            path.write_text("{}")
            self.assertEqual(status(path)[0], 1)
            self.assertEqual(status(Path(tmp) / "none.json")[0], 1)


if __name__ == "__main__":
    unittest.main()
