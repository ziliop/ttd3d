"""Unit tests for tools/run_regression_tiers.py (#225 / I04)."""

from __future__ import annotations

import pathlib
import sys
import unittest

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

    def test_all_passing_checks_allow_promotion(self) -> None:
        checks = [
            rrt.CheckSpec("ok_1", "portable", [sys.executable, "-c", "print('a')"], ROOT),
            rrt.CheckSpec("ok_2", "portable", [sys.executable, "-c", "print('b')"], ROOT),
        ]
        summary = rrt.run_checks(checks)
        self.assertEqual(summary["passed"], 2)
        self.assertEqual(summary["failed"], 0)
        self.assertTrue(summary["promotion_allowed"])


if __name__ == "__main__":
    unittest.main()
