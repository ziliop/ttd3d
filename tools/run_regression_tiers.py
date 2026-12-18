"""Tiered regression runner and fail-closed release qualification (#225 / #292).

A tier execution outcome (checks_passed) is not release qualification.
promotion_allowed is true only when every required gate has passed
evidence bound to this exact source commit and protocol. Missing,
skipped, failed, errored, timed-out, malformed, or mismatched evidence
blocks promotion. The default remains fail-closed.
"""

from __future__ import annotations

import argparse
import json
import hashlib
import pathlib
import re
import subprocess
import sys
import time
from dataclasses import dataclass

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import verify_windows_package


# Required release gates. A narrow tier success is not qualification.
REQUIRED_GATES = (
    "verify_openttd_integration_patch",
    "test_verify_windows_package",
    "grok_dispatch_node_tests",
    "portable_ctest_suite",
    "bridge_smoke_dedicated",
    "bridge_smoke_singleplayer",
    "editor_automation",
    "packaged_desktop",
    "visual_comparison",
)
PASSING_STATUS = "passed"
BLOCKING_STATUSES = {"failed", "skipped", "errored", "timed_out", "timeout"}


@dataclass
class CheckSpec:
    name: str
    tier: str
    command: list[str]
    cwd: pathlib.Path


def read_protocol_version(header: pathlib.Path) -> int:
    text = header.read_text(encoding="utf-8")
    m = re.search(r"constexpr\s+uint32_t\s+VERSION\s*=\s*(\d+)[uU]?\s*;", text)
    if not m:
        raise ValueError(f"Could not parse bridge VERSION from {header}")
    return int(m.group(1))


def read_git_head(root: pathlib.Path) -> str:
    return subprocess.check_output(["git", "-C", str(root), "rev-parse", "HEAD"], text=True).strip()


def run_checks(checks: list[CheckSpec]) -> dict:
    results = []
    passed = 0
    failed = 0
    for chk in checks:
        t0 = time.monotonic()
        try:
            proc = subprocess.run(
                chk.command, cwd=str(chk.cwd), capture_output=True,
                text=True, encoding="utf-8", errors="replace",
            )
        except OSError as exc:
            proc = subprocess.CompletedProcess(chk.command, 127, "", str(exc))
        elapsed = round(time.monotonic() - t0, 3)
        ok = proc.returncode == 0
        if ok:
            passed += 1
        else:
            failed += 1
        results.append({
            "name": chk.name,
            "tier": chk.tier,
            "returncode": proc.returncode,
            "passed": ok,
            "duration_seconds": elapsed,
            "stdout_tail": proc.stdout[-1000:],
            "stderr_tail": proc.stderr[-1000:],
        })
    # #225 requires every tier on the same candidate. A successful
    # selection (including all currently supported checks) is only a subset.
    missing = sorted(set(REQUIRED_GATES).difference(chk.name for chk in checks))
    return {
        "passed": passed,
        "failed": failed,
        "total": len(checks),
        "checks_passed": failed == 0 and bool(checks),
        "missing_checks": missing,
        # Check names and exit codes alone cannot attest package provenance.
        "promotion_allowed": False,
        "promotion_blockers": missing + ["integrated_candidate_evidence_required"],
        "results": results,
    }



def valid_commit(value) -> bool:
    return (
        isinstance(value, str)
        and len(value) == 40
        and all(c in "0123456789abcdef" for c in value)
    )


def valid_protocol(value) -> bool:
    # type() rejects bool (a subclass of int) and float.
    return type(value) is int and value > 0


def tracked_source_dirty(root: pathlib.Path) -> bool:
    try:
        status = subprocess.check_output(
            ["git", "-C", str(root), "status", "--porcelain", "--untracked-files=no"],
            text=True,
        )
    except (OSError, subprocess.CalledProcessError):
        return True
    return bool(status.strip())


def _sha256_file(path: pathlib.Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(1 << 20), b""):
            digest.update(chunk)
    return digest.hexdigest()


