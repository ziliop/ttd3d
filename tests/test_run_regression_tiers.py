"""Unit tests for tools/run_regression_tiers.py (#225 / I04)."""

from __future__ import annotations

import pathlib
import sys
import unittest
from unittest import mock

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))

import run_regression_tiers as rrt  # noqa: E402


class RegressionTierTests(unittest.TestCase):
    def test_broken_check_blocks_promotion(self) -> None:
        checks = [
            rrt.CheckSpec("ok_check", "portable", [sys.executable, "-c", "print('ok')"], ROOT),
            rrt.CheckSpec("failing_check", "portable", [sys.executable, "-c", "import sys; sys.exit(3)"], ROOT),
        ]
        summary = rrt.run_checks(checks)
        self.assertEqual(summary["passed"], 1)
        self.assertEqual(summary["failed"], 1)
        self.assertFalse(summary["promotion_allowed"])

    def test_passing_subset_does_not_allow_promotion(self) -> None:
        checks = [
            rrt.CheckSpec("ok_1", "portable", [sys.executable, "-c", "print('a')"], ROOT),
            rrt.CheckSpec("ok_2", "portable", [sys.executable, "-c", "print('b')"], ROOT),
        ]
        summary = rrt.run_checks(checks)
        self.assertEqual(summary["passed"], 2)
        self.assertEqual(summary["failed"], 0)
        self.assertTrue(summary["checks_passed"])
        self.assertFalse(summary["promotion_allowed"])
        self.assertIn("packaged_desktop", summary["missing_checks"])

    def test_missing_program_and_empty_run_fail(self):
        summary = rrt.run_checks([rrt.CheckSpec("missing", "portable", [str(ROOT / "absent-225.exe")], ROOT)])
        self.assertEqual(summary["failed"], 1)
        self.assertFalse(summary["checks_passed"])
        self.assertFalse(rrt.run_checks([])["checks_passed"])

    def test_all_cannot_silently_skip_unsupported_tiers(self):
        with mock.patch.object(rrt, "build_default_checks", return_value=[
            rrt.CheckSpec("ok", "portable", [sys.executable, "-c", "pass"], ROOT)
        ]):
            self.assertEqual(rrt.main(["--tier", "portable"]), 0)
            self.assertEqual(rrt.main(["--tier", "all"]), 1)

    def test_empty_ctest_discovery_is_an_error(self):
        specs = rrt.build_default_checks(ROOT, "portable", ROOT / "build", None)
        ctest = next(c for c in specs if c.name == "portable_ctest_suite")
        self.assertIn("--no-tests=error", ctest.command)


if __name__ == "__main__":
    unittest.main()
