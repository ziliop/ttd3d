"""Unit tests for tools/generate_parity_audit_summary.py (#227 / I06)."""

from __future__ import annotations

import pathlib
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
        self.assertGreaterEqual(summary["non_command_total"], 30)
        self.assertEqual(summary["unowned_commands"], [])
        self.assertEqual(summary["unowned_non_command"], [])
        # Parity must not be claimed while any row remains unverified
        self.assertFalse(summary["full_parity_achieved"])


if __name__ == "__main__":
    unittest.main()