def evaluate_qualification(
    source_commit: str,
    protocol: int,
    evidence: list | None,
    *,
    artifact_root: pathlib.Path | None = None,
    dirty: bool = False,
) -> dict:
    """Fail-closed release qualification.

    A caller-written status string is not evidence. Each required gate needs
    an artifact that exists, whose content hash matches the record, and whose
    report or package manifest is bound to this exact full commit and a
    positive integer protocol. Missing, mutated, wrong-hash, mismatched, or
    dirty-tree cases block promotion. This function does not invent evidence.
    """
    blockers: list[str] = []
    if not valid_commit(source_commit):
        blockers.append("malformed_candidate_commit")
    if not valid_protocol(protocol):
        blockers.append("malformed_candidate_protocol")
    if dirty:
        blockers.append("tracked_source_changed")
    if evidence is None:
        blockers.append("integrated_candidate_evidence_required")
        evidence = []
    if not isinstance(evidence, list):
        blockers.append("malformed_evidence")
        evidence = []

    root = artifact_root or pathlib.Path(".")
    by_name: dict[str, dict] = {}
    for index, record in enumerate(evidence):
        if not isinstance(record, dict):
            blockers.append(f"malformed_evidence[{index}]")
            continue
        name = record.get("name")
        if not isinstance(name, str) or name not in REQUIRED_GATES:
            blockers.append(f"malformed_evidence[{index}].name")
            continue
        if name in by_name:
            blockers.append(f"duplicate_evidence:{name}")
        by_name[name] = record
        # Wrapper identity is mandatory for every gate, even when the report
        # itself has no internal identity. Status alone never qualifies.
        wrapper_commit = record.get("source_commit")
        wrapper_protocol = record.get("bridge_protocol")
        if not valid_commit(wrapper_commit) or wrapper_commit != source_commit:
            blockers.append(f"{name}:wrapper_commit_mismatch")
        if type(wrapper_protocol) is not int or wrapper_protocol != protocol:
            blockers.append(f"{name}:wrapper_protocol_mismatch")
        if record.get("status") != PASSING_STATUS:
            blockers.append(f"{name}:{record.get('status') or 'missing_status'}")
            continue
        artifact = record.get("artifact")
        expected_hash = record.get("sha256")
        if not isinstance(artifact, str) or not isinstance(expected_hash, str):
            blockers.append(f"{name}:missing_artifact_reference")
            continue
        path = pathlib.Path(artifact)
        if not path.is_absolute():
            path = root / path
        if not path.exists():
            blockers.append(f"{name}:missing_artifact")
            continue
        if name == "packaged_desktop":
            blockers.extend(_verify_package_evidence(path, source_commit, protocol, expected_hash))
            continue
        if not path.is_file():
            blockers.append(f"{name}:artifact_not_file")
            continue
        actual = _sha256_file(path)
        if actual != expected_hash:
            blockers.append(f"{name}:hash_mismatch")
            continue
        try:
            report = json.loads(path.read_text(encoding="utf-8"))
        except (OSError, UnicodeError, json.JSONDecodeError):
            blockers.append(f"{name}:malformed_report")
            continue
        if not isinstance(report, dict):
            blockers.append(f"{name}:malformed_report")
            continue
        blockers.extend(_adapt_gate_report(name, report, source_commit, protocol, record.get("report_format")))

    for gate in REQUIRED_GATES:
        if gate not in by_name:
            blockers.append(f"missing:{gate}")

    seen = set()
    unique = []
    for item in blockers:
        if item not in seen:
            seen.add(item)
            unique.append(item)
    return {
        "promotion_allowed": not unique,
        "promotion_blockers": unique,
        "required_gates": list(REQUIRED_GATES),
        "evidence_count": len(evidence) if isinstance(evidence, list) else 0,
    }


RUNNER_GATES = {
    "verify_openttd_integration_patch",
    "test_verify_windows_package",
    "grok_dispatch_node_tests",
    "portable_ctest_suite",
    "bridge_smoke_dedicated",
    "bridge_smoke_singleplayer",
}


def _adapt_gate_report(name: str, report: dict, source_commit: str, protocol: int, report_format) -> list[str]:
    """Select an adapter from the wrapper report_format.

    Producers do not emit a gate name on every item. Compatibility is
    explicit: unreal_index is permitted for editor_automation, runner_checks
    for the runner gates. Unsupported or mismatched combinations fail closed.
    """
    blockers: list[str] = []
    if "source_commit" in report and report.get("source_commit") != source_commit:
        blockers.append(f"{name}:source_commit_mismatch")
    if "bridge_protocol" in report:
        if type(report.get("bridge_protocol")) is not int or report.get("bridge_protocol") != protocol:
            blockers.append(f"{name}:protocol_mismatch")
    if name == "visual_comparison":
        return blockers + [f"{name}:unsupported_report_format"]
    if report_format == "unreal_index":
        if name != "editor_automation":
            return blockers + [f"{name}:format_not_permitted"]
        return blockers + _adapt_unreal_index(name, report)
    if report_format == "runner_checks":
        if name not in RUNNER_GATES:
            return blockers + [f"{name}:format_not_permitted"]
        return blockers + _adapt_runner_checks(name, report)
    blockers.append(f"{name}:unsupported_report_format")
    return blockers


