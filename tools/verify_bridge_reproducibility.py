"""Verify native bridge reproducibility invariants for #144 (A10)."""

from __future__ import annotations

import pathlib
import re
import subprocess
import sys


def check_protocol_headers(primary: pathlib.Path, vendor: pathlib.Path) -> int:
    if not primary.is_file():
        raise AssertionError(f"Missing primary protocol header: {primary}")
    if not vendor.is_file():
        raise AssertionError(f"Missing vendored protocol header: {vendor}")

    primary_bytes = primary.read_bytes()
    vendor_bytes = vendor.read_bytes()
    if primary_bytes != vendor_bytes:
        raise AssertionError(
            f"Protocol header mismatch between {primary} ({len(primary_bytes)} B) "
            f"and {vendor} ({len(vendor_bytes)} B)"
        )

    text = primary_bytes.decode("utf-8")
    versions = re.findall(
        r"^\s*(?:inline\s+)?constexpr\s+uint32_t\s+VERSION\s*=\s*(\d+)[uU]?\s*;",
        text,
        flags=re.MULTILINE,
    )
    if len(versions) != 1:
        raise AssertionError(f"Expected 1 VERSION constant in {primary}, found {len(versions)}")
    version = int(versions[0])
    if version <= 0:
        raise AssertionError(f"Invalid bridge protocol version: {version}")

    for required_assert in (
        "static_assert(std::is_standard_layout_v<SharedState>)",
        "static_assert(std::atomic_ref<int32_t>::is_always_lock_free)",
        "static_assert(sizeof(SharedState) ==",
    ):
        if required_assert not in text:
            raise AssertionError(f"Missing required layout guard '{required_assert}' in {primary}")

    return version


def check_no_external_openttd_remotes(repo_root: pathlib.Path) -> None:
    out = subprocess.check_output(
        ["git", "-C", str(repo_root), "remote", "-v"],
        text=True,
        encoding="utf-8",
    )
    for line in out.splitlines():
        if not line.strip():
            continue
        if "openttd/openttd" in line.lower():
            raise AssertionError(f"Forbidden external OpenTTD remote configured: {line}")


def check_canonical_patch(repo_root: pathlib.Path) -> str:
    script = repo_root / "tools" / "verify_openttd_integration_patch.py"
    if not script.is_file():
        raise AssertionError(f"Missing canonical patch verifier: {script}")
    proc = subprocess.run(
        [sys.executable, str(script)],
        cwd=str(repo_root),
        capture_output=True,
        text=True,
        encoding="utf-8",
    )
    if proc.returncode != 0:
        raise AssertionError(
            f"verify_openttd_integration_patch.py failed (rc={proc.returncode}):\n"
            f"{proc.stdout}\n{proc.stderr}"
        )
    return proc.stdout.strip()


def main() -> int:
    root = pathlib.Path(__file__).resolve().parent.parent
    version = check_protocol_headers(
        root / "src" / "ttd3d_bridge_protocol.h",
        root / "third_party" / "openttd" / "src" / "ttd3d_bridge_protocol.h",
    )
    check_no_external_openttd_remotes(root)
    patch_msg = check_canonical_patch(root)
    print(f"OK: bridge reproducibility verified (protocol={version}; {patch_msg})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
