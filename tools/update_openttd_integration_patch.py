#!/usr/bin/env python3
"""Generate and verify a single-section-per-path OpenTTD integration patch.

Patch generation requires an explicit, clean checkout of the pinned upstream
commit. Normal builds only apply the checked-in patch and do not fetch upstream.
The temporary Git checkout keeps upstream file modes while normalizing text
line endings, so CRLF working trees do not create patch noise.
"""

from __future__ import annotations

import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[1]
PATCH = ROOT / "tools" / "patches" / "openttd-16.0-RC2-ttd3d.patch"
BASE_COMMIT = "f6c54ba09e4c1d17eaad5fbbc0242beb0773915e"
VENDOR_PREFIX = "third_party/openttd/"
DIFF_HEADER = re.compile(rb"^diff --git a/(.+?) b/(.+?)$", re.MULTILINE)


def run_git(args: list[str], *, cwd: Path | None = None, input_bytes: bytes | None = None) -> bytes:
    env = os.environ.copy()
    env["LC_ALL"] = "C"
    env["LANG"] = "C"
    result = subprocess.run(
        ["git", *args], cwd=cwd, input=input_bytes, stdout=subprocess.PIPE,
        stderr=subprocess.PIPE, check=False, env=env,
    )
    if result.returncode != 0:
        message = result.stderr.decode("utf-8", errors="replace").strip()
        raise RuntimeError(f"git {' '.join(args)} failed: {message}")
    return result.stdout


def indexed_blobs(repo: Path, prefix: str = "") -> dict[str, str]:
    args = ["ls-files", "--stage", "-z"]
    if prefix:
        args.extend(["--", prefix])
    files: dict[str, str] = {}
    for entry in run_git(args, cwd=repo).split(b"\0"):
        if not entry:
            continue
        metadata, raw_path = entry.split(b"\t", 1)
        mode, blob, stage = metadata.split()
        path = raw_path.decode("utf-8")
        if stage != b"0":
            raise RuntimeError(f"Resolve the unmerged OpenTTD index path first: {path}")
        if mode not in (b"100644", b"100755"):
            raise RuntimeError(f"Unsupported Git mode for OpenTTD source: {path}")
        files[path[len(prefix):]] = blob.decode("ascii")
    return files


def patch_paths(patch: bytes) -> list[str]:
    paths: list[str] = []
    for old_path, new_path in DIFF_HEADER.findall(patch):
        old = old_path.decode("utf-8")
        new = new_path.decode("utf-8")
        if old != new:
            raise RuntimeError(f"patch renames or copies a path unexpectedly: {old} -> {new}")
        paths.append(new)
    if not paths:
        raise RuntimeError("generated patch contains no file sections")
    duplicates = sorted({path for path in paths if paths.count(path) > 1})
    if duplicates:
        raise RuntimeError("generated patch has duplicate path sections: " + ", ".join(duplicates))
    return paths


def verify_git_apply(cwd: Path, patch: bytes, expected_paths: list[str], *, reverse: bool) -> None:
    args = ["apply", "--verbose", "--check"]
    if reverse:
        args.append("--reverse")
    result = subprocess.run(
        ["git", *args, "-"], cwd=cwd, input=patch, stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT, check=False,
    )
    output = result.stdout.decode("utf-8", errors="replace")
    if result.returncode != 0:
        raise RuntimeError(f"{'reverse' if reverse else 'forward'} patch check failed:\n{output}")
    skipped = re.findall(r"^Skipped patch '(.+)'\.$", output, re.MULTILINE)
    if skipped:
        raise RuntimeError("git apply skipped patch paths: " + ", ".join(skipped))
    checked = re.findall(r"^Checking patch (.+?)(?:\.\.\.)?$", output, re.MULTILINE)
    if len(checked) != len(expected_paths) or set(checked) != set(expected_paths):
        raise RuntimeError(
            f"git apply checked {len(checked)} paths; expected all {len(expected_paths)} unique paths.\n{output}"
        )