def _adapt_runner_checks(name: str, report: dict) -> list[str]:
    """run_checks shape: integer counts and named results with passed/returncode."""
    failed = report.get("failed")
    total = report.get("total")
    passed = report.get("passed")
    if type(passed) is not int or type(failed) is not int or type(total) is not int:
        return [f"{name}:unsupported_report_format"]
    for key in ("skipped", "notRun", "not_run"):
        if key in report and type(report[key]) is not int:
            return [f"{name}:unsupported_report_format"]
        if type(report.get(key)) is int and report[key] != 0:
            return [f"{name}:skipped"]
    if failed != 0:
        return [f"{name}:failed_items"]
    if total <= 0 or passed <= 0:
        return [f"{name}:zero_tests"]
    if passed + failed != total:
        return [f"{name}:contradictory_counts"]
    results = report.get("results")
    if not isinstance(results, list) or len(results) != total:
        return [f"{name}:contradictory_counts"]
    found = False
    for item in results:
        if not isinstance(item, dict):
            return [f"{name}:failed_items"]
        if "status" in item:
            status = item.get("status")
            if not isinstance(status, str) or status.lower() not in ("passed", "success", "ok"):
                return [f"{name}:failed_items"]
        if item.get("passed") is not True or type(item.get("returncode")) is not int or item.get("returncode") != 0:
            return [f"{name}:failed_items"]
        if item.get("name") == name:
            found = True
    if not found:
        return [f"{name}:missing_requested_check"]
    return []


def _adapt_unreal_index(name: str, report: dict) -> list[str]:
    """Real Unreal automation index.json: succeeded/failed/notRun and test entries."""
    succeeded = report.get("succeeded")
    failed = report.get("failed")
    not_run = report.get("notRun")
    if type(succeeded) is not int or type(failed) is not int or type(not_run) is not int:
        return [f"{name}:unsupported_report_format"]
    if failed != 0:
        return [f"{name}:failed_items"]
    if succeeded <= 0:
        return [f"{name}:zero_tests"]
    if not_run != 0:
        return [f"{name}:skipped"]
    tests = report.get("tests")
    if not isinstance(tests, list) or len(tests) != succeeded:
        return [f"{name}:contradictory_counts"]
    for item in tests:
        if not isinstance(item, dict):
            return [f"{name}:failed_items"]
        path = item.get("fullTestPath")
        state = item.get("state")
        errors = item.get("errors")
        if not isinstance(path, str) or not path.strip():
            return [f"{name}:failed_items"]
        if state != "Success":
            return [f"{name}:failed_items"]
        if type(errors) is not int or errors != 0:
            return [f"{name}:failed_items"]
    return []


def _verify_package_evidence(package_dir: pathlib.Path, source_commit: str, protocol: int, expected_hash: str) -> list[str]:
    """Reuse verify_windows_package for required content, paths, duplicates and symlinks.

    The producer writes sourceCommit and nativeProtocol. A single hashed text
    file is not package evidence.
    """
    if not package_dir.is_dir():
        return ["packaged_desktop:missing_artifact"]
    manifest_path = package_dir / "TTD3D-package-manifest.json"
    if not manifest_path.is_file() or manifest_path.is_symlink():
        return ["packaged_desktop:manifest_missing"]
    if _sha256_file(manifest_path) != expected_hash:
        return ["packaged_desktop:hash_mismatch"]
    try:
        data = json.loads(manifest_path.read_text(encoding="utf-8"))
    except (OSError, UnicodeError, json.JSONDecodeError):
        return ["packaged_desktop:malformed_manifest"]
    if not isinstance(data, dict):
        return ["packaged_desktop:malformed_manifest"]
    # Producer schema: sourceCommit, not source_commit.
    if data.get("sourceCommit") != source_commit:
        return ["packaged_desktop:source_identity_mismatch"]
    if type(data.get("nativeProtocol")) is not int or data.get("nativeProtocol") != protocol:
        return ["packaged_desktop:protocol_mismatch"]
    errors = verify_windows_package.verify(package_dir, expected_protocol=protocol)
    return [f"packaged_desktop:{err}" for err in errors]



