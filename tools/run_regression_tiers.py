"""Tiered regression runner and JSON evidence reporter (#225 / I04)."""

from __future__ import annotations

import argparse
import json
import pathlib
import re
import subprocess
import sys
import time
from dataclasses import dataclass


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
        proc = subprocess.run(
            chk.command,
            cwd=str(chk.cwd),
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
        )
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
    return {
        "passed": passed,
        "failed": failed,
        "total": len(checks),
        "promotion_allowed": failed == 0 and len(checks) > 0,
        "results": results,
    }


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
                command=["ctest", "--test-dir", str(build_dir), "--output-on-failure"],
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
    parser = argparse.ArgumentParser(description="Run tiered TTD3D regression suites and emit evidence JSON.")
    parser.add_argument("--tier", choices=("portable", "native", "all"), default="portable")
    parser.add_argument("--build-dir", type=pathlib.Path, default=None)
    parser.add_argument("--openttd-exe", type=pathlib.Path, default=None)
    parser.add_argument("--report", type=pathlib.Path, default=None)
    args = parser.parse_args(argv)

    root = pathlib.Path(__file__).resolve().parent.parent
    checks = build_default_checks(root, args.tier, args.build_dir, args.openttd_exe)
    summary = run_checks(checks)
    report = {
        "source_commit": read_git_head(root),
        "bridge_protocol": read_protocol_version(root / "src" / "ttd3d_bridge_protocol.h"),
        "tier": args.tier,
        **summary,
    }
    if args.report is not None:
        args.report.parent.mkdir(parents=True, exist_ok=True)
        args.report.write_text(json.dumps(report, indent=2), encoding="utf-8")

    print(
        f"Regression tier={args.tier}: {report['passed']}/{report['total']} passed, "
        f"promotion_allowed={report['promotion_allowed']}"
    )
    return 0 if report["promotion_allowed"] else 1


if __name__ == "__main__":
    sys.exit(main())
