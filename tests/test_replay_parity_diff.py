"""Unit tests for tools/replay_parity_diff.py (#138 / A04)."""

from __future__ import annotations

import copy
import json
import pathlib
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))

import replay_parity_diff as rpd  # noqa: E402


def make_sample_trace() -> dict:
    return {
        "metadata": {
            "fixture_sha256": "3e7b67bf8929d36dbf336006287231daac1ac5417fadd3bb8be26743c4fa99ee",
            "seed": 13129393,
            "map_width": 1024,
            "map_height": 512,
            "start_date": "1980-01-01",
            "company_id": 0,
        },
        "steps": [
            {
                "action_id": "act-001-rail-line",
                "tick": 120,
                "date": "1980-01-03",
                "before_cash": 99808,
                "after_cash": 99148,
                "loan": 100000,
                "command_cost": 660,
                "error_code": 0,
                "ui_feedback": "",
                "entity_snapshot": {"track_tiles": 7, "vehicles": 0},
            },
            {
                "action_id": "act-002-duplicate-rail-reject",
                "tick": 145,
                "date": "1980-01-03",
                "before_cash": 99058,
                "after_cash": 99058,
                "loan": 100000,
                "command_cost": 0,
                "error_code": 4011,
                "ui_feedback": "Already built",
                "entity_snapshot": {"track_tiles": 8, "vehicles": 0},
            },
        ],
    }


class ReplayParityDiffTests(unittest.TestCase):
    def test_repeat_run_passes(self) -> None:
        base = make_sample_trace()
        repeat = copy.deepcopy(base)
        self.assertEqual(rpd.diff_traces(base, repeat), [])

        with tempfile.TemporaryDirectory() as tmp:
            p1 = pathlib.Path(tmp) / "classic.json"
            p2 = pathlib.Path(tmp) / "unreal.json"
            p1.write_text(json.dumps(base), encoding="utf-8")
            p2.write_text(json.dumps(repeat), encoding="utf-8")
            self.assertEqual(rpd.main([str(p1), str(p2)]), 0)

    def test_intentional_cost_and_cash_mismatch_fails(self) -> None:
        base = make_sample_trace()
        drifted = copy.deepcopy(base)
        drifted["steps"][0]["command_cost"] = 999
        drifted["steps"][0]["after_cash"] = 98809
        diffs = rpd.diff_traces(base, drifted)
        self.assertTrue(any("command_cost" in d for d in diffs))
        self.assertTrue(any("after_cash" in d for d in diffs))

        with tempfile.TemporaryDirectory() as tmp:
            p1 = pathlib.Path(tmp) / "classic.json"
            p2 = pathlib.Path(tmp) / "unreal.json"
            p1.write_text(json.dumps(base), encoding="utf-8")
            p2.write_text(json.dumps(drifted), encoding="utf-8")
            self.assertEqual(rpd.main([str(p1), str(p2)]), 1)

    def test_intentional_error_code_and_metadata_mismatch_fails(self) -> None:
        base = make_sample_trace()
        drifted = copy.deepcopy(base)
        drifted["metadata"]["seed"] = 999
        drifted["steps"][1]["error_code"] = 0
        diffs = rpd.diff_traces(base, drifted)
        self.assertTrue(any("metadata.seed" in d for d in diffs))
        self.assertTrue(any("error_code" in d for d in diffs))

    def test_malformed_trace_rejected(self) -> None:
        base = make_sample_trace()
        bad = {"metadata": {}, "steps": [{"action_id": "dup"}, {"action_id": "dup"}]}
        diffs = rpd.diff_traces(base, bad)
        self.assertTrue(any("metadata missing" in d for d in diffs))
        self.assertTrue(any("duplicate action_id" in d for d in diffs))


if __name__ == "__main__":
    unittest.main()
