#!/usr/bin/env python3
"""Tests for tools/verify_windows_package.py using temporary fake files only."""
import hashlib
import json
import os
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import verify_windows_package as v


def _sha(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def _make_pkg(root: Path, files: dict[str, bytes], protocol: int = 168, extra_artifacts=None, bom=False):
    artifacts = []
    for rel, content in files.items():
        p = root / rel
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_bytes(content)
        artifacts.append({"path": rel, "sha256": _sha(content)})
    if extra_artifacts:
        artifacts.extend(extra_artifacts)
    manifest = {"nativeProtocol": protocol, "artifacts": artifacts}
    raw = json.dumps(manifest).encode("utf-8")
    if bom:
        raw = b"\xef\xbb\xbf" + raw
    (root / "TTD3D-package-manifest.json").write_bytes(raw)


REQUIRED_FILES = {
    "Ttd3dGame.exe": b"game-exe",
    "Ttd3dGame/Binaries/Win64/Ttd3dGame.exe": b"bin-exe",
    "OpenTTD/openttd.exe": b"openttd-exe",
}


class VerifyTests(unittest.TestCase):
    def test_positive(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            _make_pkg(root, REQUIRED_FILES)
            self.assertEqual(v.verify(root), [])
            self.assertEqual(v.verify(root, expected_protocol=168), [])

    def test_bom(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            _make_pkg(root, REQUIRED_FILES, bom=True)
            self.assertEqual(v.verify(root), [])

    def test_backslash_paths(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            for rel, content in REQUIRED_FILES.items():
                p = root / rel
                p.parent.mkdir(parents=True, exist_ok=True)
                p.write_bytes(content)
            artifacts = [
                {"path": r"Ttd3dGame.exe", "sha256": _sha(REQUIRED_FILES["Ttd3dGame.exe"])},
                {"path": r"Ttd3dGame\Binaries\Win64\Ttd3dGame.exe", "sha256": _sha(REQUIRED_FILES["Ttd3dGame/Binaries/Win64/Ttd3dGame.exe"])},
                {"path": r"OpenTTD\openttd.exe", "sha256": _sha(REQUIRED_FILES["OpenTTD/openttd.exe"])},
            ]
            (root / "TTD3D-package-manifest.json").write_text(json.dumps({"nativeProtocol": 168, "artifacts": artifacts}))
            self.assertEqual(v.verify(root), [])

    def test_wrong_protocol(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            _make_pkg(root, REQUIRED_FILES, protocol=167)
            errs = v.verify(root, expected_protocol=168)
            self.assertTrue(any("protocol mismatch" in e for e in errs))

    def test_hash_mismatch(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            _make_pkg(root, REQUIRED_FILES)
            manifest = json.loads((root / "TTD3D-package-manifest.json").read_text())
            manifest["artifacts"][0]["sha256"] = "0" * 64
            (root / "TTD3D-package-manifest.json").write_text(json.dumps(manifest))
            errs = v.verify(root)
            self.assertTrue(any("hash mismatch" in e for e in errs))

    def test_missing_file(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            _make_pkg(root, REQUIRED_FILES)
            (root / "Ttd3dGame.exe").unlink()
            errs = v.verify(root)
            self.assertTrue(any("missing file" in e for e in errs))

    def test_missing_required(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            files = dict(REQUIRED_FILES)
            del files["OpenTTD/openttd.exe"]
            _make_pkg(root, files)
            errs = v.verify(root)
            self.assertTrue(any("missing required" in e for e in errs))

    def test_duplicate(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            _make_pkg(root, REQUIRED_FILES, extra_artifacts=[{"path": "ttd3dgame.exe", "sha256": "ab"}])
            errs = v.verify(root)
            self.assertTrue(any("duplicate" in e for e in errs))

    def test_traversal(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            _make_pkg(root, REQUIRED_FILES, extra_artifacts=[{"path": "../evil.exe", "sha256": "ab"}])
            errs = v.verify(root)
            self.assertTrue(any("unsafe" in e or "escapes" in e for e in errs))

    def test_absolute(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            _make_pkg(root, REQUIRED_FILES, extra_artifacts=[{"path": "/etc/passwd", "sha256": "ab"}])
            errs = v.verify(root)
            self.assertTrue(any("unsafe" in e for e in errs))

    def test_malformed(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            (root / "TTD3D-package-manifest.json").write_text("{not json")
            errs = v.verify(root)
            self.assertTrue(any("malformed" in e for e in errs))

    def test_symlink_rejected(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            _make_pkg(root, REQUIRED_FILES)
            link = root / "OpenTTD" / "extra.exe"
            link.symlink_to(root / "Ttd3dGame.exe")
            manifest = json.loads((root / "TTD3D-package-manifest.json").read_text())
            manifest["artifacts"].append({"path": "OpenTTD/extra.exe", "sha256": _sha(b"game-exe")})
            (root / "TTD3D-package-manifest.json").write_text(json.dumps(manifest))
            errs = v.verify(root)
            self.assertTrue(any("symlink" in e for e in errs))


if __name__ == "__main__":
    unittest.main()
