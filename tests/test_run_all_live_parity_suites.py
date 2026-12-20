#!/usr/bin/env python3
"""Offline safety and matrix tests for tools/run_all_live_parity_suites.py."""

from __future__ import annotations

import ast
import importlib.util
import pathlib
import subprocess
import sys
import unittest
from types import SimpleNamespace

REPO_ROOT = pathlib.Path(__file__).resolve().parents[1]
RUNNER_PATH = REPO_ROOT / "tools" / "run_all_live_parity_suites.py"


def _load_runner():
    spec = importlib.util.spec_from_file_location("run_all_live_parity_under_test", RUNNER_PATH)
    if spec is None or spec.loader is None:
        raise RuntimeError(f"Could not load {RUNNER_PATH}")
    mod = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = mod
    spec.loader.exec_module(mod)
    return mod


if sys.platform != "win32":
    raise unittest.SkipTest("Win32 path semantics")

runner_mod = _load_runner()


class RunAllLiveParitySuitesTests(unittest.TestCase):
    def test_no_assert_statements_in_runner(self) -> None:
        tree = ast.parse(RUNNER_PATH.read_text(encoding="utf-8"), filename=str(RUNNER_PATH))
        asserts = [node.lineno for node in ast.walk(tree) if isinstance(node, ast.Assert)]
        self.assertEqual(asserts, [])

    def test_all_default_suites_exist_and_zero_asserts_pass(self) -> None:
        for spec in runner_mod.DEFAULT_SUITES:
            p = REPO_ROOT / spec.rel_path
            self.assertTrue(p.is_file(), f"Missing suite {p}")
            if spec.require_no_asserts:
                runner_mod.check_no_asserts(p)

    def test_rejects_non_canonical_exe_and_stray_procs(self) -> None:
        with self.assertRaises(runner_mod.RunnerSafetyError):
            runner_mod.validate_executable_path(r"C:\wrong\openttd.exe", require_exists=False)
        with self.assertRaises(runner_mod.RunnerSafetyError):
            runner_mod.run_all_suites(
                REPO_ROOT,
                runner_mod.FIXED_OPENTTD_EXE,
                require_exe_exists=False,
                stray_counter=lambda: 1,
            )

    def test_mock_matrix_reports_exact_pass_and_fail_counts(self) -> None:
        calls: list[list[str]] = []

        def fake_run(cmd, **_kwargs):
            calls.append(cmd)
            rc = 1 if any("test_ship_air_loops.py" in a for a in cmd) and "-O" in cmd else 0
            return SimpleNamespace(returncode=rc, stdout="", stderr="")

        report = runner_mod.run_all_suites(
            REPO_ROOT,
            runner_mod.FIXED_OPENTTD_EXE,
            require_exe_exists=False,
            runner=fake_run,
            stray_counter=lambda: 0,
            log=lambda _: None,
        )
        self.assertEqual(report["total"], len(runner_mod.DEFAULT_SUITES) * 2)
        self.assertEqual(report["failed"], 1)
        self.assertFalse(report["all_passed"])

    def test_safety_enforced_under_python_dash_O(self) -> None:
        script = f"""
import importlib.util, sys
if __debug__:
    raise SystemExit("Expected -O")
s = importlib.util.spec_from_file_location("r", {str(RUNNER_PATH)!r})
m = importlib.util.module_from_spec(s)
sys.modules[s.name] = m
s.loader.exec_module(m)
try:
    m.validate_executable_path("bad", require_exists=False)
except m.RunnerSafetyError:
    print("OPT_OK")
else:
    raise SystemExit(2)
"""
        proc = subprocess.run(
            [sys.executable, "-B", "-O", "-c", script],
            capture_output=True,
            text=True,
            check=False,
        )
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertIn("OPT_OK", proc.stdout)


if __name__ == "__main__":
    unittest.main()
