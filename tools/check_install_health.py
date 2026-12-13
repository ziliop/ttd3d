"""Read-only installation health & manifest diagnostic tool (#226 / I05)."""

from __future__ import annotations

import argparse
import json
import pathlib
import re
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import verify_windows_package as vwp  # noqa: E402


REQUIRED_PATHS = (
    "Ttd3dGame.exe",
    "Ttd3dGame/Binaries/Win64/Ttd3dGame.exe",
    "OpenTTD/openttd.exe",
    "TTD3D-package-manifest.json",
)


def read_expected_protocol(repo_root: pathlib.Path) -> int | None:
    hdr = repo_root / "src" / "ttd3d_bridge_protocol.h"
    if not hdr.is_file():
        return None
    m = re.search(r"constexpr\s+uint32_t\s+VERSION\s*=\s*(\d+)[uU]?\s*;", hdr.read_text(encoding="utf-8"))
    return int(m.group(1)) if m else None


def check_install(package_dir: pathlib.Path, expected_protocol: int | None = None) -> dict:
    errors: list[str] = []
    remediations: list[str] = []

    if not package_dir.is_dir():
        return {
            "healthy": False,
            "package_dir": str(package_dir),
            "errors": [f"Package directory does not exist: {package_dir}"],
            "remediations": ["Run package_windows.ps1 to stage and publish the Windows runtime."],
        }

    for rel in REQUIRED_PATHS:
        if not (package_dir / rel).is_file():
            errors.append(f"Missing required file: {rel}")
    if errors:
        remediations.append("Re-run package_windows.ps1 or restore from the last verified archive.")

    if (package_dir / "TTD3D-package-manifest.json").is_file():
        manifest_errors = vwp.verify(package_dir, expected_protocol=expected_protocol)
        errors.extend(manifest_errors)
        if manifest_errors:
            remediations.append(
                "Manifest/hash or protocol mismatch detected; rebuild matched helper + Unreal package via package_windows.ps1."
            )

    return {
        "healthy": len(errors) == 0,
        "package_dir": str(package_dir),
        "expected_protocol": expected_protocol,
        "errors": errors,
        "remediations": sorted(set(remediations)),
    }


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Check TTD3D Windows installation health.")
    parser.add_argument("package_dir", type=pathlib.Path)
    parser.add_argument("--json", action="store_true")
    args = parser.parse_args(argv)

    repo_root = pathlib.Path(__file__).resolve().parent.parent
    expected_protocol = read_expected_protocol(repo_root)
    result = check_install(args.package_dir, expected_protocol=expected_protocol)
    if args.json:
        print(json.dumps(result, indent=2))
    else:
        status = "HEALTHY" if result["healthy"] else "UNHEALTHY"
        print(f"{status}: {result['package_dir']} (errors={len(result['errors'])})")
        for err in result["errors"]:
            print(f"  - {err}", file=sys.stderr)
        for rem in result["remediations"]:
            print(f"  fix: {rem}", file=sys.stderr)
    return 0 if result["healthy"] else 1


if __name__ == "__main__":
    sys.exit(main())
