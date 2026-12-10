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


def nul_paths(data: bytes) -> list[str]:
    return [part.decode("utf-8") for part in data.split(b"\0") if part]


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

    tracked = nul_paths(run_git(["-C", str(ROOT), "ls-files", "-z", "--", VENDOR_PREFIX]))
    unstaged = subprocess.run(
        ["git", "-C", str(ROOT), "diff", "--quiet", "--", VENDOR_PREFIX], check=False,
    )
    if unstaged.returncode != 0:
        raise SystemExit("Stage OpenTTD vendor source changes before regenerating the patch; unstaged vendor edits are not used")
    vendor_paths = sorted(set(tracked))
    if not vendor_paths:
        raise SystemExit(f"No vendored OpenTTD source paths found under {VENDOR_PREFIX}")

    with tempfile.TemporaryDirectory(prefix="ttd3d-openttd-patch-") as temporary:
        temporary_root = Path(temporary)
        checkout = temporary_root / "pinned"
        run_git(["clone", "--shared", "--no-checkout", baseline_root, str(checkout)])
        run_git(["-C", str(checkout), "config", "core.autocrlf", "false"])
        run_git(["-C", str(checkout), "config", "core.filemode", "false"])
        run_git(["-C", str(checkout), "checkout", "--detach", BASE_COMMIT])

        upstream_paths = set(nul_paths(run_git(["-C", str(checkout), "ls-files", "-z"])))
        vendor_relative_paths = {path[len(VENDOR_PREFIX):] for path in vendor_paths}

        # Remove upstream paths intentionally absent from the authoritative
        # vendored source. These changes then appear as explicit deletions.
        for relative in sorted(upstream_paths - vendor_relative_paths):
            target = checkout / relative
            if target.is_file():
                target.unlink()

        expected: dict[str, bytes | None] = {}
        for vendor_path in vendor_paths:
            relative = vendor_path[len(VENDOR_PREFIX):]
            target = checkout / relative
            try:
                content = run_git(["-C", str(ROOT), "show", ":" + vendor_path])
            except RuntimeError:
                expected[relative] = None
                if target.exists():
                    target.unlink()
                continue
            expected[relative] = content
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

        for relative, expected_bytes in expected.items():
            actual_path = checkout / relative
            if expected_bytes is None:
                if actual_path.exists():
                    raise RuntimeError(f"generated patch did not delete {relative}")
            elif not actual_path.is_file() or actual_path.read_bytes() != expected_bytes:
                raise RuntimeError(f"generated patch output differs from vendored Git worktree bytes: {relative}")

        PATCH.write_bytes(patch)
    print(f"Generated and validated {len(paths)} unique OpenTTD patch sections at {PATCH}")


if __name__ == "__main__":
    main()
