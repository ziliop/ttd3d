"""Unit tests for tools/generate_parity_audit_summary.py (#227 / I06)."""

from __future__ import annotations

import pathlib
import csv
import tempfile
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))

import generate_parity_audit_summary as gpas  # noqa: E402


class ParityAuditSummaryTests(unittest.TestCase):
    def test_repo_ledgers_have_zero_unowned_and_withhold_parity(self) -> None:
        summary = gpas.summarize_ledgers(
            ROOT / "Docs" / "COMMAND_COVERAGE_LEDGER.csv",
            ROOT / "Docs" / "NON_COMMAND_COVERAGE_LEDGER.csv",
        )
        self.assertEqual(summary["command_total"], 146)
        self.assertEqual(summary["command_named_requests"], 71)
        self.assertEqual(summary["command_missing_requests"], 64)
        self.assertEqual(summary["command_unverified_requests"], 11)
        self.assertEqual(summary["command_verified"], 0)
        self.assertGreaterEqual(summary["non_command_total"], 30)
        self.assertEqual(summary["unowned_commands"], [])
        self.assertEqual(summary["unowned_non_command"], [])
        # Parity must not be claimed while any row remains unverified
        self.assertFalse(summary["full_parity_achieved"])

    def test_validation_and_verified_rows_do_not_prove_parity(self) -> None:
        cmd = [dict(native_id=str(i), review_issue="1", verification_status="verified",
                    observed_request_kinds="Example") for i in range(146)]
        nc = [dict(workflow_id="NC01", review_issue="1", verification_status="verified")]
        with tempfile.TemporaryDirectory() as tmp:
            cp, np = pathlib.Path(tmp) / "cmd.csv", pathlib.Path(tmp) / "nc.csv"

            def write(path, rows, fields):
                with path.open("w", encoding="utf-8", newline="") as f:
                    writer = csv.DictWriter(f, fieldnames=fields)
                    writer.writeheader()
                    writer.writerows(rows)

            def summarize(commands, workflows):
                write(cp, commands, list(cmd[0]))
                write(np, workflows, list(nc[0]))
                return gpas.summarize_ledgers(cp, np)

            self.assertFalse(summarize(cmd, nc)["full_parity_achieved"])
            for bad_commands in (cmd[:-1], cmd + [cmd[0]],
                                 [dict(cmd[0], native_id="bad")] + cmd[1:]):
                with self.subTest(commands=bad_commands[-1]), self.assertRaises(ValueError):
                    summarize(bad_commands, nc)
            for bad_workflows in ([], nc + nc, [dict(nc[0], workflow_id="")]):
                with self.subTest(workflows=bad_workflows), self.assertRaises(ValueError):
                    summarize(cmd, bad_workflows)


if __name__ == "__main__":
    unittest.main()
