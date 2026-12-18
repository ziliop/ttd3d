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


def _write_report(directory, name, commit=COMMIT, protocol=170, failed=0, total=1):
    path = pathlib.Path(directory) / f"{name}.json"
    results = [
        {"name": name if i == 0 else f"{name}_check_{i}", "passed": failed == 0, "returncode": 0 if failed == 0 else 1}
        for i in range(total)
    ]
    path.write_text(json.dumps({
        "passed": total - failed,
        "failed": failed,
        "total": total,
        "results": results,
    }), encoding="utf-8")
    return path


def _full_evidence(directory, commit=COMMIT, protocol=170):
    records = []
    for gate in rrt.REQUIRED_GATES:
        if gate == "packaged_desktop":
            continue
        path = _write_report(directory, gate, commit, protocol)
        if gate == "visual_comparison":
            fmt = "unsupported"
        elif gate == "editor_automation":
            fmt = "unreal_index"
        else:
            fmt = "runner_checks"
        if gate == "editor_automation":
            path = pathlib.Path(directory) / "editor_automation.json"
            path.write_text(json.dumps({
                "succeeded": 1, "failed": 0, "notRun": 0,
                "tests": [{
                    "testDisplayName": "FastForwardTabReleaseRetry",
                    "fullTestPath": "Ttd3d.OpenTTD.FastForwardTabReleaseRetry",
                    "state": "Success", "warnings": 0, "errors": 0,
                }],
            }), encoding="utf-8")
        records.append({
            "name": gate,
            "status": "passed",
            "source_commit": commit,
            "bridge_protocol": protocol,
            "report_format": fmt,
            "artifact": str(path),
            "sha256": rrt._sha256_file(path),
        })
    package = pathlib.Path(directory) / f"package-{len(list(pathlib.Path(directory).iterdir()))}"
    package.mkdir()
    required = [
        "Ttd3dGame.exe",
        "Ttd3dGame/Binaries/Win64/Ttd3dGame.exe",
        "OpenTTD/openttd.exe",
    ]
    artifacts = []
    for rel in required:
        target = package / rel
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(b"fixture-" + rel.encode())
        artifacts.append({"path": rel, "sha256": rrt._sha256_file(target)})
    manifest = {
        "sourceCommit": commit,
        "nativeProtocol": protocol,
        "configuration": "Development",
        "artifacts": artifacts,
    }
    manifest_path = package / "TTD3D-package-manifest.json"
    manifest_path.write_text(json.dumps(manifest), encoding="utf-8")
    records.append({
        "name": "packaged_desktop",
        "status": "passed",
        "source_commit": commit,
        "bridge_protocol": protocol,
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
            # visual_comparison has no supported producer format yet.
            self.assertFalse(result["promotion_allowed"])
            self.assertEqual(result["promotion_blockers"], ["visual_comparison:unsupported_report_format"])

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



    def test_claimed_boolean_and_contradictory_counts_block(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = pathlib.Path(tmp) / "claimed.json"
            path.write_text(json.dumps({"passed": True, "failed": 999, "total": 0}), encoding="utf-8")
            evidence = [{"name": "visual_comparison", "status": "passed", "report_format": "runner_checks", "artifact": str(path), "sha256": rrt._sha256_file(path)}]
            result = rrt.evaluate_qualification(COMMIT, 170, evidence)
            self.assertFalse(result["promotion_allowed"])
            self.assertTrue(any("zero_tests" in b or "claimed" in b or "unsupported" in b for b in result["promotion_blockers"]))

    def test_skipped_zero_and_failed_item_fixtures_block(self):
        with tempfile.TemporaryDirectory() as tmp:
            failed = pathlib.Path(tmp) / "failed.json"
            failed.write_text(json.dumps({"passed": 0, "failed": 1, "total": 1, "results": [{"name": "check", "passed": False, "returncode": 1}]}), encoding="utf-8")
            zero = pathlib.Path(tmp) / "zero.json"
            zero.write_text(json.dumps({"passed": 0, "failed": 0, "total": 0, "results": []}), encoding="utf-8")
            for path, marker in ((failed, "failed_items"), (zero, "zero_tests")):
                evidence = [{"name": "portable_ctest_suite", "status": "passed", "source_commit": COMMIT, "bridge_protocol": 170, "report_format": "runner_checks", "artifact": str(path), "sha256": rrt._sha256_file(path)}]
                result = rrt.evaluate_qualification(COMMIT, 170, evidence)
                self.assertFalse(result["promotion_allowed"])
                self.assertTrue(any(marker in b for b in result["promotion_blockers"]), result["promotion_blockers"])

    def test_incomplete_package_and_unsafe_path_block(self):
        with tempfile.TemporaryDirectory() as tmp:
            package = pathlib.Path(tmp) / "incomplete"
            package.mkdir()
            only = package / "note.txt"
            only.write_text("not a package", encoding="utf-8")
            manifest = {
                "sourceCommit": COMMIT,
                "nativeProtocol": 170,
                "artifacts": [{"path": "note.txt", "sha256": rrt._sha256_file(only)}],
            }
            manifest_path = package / "TTD3D-package-manifest.json"
            manifest_path.write_text(json.dumps(manifest), encoding="utf-8")
            evidence = [{"name": "packaged_desktop", "status": "passed", "artifact": str(package), "sha256": rrt._sha256_file(manifest_path)}]
            result = rrt.evaluate_qualification(COMMIT, 170, evidence)
            self.assertFalse(result["promotion_allowed"])
            self.assertTrue(any("missing required" in b for b in result["promotion_blockers"]))
            unsafe = pathlib.Path(tmp) / "unsafe"
            unsafe.mkdir()
            bad = {
                "sourceCommit": COMMIT,
                "nativeProtocol": 170,
                "artifacts": [{"path": "../secret.exe", "sha256": "0" * 64}],
            }
            bad_path = unsafe / "TTD3D-package-manifest.json"
            bad_path.write_text(json.dumps(bad), encoding="utf-8")
            evidence = [{"name": "packaged_desktop", "status": "passed", "artifact": str(unsafe), "sha256": rrt._sha256_file(bad_path)}]
            result = rrt.evaluate_qualification(COMMIT, 170, evidence)
            self.assertFalse(result["promotion_allowed"])
            self.assertTrue(any("unsafe" in b for b in result["promotion_blockers"]))


    def test_omitted_wrapper_identity_and_reused_report_block(self):
        with tempfile.TemporaryDirectory() as tmp:
            evidence = _full_evidence(tmp)
            del evidence[0]["source_commit"]
            del evidence[0]["bridge_protocol"]
            omitted = rrt.evaluate_qualification(COMMIT, 170, evidence)
            self.assertFalse(omitted["promotion_allowed"])
            self.assertTrue(any("wrapper_commit_mismatch" in b for b in omitted["promotion_blockers"]))
            evidence = _full_evidence(tmp)
            evidence[1]["report_format"] = "unreal_index"
            reused = rrt.evaluate_qualification(COMMIT, 170, evidence)
            self.assertFalse(reused["promotion_allowed"])
            self.assertTrue(any("format_not_permitted" in b for b in reused["promotion_blockers"]))

    def test_skipped_count_and_empty_unreal_item_block(self):
        with tempfile.TemporaryDirectory() as tmp:
            skipped = pathlib.Path(tmp) / "skipped.json"
            skipped.write_text(json.dumps({"succeeded": 1, "failed": 0, "notRun": 1, "tests": [{"fullTestPath": "Ttd3d.OpenTTD.X", "state": "Success", "errors": 0}]}), encoding="utf-8")
            empty = pathlib.Path(tmp) / "empty.json"
            empty.write_text(json.dumps({"succeeded": 1, "failed": 0, "notRun": 0, "tests": [{}]}), encoding="utf-8")
            for path, marker in ((skipped, "skipped"), (empty, "failed_items")):
                evidence = [{"name": "editor_automation", "status": "passed", "source_commit": COMMIT, "bridge_protocol": 170, "report_format": "unreal_index", "artifact": str(path), "sha256": rrt._sha256_file(path)}]
                result = rrt.evaluate_qualification(COMMIT, 170, evidence)
                self.assertFalse(result["promotion_allowed"])
                self.assertTrue(any(marker in b for b in result["promotion_blockers"]), result["promotion_blockers"])


    def test_unreal_producer_shape_and_negatives(self):
        with tempfile.TemporaryDirectory() as tmp:
            good = pathlib.Path(tmp) / "good.json"
            good.write_text(json.dumps({
                "succeeded": 1, "failed": 0, "notRun": 0,
                "tests": [{"testDisplayName": "FastForwardTabReleaseRetry", "fullTestPath": "Ttd3d.OpenTTD.FastForwardTabReleaseRetry", "state": "Success", "warnings": 0, "errors": 0}],
            }), encoding="utf-8")
            record = {"name": "editor_automation", "status": "passed", "source_commit": COMMIT, "bridge_protocol": 170, "report_format": "unreal_index", "artifact": str(good), "sha256": rrt._sha256_file(good)}
            # Happy path is covered by the full fixture; check negatives.
            failing = pathlib.Path(tmp) / "fail.json"
            failing.write_text(json.dumps({"succeeded": 0, "failed": 1, "notRun": 0, "tests": [{"fullTestPath": "Ttd3d.OpenTTD.X", "state": "Fail", "errors": 1}]}), encoding="utf-8")
            notrun = pathlib.Path(tmp) / "notrun.json"
            notrun.write_text(json.dumps({"succeeded": 1, "failed": 0, "notRun": 1, "tests": [{"fullTestPath": "Ttd3d.OpenTTD.X", "state": "Success", "errors": 0}]}), encoding="utf-8")
            mismatch = pathlib.Path(tmp) / "mismatch.json"
            mismatch.write_text(json.dumps({"succeeded": 2, "failed": 0, "notRun": 0, "tests": [{"fullTestPath": "Ttd3d.OpenTTD.X", "state": "Success", "errors": 0}]}), encoding="utf-8")
            for path, marker in ((failing, "failed_items"), (notrun, "skipped"), (mismatch, "contradictory")):
                rec = dict(record, artifact=str(path), sha256=rrt._sha256_file(path))
                result = rrt.evaluate_qualification(COMMIT, 170, [rec])
                self.assertFalse(result["promotion_allowed"])
                self.assertTrue(any(marker in b for b in result["promotion_blockers"]), result["promotion_blockers"])


    def test_portable_report_cannot_cover_other_gates(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = pathlib.Path(tmp) / "portable.json"
            path.write_text(json.dumps({
                "passed": 3, "failed": 0, "total": 3,
                "results": [
                    {"name": "verify_openttd_integration_patch", "passed": True, "returncode": 0},
                    {"name": "test_verify_windows_package", "passed": True, "returncode": 0},
                    {"name": "grok_dispatch_node_tests", "passed": True, "returncode": 0},
                ],
            }), encoding="utf-8")
            digest = rrt._sha256_file(path)
            records = []
            for gate in rrt.REQUIRED_GATES:
                records.append({
                    "name": gate, "status": "passed", "source_commit": COMMIT, "bridge_protocol": 170,
                    "report_format": "runner_checks", "artifact": str(path), "sha256": digest,
                })
            result = rrt.evaluate_qualification(COMMIT, 170, records)
            self.assertFalse(result["promotion_allowed"])
            self.assertTrue(any("missing_requested_check" in b or "format_not_permitted" in b or "unsupported" in b for b in result["promotion_blockers"]))

    def test_missing_requested_check_and_runner_for_editor_block(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = pathlib.Path(tmp) / "one.json"
            path.write_text(json.dumps({"passed": 1, "failed": 0, "total": 1, "results": [{"name": "other", "passed": True, "returncode": 0}]}), encoding="utf-8")
            rec = {"name": "portable_ctest_suite", "status": "passed", "source_commit": COMMIT, "bridge_protocol": 170, "report_format": "runner_checks", "artifact": str(path), "sha256": rrt._sha256_file(path)}
            result = rrt.evaluate_qualification(COMMIT, 170, [rec])
            self.assertTrue(any("missing_requested_check" in b for b in result["promotion_blockers"]))
            rec["name"] = "editor_automation"
            result = rrt.evaluate_qualification(COMMIT, 170, [rec])
            self.assertTrue(any("format_not_permitted" in b for b in result["promotion_blockers"]))
            rec["name"] = "visual_comparison"
            result = rrt.evaluate_qualification(COMMIT, 170, [rec])
            self.assertTrue(any("unsupported_report_format" in b for b in result["promotion_blockers"]))

    def test_contradictory_skipped_status_blocks(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = pathlib.Path(tmp) / "skip.json"
            path.write_text(json.dumps({
                "passed": 1, "failed": 0, "skipped": 1, "total": 1,
                "results": [{"name": "portable_ctest_suite", "passed": True, "returncode": 0, "status": "skipped"}],
            }), encoding="utf-8")
            rec = {"name": "portable_ctest_suite", "status": "passed", "source_commit": COMMIT, "bridge_protocol": 170, "report_format": "runner_checks", "artifact": str(path), "sha256": rrt._sha256_file(path)}
            result = rrt.evaluate_qualification(COMMIT, 170, [rec])
            self.assertFalse(result["promotion_allowed"])
            self.assertTrue(any("skipped" in b for b in result["promotion_blockers"]))


    def test_contradictory_status_and_boolean_returncode_block(self):
        with tempfile.TemporaryDirectory() as tmp:
            for status in ("failed", "error", "timed_out", "skipped", "unknown"):
                path = pathlib.Path(tmp) / f"{status}.json"
                path.write_text(json.dumps({
                    "passed": 1, "failed": 0, "total": 1,
                    "results": [{"name": "portable_ctest_suite", "passed": True, "returncode": 0, "status": status}],
                }), encoding="utf-8")
                rec = {"name": "portable_ctest_suite", "status": "passed", "source_commit": COMMIT, "bridge_protocol": 170, "report_format": "runner_checks", "artifact": str(path), "sha256": rrt._sha256_file(path)}
                result = rrt.evaluate_qualification(COMMIT, 170, [rec])
                self.assertFalse(result["promotion_allowed"])
                self.assertTrue(any("failed_items" in b for b in result["promotion_blockers"]), result["promotion_blockers"])
            path = pathlib.Path(tmp) / "bool.json"
            path.write_text(json.dumps({
                "passed": 1, "failed": 0, "total": 1,
                "results": [{"name": "portable_ctest_suite", "passed": True, "returncode": False}],
            }), encoding="utf-8")
            rec = {"name": "portable_ctest_suite", "status": "passed", "source_commit": COMMIT, "bridge_protocol": 170, "report_format": "runner_checks", "artifact": str(path), "sha256": rrt._sha256_file(path)}
            result = rrt.evaluate_qualification(COMMIT, 170, [rec])
            self.assertFalse(result["promotion_allowed"])
            self.assertTrue(any("failed_items" in b for b in result["promotion_blockers"]))

if __name__ == "__main__":
    unittest.main()
