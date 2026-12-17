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


def _full_evidence(commit="abc123", protocol=170, status="passed"):
    return [
        {"name": gate, "status": status, "source_commit": commit, "bridge_protocol": protocol}
        for gate in rrt.REQUIRED_GATES
    ]


class QualificationTests(unittest.TestCase):
    def test_partial_tier_pass_is_not_qualification(self):
        checks = [rrt.CheckSpec("ok", "portable", [sys.executable, "-c", "print(1)"], ROOT)]
        summary = rrt.run_checks(checks)
        self.assertTrue(summary["checks_passed"])
        result = rrt.evaluate_qualification("abc123", 170, None)
        self.assertFalse(result["promotion_allowed"])
        self.assertIn("integrated_candidate_evidence_required", result["promotion_blockers"])

    def test_omitted_and_skipped_checks_block(self):
        evidence = _full_evidence()
        evidence = [r for r in evidence if r["name"] != "packaged_desktop"]
        omitted = rrt.evaluate_qualification("abc123", 170, evidence)
        self.assertFalse(omitted["promotion_allowed"])
        self.assertIn("missing:packaged_desktop", omitted["promotion_blockers"])
        skipped = _full_evidence()
        skipped[0]["status"] = "skipped"
        result = rrt.evaluate_qualification("abc123", 170, skipped)
        self.assertFalse(result["promotion_allowed"])
        self.assertTrue(any(":skipped" in b for b in result["promotion_blockers"]))

    def test_failed_and_timed_out_checks_block(self):
        failed = _full_evidence()
        failed[1]["status"] = "failed"
        self.assertFalse(rrt.evaluate_qualification("abc123", 170, failed)["promotion_allowed"])
        timed = _full_evidence()
        timed[2]["status"] = "timed_out"
        self.assertFalse(rrt.evaluate_qualification("abc123", 170, timed)["promotion_allowed"])

    def test_malformed_evidence_blocks(self):
        self.assertFalse(rrt.evaluate_qualification("abc123", 170, "not-a-list")["promotion_allowed"])
        self.assertFalse(rrt.evaluate_qualification("abc123", 170, [{"status": "passed"}])["promotion_allowed"])
        self.assertFalse(rrt.evaluate_qualification("", 170, _full_evidence())["promotion_allowed"])

    def test_mismatched_commit_or_protocol_blocks(self):
        other = _full_evidence(commit="other", protocol=170)
        self.assertFalse(rrt.evaluate_qualification("abc123", 170, other)["promotion_allowed"])
        self.assertTrue(any("source_commit_mismatch" in b for b in
                            rrt.evaluate_qualification("abc123", 170, other)["promotion_blockers"]))
        wrong_proto = _full_evidence(protocol=169)
        result = rrt.evaluate_qualification("abc123", 170, wrong_proto)
        self.assertFalse(result["promotion_allowed"])
        self.assertTrue(any("protocol_mismatch" in b for b in result["promotion_blockers"]))

    def test_matching_required_gate_evidence_qualifies(self):
        result = rrt.evaluate_qualification("abc123", 170, _full_evidence())
        self.assertTrue(result["promotion_allowed"])
        self.assertEqual(result["promotion_blockers"], [])

    def test_broken_executed_check_blocks_even_with_evidence(self):
        checks = [rrt.CheckSpec("bad", "portable", [sys.executable, "-c", "import sys; sys.exit(2)"], ROOT)]
        summary = rrt.run_checks(checks)
        self.assertFalse(summary["checks_passed"])
        self.assertFalse(summary["promotion_allowed"])
