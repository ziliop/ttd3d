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


def _make_pkg(
    root: Path,
    files: dict[str, bytes],
    protocol: int = 168,
    extra_artifacts=None,
    bom=False,
    configuration: str | None = None,
):
    artifacts = []
    for rel, content in files.items():
        p = root / rel
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_bytes(content)
        artifacts.append({"path": rel, "sha256": _sha(content)})
    if extra_artifacts:
        artifacts.extend(extra_artifacts)
    manifest = {"nativeProtocol": protocol, "artifacts": artifacts}
    if configuration is not None:
        manifest["configuration"] = configuration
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
        if not hasattr(os, "symlink"):
            self.skipTest("symlinks not supported")
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            _make_pkg(root, REQUIRED_FILES)
            try:
                link = root / "OpenTTD" / "extra.exe"
                link.symlink_to(root / "Ttd3dGame.exe")
            except OSError:
                self.skipTest("cannot create symlink")
            manifest = json.loads((root / "TTD3D-package-manifest.json").read_text())
            manifest["artifacts"].append({"path": "OpenTTD/extra.exe", "sha256": _sha(b"game-exe")})
            (root / "TTD3D-package-manifest.json").write_text(json.dumps(manifest))
            errs = v.verify(root)
            self.assertTrue(any("symlink" in e for e in errs))



    def test_dot_component_rejected(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            _make_pkg(root, REQUIRED_FILES)
            manifest = json.loads((root / "TTD3D-package-manifest.json").read_text())
            # Same real hash but with a leading dot component
            real = next(a for a in manifest["artifacts"] if a["path"].lower().endswith("ttd3dgame.exe") and "/" not in a["path"].replace("\\","/"))
            manifest["artifacts"].append({"path": "./Ttd3dGame.exe", "sha256": real["sha256"]})
            (root / "TTD3D-package-manifest.json").write_text(json.dumps(manifest))
            errs = v.verify(root)
            self.assertTrue(any("unsafe" in e or "duplicate" in e for e in errs))

    def test_trailing_dot_and_colon(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            _make_pkg(root, REQUIRED_FILES, extra_artifacts=[
                {"path": "foo./bar.exe", "sha256": "ab"},
                {"path": "weird:name.exe", "sha256": "ab"},
            ])
            errs = v.verify(root)
            self.assertTrue(any("unsafe" in e for e in errs))

    def test_cli_exit_status(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            _make_pkg(root, REQUIRED_FILES)
            self.assertEqual(v.main([str(root)]), 0)
            self.assertEqual(v.main([str(root), "--expected-protocol", "999"]), 1)
            self.assertEqual(v.main([str(root / "missing")]), 2)

    def test_parent_symlink_escape(self):
        if not hasattr(os, "symlink"):
            self.skipTest("symlinks not supported")
        with tempfile.TemporaryDirectory() as td:
            base = Path(td)
            package = base / "package"
            outside = base / "outside"
            package.mkdir()
            outside.mkdir()
            fixture = outside / "fixture.bin"
            fixture.write_bytes(b"secret-fixture")
            try:
                link = package / "link"
                link.symlink_to(outside, target_is_directory=True)
            except OSError:
                self.skipTest("cannot create symlink")
            _make_pkg(package, REQUIRED_FILES)
            manifest = json.loads((package / "TTD3D-package-manifest.json").read_text())
            manifest["artifacts"].append({
                "path": "link/fixture.bin",
                "sha256": _sha(b"secret-fixture"),
            })
            (package / "TTD3D-package-manifest.json").write_text(json.dumps(manifest))
            errs = v.verify(package)
            self.assertTrue(any("symlink" in e or "escapes" in e or "resolution failed" in e for e in errs))

    def test_shipping_manifest_requires_iostore_and_pak_containers(self):
        shipping_files = {
            **REQUIRED_FILES,
            "Ttd3dGame/Content/Paks/global.ucas": b"g-ucas",
            "Ttd3dGame/Content/Paks/global.utoc": b"g-utoc",
            "Ttd3dGame/Content/Paks/Ttd3dGame-Windows.pak": b"main-pak",
            "Ttd3dGame/Content/Paks/Ttd3dGame-Windows.ucas": b"main-ucas",
            "Ttd3dGame/Content/Paks/Ttd3dGame-Windows.utoc": b"main-utoc",
        }
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            _make_pkg(root, shipping_files, configuration="Shipping")
            self.assertEqual(v.verify(root, expected_protocol=168), [])

        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            incomplete = dict(shipping_files)
            del incomplete["Ttd3dGame/Content/Paks/global.utoc"]
            _make_pkg(root, incomplete, configuration="Shipping")
            errs = v.verify(root, expected_protocol=168)
            self.assertTrue(any("global.utoc" in e for e in errs))


if __name__ == "__main__":
    unittest.main()
