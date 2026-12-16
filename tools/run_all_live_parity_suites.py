"""Unified sequential runner for all TTD3D private-IPC live parity suites (#225/#227)."""

from __future__ import annotations

import argparse
import ast
from dataclasses import dataclass
import json
import os
import pathlib
import subprocess
import sys
import time
from typing import Any, Callable

FIXED_OPENTTD_EXE = pathlib.Path(r"D:\Projects\ttd3d\dist\Windows\OpenTTD\openttd.exe")


@dataclass(frozen=True)
class SuiteSpec:
    name: str
    rel_path: str
    args_builder: Callable[[pathlib.Path], list[str]]
    require_no_asserts: bool = True


DEFAULT_SUITES: tuple[SuiteSpec, ...] = (
    SuiteSpec("gate2_rail_loop", "tools/test_playable_rail_loop.py", lambda exe: [str(exe)]),
    SuiteSpec("gate3_road_tram_loop", "tools/test_multimodal_transport_loop.py", lambda exe: [str(exe)]),
    SuiteSpec("gate3_ship_air_loop", "tools/test_ship_air_loops.py", lambda exe: [str(exe)]),
    SuiteSpec(
        "parity_p169_commands",
        "tools/test_parity_p169_commands.py",
        lambda exe: ["--mode", "all", "--openttd-exe", str(exe)],
    ),
    SuiteSpec(
        "service_acceptance_regressions",
        "tools/test_service_acceptance_regressions.py",
        lambda exe: [str(exe)],
    ),
    SuiteSpec(
        "extended_parity_regressions",
        "tools/test_extended_parity_regressions.py",
        lambda exe: [str(exe)],
    ),
    SuiteSpec(
        "multiplayer_and_editor_regressions",
        "tools/test_multiplayer_and_editor_regressions.py",
        lambda exe: [str(exe)],
    ),
    SuiteSpec(
        "bridge_smoke_v169",
        "tools/ttd3d_bridge_smoke.py",
        lambda exe: [str(exe)],
        require_no_asserts=False,
    ),
)


class RunnerSafetyError(RuntimeError):
    """Raised when executable path, AST safety, or stray-process checks fail."""


def _norm_windows_path(path: pathlib.Path) -> str:
    return os.path.normcase(os.path.abspath(str(path)))


def validate_executable_path(
    exe_arg: str | pathlib.Path,
    *,
    expected_exe: pathlib.Path = FIXED_OPENTTD_EXE,
    require_exists: bool = True,
) -> pathlib.Path:
    if not isinstance(exe_arg, (str, pathlib.Path)) or not str(exe_arg).strip():
        raise RunnerSafetyError("Executable path must be a non-empty path")
    raw = pathlib.Path(exe_arg)
    if not raw.is_absolute():
        raise RunnerSafetyError(f"Refusing relative executable path {str(exe_arg)!r}")
    if _norm_windows_path(raw) != _norm_windows_path(expected_exe):
        raise RunnerSafetyError(f"Refusing non-canonical path {str(exe_arg)!r}; required {expected_exe}")
    if _norm_windows_path(raw.resolve(strict=False)) != _norm_windows_path(
        expected_exe.resolve(strict=False)
    ):
        raise RunnerSafetyError(f"Refusing redirected path {str(exe_arg)!r}; required {expected_exe}")
    if require_exists:
        if raw.is_symlink():
            raise RunnerSafetyError(f"Refusing symlink executable: {raw}")
        if not raw.is_file():
            raise FileNotFoundError(f"openttd.exe not found: {raw}")
    return expected_exe


def check_no_asserts(script_path: pathlib.Path) -> None:
    tree = ast.parse(script_path.read_text(encoding="utf-8"), filename=str(script_path))
    lines = [node.lineno for node in ast.walk(tree) if isinstance(node, ast.Assert)]
    if lines:
        raise RunnerSafetyError(f"{script_path} contains forbidden assert statements at lines {lines}")


def count_stray_processes() -> int:
    if sys.platform != "win32":
        return 0
    proc = subprocess.run(
        ["powershell", "-NoProfile", "-Command", "@(Get-Process openttd, Ttd3dGame -ErrorAction SilentlyContinue).Count"],
        capture_output=True,
        text=True,
        check=False,
    )
    text = (proc.stdout or "").strip()
    return int(text) if text.isdigit() else 0


def run_all_suites(
    repo_root: pathlib.Path,
    exe_arg: str | pathlib.Path,
    *,
    suites: tuple[SuiteSpec, ...] = DEFAULT_SUITES,
    python_modes: tuple[tuple[str, list[str]], ...] = (("normal", ["-B"]), ("opt", ["-B", "-O"])),
    require_exe_exists: bool = True,
    runner: Callable[..., Any] = subprocess.run,
    stray_counter: Callable[[], int] = count_stray_processes,
    clock: Callable[[], float] = time.monotonic,
    log: Callable[[str], None] = print,
) -> dict[str, Any]:
    exe = validate_executable_path(exe_arg, require_exists=require_exe_exists)
    if stray_counter() != 0:
        raise RunnerSafetyError("Refusing to start: stray openttd/Ttd3dGame processes detected")

    results: list[dict[str, Any]] = []
    all_passed = True

    for spec in suites:
        script_path = repo_root / spec.rel_path
        if not script_path.is_file():
            raise FileNotFoundError(f"Missing suite script: {script_path}")
        if spec.require_no_asserts:
            check_no_asserts(script_path)

    for mode_label, py_flags in python_modes:
        for spec in suites:
            script_path = repo_root / spec.rel_path
            cmd = [sys.executable, *py_flags, str(script_path), *spec.args_builder(exe)]
            t0 = clock()
            proc = runner(cmd, cwd=str(repo_root), capture_output=True, text=True, check=False)
            elapsed = round(clock() - t0, 2)
            stray = stray_counter()
            passed = int(proc.returncode) == 0 and stray == 0
            if not passed:
                all_passed = False
            entry = {
                "suite": spec.name,
                "mode": mode_label,
                "returncode": int(proc.returncode),
                "stray_procs": stray,
                "elapsed_s": elapsed,
                "passed": passed,
            }
            results.append(entry)
            status = "PASS" if passed else "FAIL"
            log(f"[{status}] {spec.name} ({mode_label}) rc={proc.returncode} stray={stray} ({elapsed}s)")

    return {
        "executable": str(exe),
        "total": len(results),
        "passed": sum(1 for r in results if r["passed"]),
        "failed": sum(1 for r in results if not r["passed"]),
        "all_passed": all_passed,
        "results": results,
    }


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("openttd_exe", nargs="?", default=str(FIXED_OPENTTD_EXE))
    parser.add_argument("--mode", choices=("normal", "opt", "both"), default="both")
    parser.add_argument("--json-report", type=pathlib.Path, default=None)
    args = parser.parse_args(argv)

    modes_map = {
        "normal": (("normal", ["-B"]),),
        "opt": (("opt", ["-B", "-O"]),),
        "both": (("normal", ["-B"]), ("opt", ["-B", "-O"])),
    }
    repo_root = pathlib.Path(__file__).resolve().parents[1]
    try:
        report = run_all_suites(repo_root, args.openttd_exe, python_modes=modes_map[args.mode])
    except (RunnerSafetyError, FileNotFoundError) as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 1
    if args.json_report is not None:
        args.json_report.write_text(json.dumps(report, indent=2), encoding="utf-8")
    print(f"SUMMARY: {report['passed']}/{report['total']} PASSED (failed={report['failed']})")
    return 0 if report["all_passed"] else 1


if __name__ == "__main__":
    sys.exit(main())
