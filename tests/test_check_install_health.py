"""Unit tests for tools/check_install_health.py (#226 / I05)."""

from __future__ import annotations

import hashlib
import json
import pathlib
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))

import check_install_health as cih  # noqa: E402


def _sha256(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


class InstallHealthTests(unittest.TestCase):
    def _write_mock_install(self, root: pathlib.Path, protocol: int = 168) -> None:
        files = {
            "Ttd3dGame.exe": b"launcher",
            "Ttd3dGame/Binaries/Win64/Ttd3dGame.exe": b"game",
            "Ttd3dGame/Content/Paks/Ttd3dGame-Windows.pak": b"pak",
            "OpenTTD/openttd.exe": b"helper",
        }
        entries = []
        for rel, content in files.items():
            p = root / rel
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_bytes(content)
            entries.append({"path": rel, "sha256": _sha256(content), "size": len(content)})
        manifest = {
            "schemaVersion": 1,
            "configuration": "Development",
            "nativeProtocol": protocol,
            "sourceCommit": "a" * 40,
            "artifacts": entries,
        }
        (root / "TTD3D-package-manifest.json").write_text(json.dumps(manifest), encoding="utf-8")

    def test_healthy_install_passes(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            p = pathlib.Path(tmp)
            self._write_mock_install(p, protocol=168)
            res = cih.check_install(p, expected_protocol=168)
            self.assertTrue(res["healthy"], res)

    def test_missing_helper_fails_with_remediation(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            p = pathlib.Path(tmp)
            self._write_mock_install(p, protocol=168)
            (p / "OpenTTD/openttd.exe").unlink()
            res = cih.check_install(p, expected_protocol=168)
            self.assertFalse(res["healthy"])
            self.assertTrue(any("OpenTTD/openttd.exe" in e for e in res["errors"]))
            self.assertTrue(len(res["remediations"]) >= 1)

    def test_protocol_mismatch_fails(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            p = pathlib.Path(tmp)
            self._write_mock_install(p, protocol=167)
            res = cih.check_install(p, expected_protocol=168)
            self.assertFalse(res["healthy"])
            self.assertTrue(any("protocol mismatch" in e for e in res["errors"]))


if __name__ == "__main__":
    unittest.main()
