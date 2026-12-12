#!/usr/bin/env python3
"""Read-only verifier for a TTD3D Windows package manifest.

Stdlib only. Never executes or modifies the package.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import sys
from pathlib import Path

REQUIRED = {
    "ttd3dgame.exe",
    "ttd3dgame/binaries/win64/ttd3dgame.exe",
    "openttd/openttd.exe",
}

SHIPPING_REQUIRED = {
    "ttd3dgame/content/paks/global.ucas",
    "ttd3dgame/content/paks/global.utoc",
    "ttd3dgame/content/paks/ttd3dgame-windows.pak",
    "ttd3dgame/content/paks/ttd3dgame-windows.ucas",
    "ttd3dgame/content/paks/ttd3dgame-windows.utoc",
}


def _components(raw: str) -> list[str] | None:
    """Return normalized components or None if the path is unsafe.
    Rejects empty, dot, '..', trailing dot/space, colon, absolute,
    drive, UNC, and repeated separators before any case folding.
    """
    if not raw or raw.startswith(("/", "\\")):
        return None
    if len(raw) >= 2 and raw[1] == ":":
        return None
    if raw.startswith("\\\\") or raw.startswith("//"):
        return None
    # Split on both separators; repeated separators produce empty parts
    parts = raw.replace("\\", "/").split("/")
    cleaned = []
    for p in parts:
        if p == "" or p == "." or p == "..":
            return None
        if p.endswith(".") or p.endswith(" ") or ":" in p:
            return None
        cleaned.append(p)
    return cleaned


def _norm(raw: str) -> str | None:
    parts = _components(raw)
    if parts is None:
        return None
    return "/".join(parts).lower()


def _is_unsafe(raw: str) -> bool:
    return _components(raw) is None


def _sha256(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def verify(package_dir: Path, expected_protocol: int | None = None) -> list[str]:
    errors: list[str] = []
    manifest_path = package_dir / "TTD3D-package-manifest.json"
    if manifest_path.is_symlink():
        return [f"manifest symlink rejected: {manifest_path}"]
    if not manifest_path.is_file():
        return [f"manifest not found: {manifest_path}"]

    try:
        raw = manifest_path.read_bytes()
        if raw.startswith(b"\xef\xbb\xbf"):
            raw = raw[3:]
        data = json.loads(raw.decode("utf-8"))
    except (OSError, UnicodeError, json.JSONDecodeError) as exc:
        return [f"malformed manifest: {exc}"]

    if not isinstance(data, dict):
        return ["manifest root must be an object"]

    protocol = data.get("nativeProtocol")
    if not isinstance(protocol, int) or isinstance(protocol, bool):
        errors.append("nativeProtocol must be an integer")
    elif expected_protocol is not None and protocol != expected_protocol:
        errors.append(f"protocol mismatch: manifest {protocol}, expected {expected_protocol}")

    artifacts = data.get("artifacts")
    if not isinstance(artifacts, list):
        errors.append("artifacts must be a list")
        return errors

    seen: dict[str, str] = {}
    for i, entry in enumerate(artifacts):
        if not isinstance(entry, dict):
            errors.append(f"artifact[{i}] is not an object")
            continue
        path = entry.get("path")
        digest = entry.get("sha256")
        if not isinstance(path, str) or not isinstance(digest, str):
            errors.append(f"artifact[{i}] missing path or sha256")
            continue
        key = _norm(path)
        if key is None:
            errors.append(f"unsafe path rejected: {path}")
            continue
        if key in seen:
            errors.append(f"ambiguous duplicate path: {path}")
            continue
        seen[key] = path

        raw_target = package_dir / path.replace("\\", "/")
        if raw_target.is_symlink():
            errors.append(f"symlink rejected: {path}")
            continue
        try:
            target = raw_target.resolve()
            target.relative_to(package_dir.resolve())
        except (ValueError, OSError, RuntimeError) as exc:
            errors.append(f"path resolution failed for {path}: {exc}")
            continue
        if not target.is_file():
            errors.append(f"missing file: {path}")
            continue
        try:
            actual = _sha256(target)
        except OSError as exc:
            errors.append(f"hash I/O error for {path}: {exc}")
            continue
        if actual.lower() != digest.lower():
            errors.append(f"hash mismatch for {path}: expected {digest}, got {actual}")

    required = set(REQUIRED)
    configuration = data.get("configuration")
    if isinstance(configuration, str) and configuration.strip().lower() == "shipping":
        required |= SHIPPING_REQUIRED

    for req in sorted(required):
        if req not in seen:
            errors.append(f"missing required artifact: {req}")

    return errors


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Verify a TTD3D Windows package manifest")
    parser.add_argument("package_dir", type=Path)
    parser.add_argument("--expected-protocol", type=int, default=None)
    args = parser.parse_args(argv)

    if not args.package_dir.is_dir():
        print(f"package directory not found: {args.package_dir}", file=sys.stderr)
        return 2

    errors = verify(args.package_dir, args.expected_protocol)
    if errors:
        for err in errors:
            print(err, file=sys.stderr)
        return 1
    print("package manifest verified")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
