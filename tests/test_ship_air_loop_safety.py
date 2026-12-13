"""Offline checks for Gate 3 safeguards. Does not launch OpenTTD."""

import unittest
from pathlib import Path


class ShipAirLoopSafety(unittest.TestCase):
    def setUp(self):
        self.text = Path("tools/test_ship_air_loops.py").read_text()

    def test_mutex_wait_is_not_an_assert(self):
        self.assertNotIn("assert kernel32.WaitForSingleObject", self.text)
        self.assertIn("request mutex wait failed", self.text)

    def test_rejects_preexisting_mapping(self):
        self.assertIn("refusing to launch: shared mapping already exists", self.text)

    def test_clean_exit_is_explicit(self):
        self.assertIn("did not exit cleanly", self.text)

    def test_remaining_gaps_not_claimed(self):
        # Still a native-command smoke. Do not claim these until a live run is authorized.
        for missing in ("tram", "revenue", "classic comparison"):
            self.assertNotIn(missing, self.text.lower())


if __name__ == "__main__":
    unittest.main()
