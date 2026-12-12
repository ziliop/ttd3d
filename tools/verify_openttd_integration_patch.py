#!/usr/bin/env python3
"""Validate or apply the pinned integration patch against a vendored source tree."""

from __future__ import annotations

import argparse
import os
from pathlib import Path
import re
import subprocess
import sys


BASE_COMMIT = "f6c54ba09e4c1d17eaad5fbbc0242beb0773915e"
PATCH_RELATIVE = Path("tools/patches/openttd-16.0-RC2-ttd3d.patch")
DIFF_HEADER = re.compile(r"^diff --git a/(.+) b/(.+)$", re.MULTILINE)


def git_apply(root: Path, source_relative: str, patch: Path, *, reverse: bool, check: bool) -> tuple[bool, list[str]]:
    command = ["git", "apply", "--verbose"]
    if check:
        command.append("--check")
    if reverse:
        command.append("--reverse")
    command.extend([f"--directory={source_relative.replace(os.sep, '/')}", str(patch)])
    environment = os.environ.copy()
    environment["LC_ALL"] = "C"
    environment["LANG"] = "C"
    result = subprocess.run(command, cwd=root, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            text=True, encoding="utf-8", errors="replace", env=environment)
    output = result.stdout.splitlines()
    checked = [line[len("Checking patch "):-3] if line.endswith("...") else line[len("Checking patch "):]
               for line in output if line.startswith("Checking patch ")]
    skipped = [line[len("Skipped patch '"):-2] for line in output if line.startswith("Skipped patch '")]
    if result.returncode == 0 and skipped:
        raise RuntimeError("git apply exited successfully but skipped: " + ", ".join(skipped))
    return result.returncode == 0, checked


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[1],
                        help="TTD3D superproject root (default: repository root)")
    parser.add_argument("--source-dir", type=Path, default=Path("third_party/openttd"),
                        help="OpenTTD source directory relative to --root")
    parser.add_argument("--apply-if-clean", action="store_true",
                        help="apply the full patch only when the source is clean pinned RC2")
    args = parser.parse_args()

    root = args.root.resolve()
    if args.source_dir.is_absolute() or ".." in args.source_dir.parts:
        raise RuntimeError("--source-dir must be a relative path contained within --root")
    source = (root / args.source_dir).resolve()
    try:
        source_relative_path = source.relative_to(root)
    except ValueError as error:
        raise RuntimeError("--source-dir resolves outside --root") from error
    if source == root:
        raise RuntimeError("--source-dir must identify a subdirectory within --root")
    source_relative = source_relative_path.as_posix().rstrip("/")
    patch = root / PATCH_RELATIVE
    marker = source / "TTD3D_BASE_REVISION"
    if not source.is_dir() or not patch.is_file():
        raise RuntimeError(f"missing OpenTTD source or integration patch: {source}, {patch}")

    if marker.exists():
        marker_commit = marker.read_text(encoding="utf-8").strip()
        if marker_commit != BASE_COMMIT:
            raise RuntimeError(f"base revision marker mismatch: expected {BASE_COMMIT}, found {marker_commit}")

    patch_text = patch.read_text(encoding="utf-8")
    paths: list[str] = []
    for old, new in DIFF_HEADER.findall(patch_text):
        if old != new:
            raise RuntimeError(f"patch contains an unexpected rename: {old} -> {new}")
        paths.append(source_relative + "/" + old)
    if not paths:
        raise RuntimeError("integration patch has no Git file sections")
    if len(paths) != len(set(paths)):
        raise RuntimeError("integration patch contains duplicate path sections")

    reverse_ok, reverse_checked = git_apply(root, source_relative, patch, reverse=True, check=True)
    if reverse_ok:
        if len(reverse_checked) != len(paths) or set(reverse_checked) != set(paths):
            raise RuntimeError(f"reverse check reached {len(reverse_checked)} paths, expected all {len(paths)}")
        state = "already-patched"
    else:
        forward_ok, forward_checked = git_apply(root, source_relative, patch, reverse=False, check=True)
        if not forward_ok:
            raise RuntimeError("OpenTTD source is partially patched or based on a different revision; neither full direction applies")
        if len(forward_checked) != len(paths) or set(forward_checked) != set(paths):
            raise RuntimeError(f"forward check reached {len(forward_checked)} paths, expected all {len(paths)}")
        state = "clean-pinned-source"
        if args.apply_if_clean:
            applied, applied_paths = git_apply(root, source_relative, patch, reverse=False, check=False)
            if not applied:
                raise RuntimeError("failed to apply the pinned OpenTTD integration patch")
            if len(applied_paths) != len(paths) or set(applied_paths) != set(paths):
                raise RuntimeError(f"apply reached {len(applied_paths)} paths, expected all {len(paths)}")
            reverse_ok, reverse_checked = git_apply(root, source_relative, patch, reverse=True, check=True)
            if not reverse_ok or len(reverse_checked) != len(paths) or set(reverse_checked) != set(paths):
                raise RuntimeError("applied integration patch failed its complete reverse verification")
            state = "patched-clean-source"

    if args.apply_if_clean and not marker.exists():
        raise RuntimeError(f"patch did not create the expected base revision marker: {marker}")
    if marker.exists() and marker.read_text(encoding="utf-8").strip() != BASE_COMMIT:
        raise RuntimeError("OpenTTD base revision marker changed during patch validation")
    print(f"PASS: {state}; checked all {len(paths)} unique OpenTTD patch paths")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except RuntimeError as error:
        print(f"FAIL: {error}", file=sys.stderr)
        raise SystemExit(1)