def build_default_checks(
    root: pathlib.Path,
    tier: str,
    build_dir: pathlib.Path | None,
    openttd_exe: pathlib.Path | None,
) -> list[CheckSpec]:
    checks: list[CheckSpec] = []
    if tier in ("portable", "all"):
        checks.append(CheckSpec(
            name="verify_openttd_integration_patch",
            tier="portable",
            command=[sys.executable, "tools/verify_openttd_integration_patch.py"],
            cwd=root,
        ))
        checks.append(CheckSpec(
            name="test_verify_windows_package",
            tier="portable",
            command=[sys.executable, "-m", "unittest", "tests/test_verify_windows_package.py", "-v"],
            cwd=root,
        ))
        checks.append(CheckSpec(
            name="grok_dispatch_node_tests",
            tier="portable",
            command=["node", "--test", ".github/scripts/grok-dispatch.test.js"],
            cwd=root,
        ))
        if build_dir is not None:
            checks.append(CheckSpec(
                name="portable_ctest_suite",
                tier="portable",
                command=["ctest", "--test-dir", str(build_dir), "--output-on-failure", "--no-tests=error"],
                cwd=root,
            ))
    if tier in ("native", "all") and openttd_exe is not None:
        checks.append(CheckSpec(
            name="bridge_smoke_dedicated",
            tier="native",
            command=[sys.executable, "tools/ttd3d_bridge_smoke.py", str(openttd_exe), "--mode", "dedicated"],
            cwd=root,
        ))
    return checks


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description="Run tiered TTD3D regression suites and emit fail-closed evidence JSON. "
        "A passing tier is not promotion. Qualification requires matching required-gate evidence."
    )
    parser.add_argument("--tier", choices=("portable", "native", "all"), default="portable")
    parser.add_argument("--build-dir", type=pathlib.Path, default=None)
    parser.add_argument("--openttd-exe", type=pathlib.Path, default=None)
    parser.add_argument("--report", type=pathlib.Path, default=None)
    parser.add_argument(
        "--evidence", type=pathlib.Path, default=None,
        help="JSON list of required-gate evidence records. Qualification stays false without a complete matching set.",
    )
    args = parser.parse_args(argv)

    root = pathlib.Path(__file__).resolve().parent.parent
    checks = build_default_checks(root, args.tier, args.build_dir, args.openttd_exe)
    summary = run_checks(checks)
    header = root / "src" / "ttd3d_bridge_protocol.h"
    source_commit = read_git_head(root)
    protocol = read_protocol_version(header)
    evidence = None
    if args.evidence is not None:
        try:
            evidence = json.loads(args.evidence.read_text(encoding="utf-8"))
        except (OSError, json.JSONDecodeError):
            evidence = "malformed"
    dirty = tracked_source_dirty(root)
    qualification = evaluate_qualification(
        source_commit, protocol, None if evidence == "malformed" else evidence,
        artifact_root=root, dirty=dirty,
    )
    if evidence == "malformed":
        qualification["promotion_blockers"] = ["malformed_evidence"] + qualification["promotion_blockers"]
        qualification["promotion_allowed"] = False
    # Executed failures also block, even if evidence claims otherwise.
    if summary["failed"]:
        qualification["promotion_allowed"] = False
        qualification["promotion_blockers"] = ["executed_check_failed"] + qualification["promotion_blockers"]
    report = {
        "source_commit": source_commit,
        "bridge_protocol": protocol,
        "protocol_sha256": hashlib.sha256(header.read_bytes()).hexdigest(),
        "tier": args.tier,
        **summary,
        "promotion_allowed": qualification["promotion_allowed"],
        "promotion_blockers": qualification["promotion_blockers"],
        "qualification": qualification,
    }
    if args.report is not None:
        args.report.parent.mkdir(parents=True, exist_ok=True)
        args.report.write_text(json.dumps(report, indent=2), encoding="utf-8")

    print(
        f"Regression tier={args.tier}: {report['passed']}/{report['total']} passed, "
        f"promotion_allowed={report['promotion_allowed']}"
    )
    if report["missing_checks"]:
        print("Outstanding checks: " + ", ".join(report["missing_checks"]))
    # An explicit all run is a release check. Subsets report their own result.
    return 0 if report["promotion_allowed" if args.tier == "all" else "checks_passed"] else 1


if __name__ == "__main__":
    sys.exit(main())
