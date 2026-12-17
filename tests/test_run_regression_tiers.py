"""Unit tests for tools/run_regression_tiers.py (#225 / I04)."""

from __future__ import annotations

import json
import pathlib
import tempfile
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




COMMIT = "0123456789abcdef0123456789abcdef01234567"


def _write_report(directory, name, commit=COMMIT, protocol=170, passed=True):
    path = pathlib.Path(directory) / f"{name}.json"
    path.write_text(json.dumps({
        "name": name,
        "source_commit": commit,
        "bridge_protocol": protocol,
        "passed": passed,
    }), encoding="utf-8")
    return path


def _full_evidence(directory, commit=COMMIT, protocol=170):
    records = []
    for gate in rrt.REQUIRED_GATES:
        if gate == "packaged_desktop":
            continue
        path = _write_report(directory, gate, commit, protocol)
        records.append({
            "name": gate,
            "status": "passed",
            "artifact": str(path),
            "sha256": rrt._sha256_file(path),
        })
    package = pathlib.Path(directory) / f"package-{len(list(pathlib.Path(directory).iterdir()))}"
    package.mkdir()
    payload = package / "Ttd3dGame.exe"
    payload.write_bytes(b"fixture")
    digest = rrt._sha256_file(payload)
    manifest = {
        "nativeProtocol": protocol,
        "source_commit": commit,
        "artifacts": [{"path": "Ttd3dGame.exe", "sha256": digest}],
    }
    manifest_path = package / "TTD3D-package-manifest.json"
    manifest_path.write_text(json.dumps(manifest), encoding="utf-8")
    records.append({
        "name": "packaged_desktop",
        "status": "passed",
        "artifact": str(package),
        "sha256": rrt._sha256_file(manifest_path),
    })
    return records


class QualificationTests(unittest.TestCase):
    def test_partial_tier_pass_is_not_qualification(self):
        checks = [rrt.CheckSpec("ok", "portable", [sys.executable, "-c", "print(1)"], ROOT)]
        summary = rrt.run_checks(checks)
        self.assertTrue(summary["checks_passed"])
        result = rrt.evaluate_qualification(COMMIT, 170, None)
        self.assertFalse(result["promotion_allowed"])
        self.assertIn("integrated_candidate_evidence_required", result["promotion_blockers"])

    def test_status_string_alone_does_not_qualify(self):
        evidence = [{"name": g, "status": "passed", "source_commit": COMMIT, "bridge_protocol": 170}
                    for g in rrt.REQUIRED_GATES]
        result = rrt.evaluate_qualification(COMMIT, 170, evidence)
        self.assertFalse(result["promotion_allowed"])
        self.assertTrue(any("missing_artifact_reference" in b for b in result["promotion_blockers"]))

    def test_omitted_skipped_failed_and_timeout_block(self):
        with tempfile.TemporaryDirectory() as tmp:
            evidence = _full_evidence(tmp)
            omitted = [r for r in evidence if r["name"] != "packaged_desktop"]
            self.assertFalse(rrt.evaluate_qualification(COMMIT, 170, omitted)["promotion_allowed"])
            skipped = _full_evidence(tmp)
            skipped[0]["status"] = "skipped"
            self.assertFalse(rrt.evaluate_qualification(COMMIT, 170, skipped)["promotion_allowed"])
            failed = _full_evidence(tmp)
            failed[1]["status"] = "failed"
            self.assertFalse(rrt.evaluate_qualification(COMMIT, 170, failed)["promotion_allowed"])
            timed = _full_evidence(tmp)
            timed[2]["status"] = "timed_out"
            self.assertFalse(rrt.evaluate_qualification(COMMIT, 170, timed)["promotion_allowed"])

    def test_malformed_protocol_and_commit_block(self):
        self.assertFalse(rrt.valid_protocol(True))
        self.assertFalse(rrt.valid_protocol(1.0))
        self.assertFalse(rrt.valid_protocol(0))
        self.assertFalse(rrt.evaluate_qualification(COMMIT, True, None)["promotion_allowed"])
        self.assertFalse(rrt.evaluate_qualification("abc", 170, None)["promotion_allowed"])

    def test_matching_artifacts_qualify(self):
        with tempfile.TemporaryDirectory() as tmp:
            result = rrt.evaluate_qualification(COMMIT, 170, _full_evidence(tmp))
            self.assertEqual(result["promotion_blockers"], [])
            self.assertTrue(result["promotion_allowed"])

    def test_mutated_content_wrong_hash_and_missing_artifact_block(self):
        with tempfile.TemporaryDirectory() as tmp:
            evidence = _full_evidence(tmp)
            target = pathlib.Path(evidence[0]["artifact"])
            target.write_text(target.read_text(encoding="utf-8") + " ", encoding="utf-8")
            mutated = rrt.evaluate_qualification(COMMIT, 170, evidence)
            self.assertFalse(mutated["promotion_allowed"])
            self.assertTrue(any("hash_mismatch" in b for b in mutated["promotion_blockers"]))
            evidence = _full_evidence(tmp)
            evidence[0]["sha256"] = "0" * 64
            wrong = rrt.evaluate_qualification(COMMIT, 170, evidence)
            self.assertFalse(wrong["promotion_allowed"])
            missing = _full_evidence(tmp)
            pathlib.Path(missing[0]["artifact"]).unlink()
            gone = rrt.evaluate_qualification(COMMIT, 170, missing)
            self.assertFalse(gone["promotion_allowed"])
            self.assertTrue(any("missing_artifact" in b for b in gone["promotion_blockers"]))

    def test_mismatched_identity_and_dirty_tree_block(self):
        with tempfile.TemporaryDirectory() as tmp:
            other = _full_evidence(tmp, commit="f" * 40)
            result = rrt.evaluate_qualification(COMMIT, 170, other)
            self.assertFalse(result["promotion_allowed"])
            dirty = rrt.evaluate_qualification(COMMIT, 170, _full_evidence(tmp), dirty=True)
            self.assertFalse(dirty["promotion_allowed"])
            self.assertIn("tracked_source_changed", dirty["promotion_blockers"])

    def test_cli_missing_inputs_and_no_evidence_block_promotion(self):
        with mock.patch.object(rrt, "tracked_source_dirty", return_value=False):
            code = rrt.main(["--tier", "portable"])
        self.assertEqual(code, 0)
        with mock.patch.object(rrt, "tracked_source_dirty", return_value=False), \
             mock.patch.object(rrt, "build_default_checks", return_value=[]):
            code = rrt.main(["--tier", "all"])
        self.assertEqual(code, 1)

    def test_cli_dirty_checkout_runs_and_blocks_promotion(self):
        with mock.patch.object(rrt, "tracked_source_dirty", return_value=True), \
             mock.patch.object(rrt, "build_default_checks", return_value=[
                 rrt.CheckSpec("ok", "portable", [sys.executable, "-c", "print(1)"], ROOT)
             ]):
            code = rrt.main(["--tier", "portable"])
        self.assertEqual(code, 0)


if __name__ == "__main__":
    unittest.main()