def repo_state(repo: Path) -> tuple[str, str]:
    top = Path(run_git(["-C", str(repo), "rev-parse", "--show-toplevel"]).decode().strip()).resolve()
    commit = run_git(["-C", str(repo), "rev-parse", "HEAD"]).decode().strip()
    return str(top), commit


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--baseline-source", default=os.environ.get("TTD3D_OPENTTD_BASELINE"),
        help="clean OpenTTD Git checkout at the pinned f6c54ba commit (or TTD3D_OPENTTD_BASELINE)",
    )
    args = parser.parse_args()
    if not args.baseline_source:
        parser.error("--baseline-source is required for patch generation; normal builds need no upstream checkout")

    baseline = Path(args.baseline_source).resolve()
    if not baseline.is_dir():
        raise SystemExit(f"Pinned OpenTTD baseline directory does not exist: {baseline}")
    baseline_root, base_commit = repo_state(baseline)
    if base_commit != BASE_COMMIT:
        raise SystemExit(f"Expected pinned OpenTTD {BASE_COMMIT}, found {base_commit} in {baseline_root}")
    dirty = run_git(["-C", baseline_root, "status", "--porcelain", "--untracked-files=all"]).decode()
    if dirty:
        raise SystemExit("Pinned OpenTTD baseline must be clean; refusing to generate from a modified source tree")

    unstaged = subprocess.run(
        ["git", "-C", str(ROOT), "diff", "--quiet", "--", VENDOR_PREFIX], check=False,
    )
    if unstaged.returncode != 0:
        raise SystemExit("Stage OpenTTD vendor source changes before regenerating the patch; unstaged vendor edits are not used")
    vendor = indexed_blobs(ROOT, VENDOR_PREFIX)
    if not vendor:
        raise SystemExit(f"No vendored OpenTTD source paths found under {VENDOR_PREFIX}")

    with tempfile.TemporaryDirectory(prefix="ttd3d-openttd-patch-") as temporary:
        temporary_root = Path(temporary)
        checkout = temporary_root / "pinned"
        run_git(["clone", "--shared", "--no-checkout", baseline_root, str(checkout)])
        run_git(["-C", str(checkout), "config", "core.autocrlf", "false"])
        run_git(["-C", str(checkout), "config", "core.filemode", "false"])
        run_git(["-C", str(checkout), "checkout", "--detach", BASE_COMMIT])

        upstream = indexed_blobs(checkout)

        # A staged deletion is absent from the vendor index.
        for relative in sorted(upstream.keys() - vendor.keys()):
            (checkout / relative).unlink()

        # The pinned checkout already has the correct bytes for matching blobs.
        changed: dict[str, bytes] = {}
        for relative, blob in sorted(vendor.items()):
            if upstream.get(relative) == blob:
                continue
            content = run_git(["cat-file", "blob", blob], cwd=ROOT)
            changed[relative] = content
            target = checkout / relative
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(content)

        run_git(["-C", str(checkout), "add", "-A"])
        patch = run_git([
            "-C", str(checkout), "diff", "--cached", "--binary", "--full-index",
            "--no-ext-diff", "--src-prefix=a/", "--dst-prefix=b/", "HEAD",
        ])
        paths = patch_paths(patch)

        # Prove this target source is fully reversible, then prove the same
        # patch applies from a clean pinned tree and yields byte-identical files.
        verify_git_apply(checkout, patch, paths, reverse=True)
        run_git(["-C", str(checkout), "reset", "--hard", BASE_COMMIT])
        run_git(["-C", str(checkout), "clean", "-fdx"])
        verify_git_apply(checkout, patch, paths, reverse=False)
        subprocess.run(["git", "apply", "-"], cwd=checkout, input=patch, check=True)
        verify_git_apply(checkout, patch, paths, reverse=True)

        for relative, expected_bytes in changed.items():
            if (checkout / relative).read_bytes() != expected_bytes:
                raise RuntimeError(f"generated patch output differs from the staged OpenTTD blob: {relative}")

        run_git(["add", "-A"], cwd=checkout)
        applied = indexed_blobs(checkout)
        if applied != vendor:
            mismatch = next(path for path in sorted(applied.keys() | vendor.keys())
                            if applied.get(path) != vendor.get(path))
            raise RuntimeError(f"generated patch does not reproduce the staged OpenTTD tree: {mismatch}")

        PATCH.write_bytes(patch)
    print(f"Generated and validated {len(paths)} unique OpenTTD patch sections at {PATCH}")


if __name__ == "__main__":
    main()
