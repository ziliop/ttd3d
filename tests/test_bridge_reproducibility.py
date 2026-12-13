"""Unit tests for tools/verify_bridge_reproducibility.py (#144)."""

from __future__ import annotations

import pathlib
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))

import verify_bridge_reproducibility as vbr  # noqa: E402


VALID_HEADER = """#pragma once
inline constexpr uint32_t VERSION = 168;
static_assert(std::is_standard_layout_v<SharedState>);
static_assert(std::atomic_ref<int32_t>::is_always_lock_free);
static_assert(sizeof(SharedState) == 29304224);
"""


class BridgeReproducibilityTests(unittest.TestCase):
    def test_repo_passes(self) -> None:
        version = vbr.check_protocol_headers(
            ROOT / "src" / "ttd3d_bridge_protocol.h",
            ROOT / "third_party" / "openttd" / "src" / "ttd3d_bridge_protocol.h",
        )
        self.assertEqual(version, 168)
        vbr.check_no_external_openttd_remotes(ROOT)
        msg = vbr.check_canonical_patch(ROOT)
        self.assertIn("PASS:", msg)

    def test_rejects_mismatched_headers(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            p = pathlib.Path(tmp)
            h1 = p / "a.h"
            h2 = p / "b.h"
            h1.write_text(VALID_HEADER, encoding="utf-8")
            h2.write_text(VALID_HEADER.replace("168", "169"), encoding="utf-8")
            with self.assertRaises(AssertionError):
                vbr.check_protocol_headers(h1, h2)

    def test_rejects_missing_layout_assert(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            p = pathlib.Path(tmp)
            h1 = p / "a.h"
            h2 = p / "b.h"
            broken = VALID_HEADER.replace("static_assert(sizeof(SharedState) == 29304224);", "")
            h1.write_text(broken, encoding="utf-8")
            h2.write_text(broken, encoding="utf-8")
            with self.assertRaises(AssertionError):
                vbr.check_protocol_headers(h1, h2)


if __name__ == "__main__":
    unittest.main()
