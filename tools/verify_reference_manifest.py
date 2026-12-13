"""Verify Docs/REFERENCE_COMPATIBILITY_MANIFEST.json against repository state."""

from __future__ import annotations

import hashlib
import json
import pathlib
import re
import sys


def sha256_file(path: pathlib.Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


def parse_bridge_protocol_version(path: pathlib.Path) -> int:
    text = path.read_text(encoding="utf-8")
    matches = re.findall(
        r"^\s*(?:inline\s+)?constexpr\s+uint32_t\s+VERSION\s*=\s*(\d+)[uU]?\s*;",
        text,
        flags=re.MULTILINE,
    )
    if len(matches) != 1:
        raise AssertionError(f"Expected 1 VERSION definition in {path}, found {len(matches)}")
    return int(matches[0])


def parse_savegame_max_version(saveload_h: pathlib.Path) -> tuple[int, str]:
    text = saveload_h.read_text(encoding="utf-8")
    m = re.search(
        r"([A-Za-z0-9_]+),\s*///<\s*Saveload version:\s*(\d+),[^\n]*\n\s*MaxVersion,",
        text,
    )
    if not m:
        raise AssertionError(f"Could not locate last SaveLoadVersion entry before MaxVersion in {saveload_h}")
    return int(m.group(2)), m.group(1)


def main() -> int:
    root = pathlib.Path(__file__).resolve().parent.parent
    manifest_path = root / "Docs" / "REFERENCE_COMPATIBILITY_MANIFEST.json"
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))

    assert manifest["schema_version"] == 1
    assert manifest["issue"] == 136

    # 1. Verify fixtures
    for fx in manifest["fixtures"]:
        fx_path = root / fx["path"]
        assert fx_path.is_file(), f"Missing fixture: {fx_path}"
        actual_size = fx_path.stat().st_size
        actual_sha = sha256_file(fx_path)
        assert actual_size == fx["size_bytes"], f"{fx['path']} size {actual_size} != {fx['size_bytes']}"
        assert actual_sha == fx["sha256"], f"{fx['path']} sha256 {actual_sha} != {fx['sha256']}"

    # 2. Verify bridge protocol version
    vb = manifest["vendored_bridge"]
    v_primary = parse_bridge_protocol_version(root / vb["primary_protocol_header"])
    v_vendor = parse_bridge_protocol_version(root / vb["vendor_protocol_header"])
    assert v_primary == v_vendor == vb["bridge_protocol_version"], (
        f"Protocol mismatch: primary={v_primary}, vendor={v_vendor}, manifest={vb['bridge_protocol_version']}"
    )

    # 3. Verify vendored savegame version
    sl_ver, sl_enum = parse_savegame_max_version(root / vb["saveload_header"])
    assert sl_ver == vb["savegame_max_version"], f"Savegame version {sl_ver} != {vb['savegame_max_version']}"
    assert sl_enum == vb["savegame_max_enum"], f"Savegame enum {sl_enum} != {vb['savegame_max_enum']}"

    # 4. Verify Unreal Engine association
    uproj = json.loads((root / manifest["toolchain"]["unreal_project"]).read_text(encoding="utf-8"))
    assert uproj["EngineAssociation"] == manifest["toolchain"]["unreal_engine_version"]

    print(
        f"OK: manifest verified (protocol={v_primary}, savegame={sl_ver} {sl_enum}, "
        f"fixtures={len(manifest['fixtures'])}, ue={uproj['EngineAssociation']})"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
