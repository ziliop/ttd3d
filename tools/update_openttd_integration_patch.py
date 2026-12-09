#!/usr/bin/env python3
"""Refresh the two complete new-file hunks in the pinned OpenTTD patch.

The project owns the bridge implementation and protocol header at the paths
below. OpenTTD's integration patch adds those files to a clean pinned source
tree, so this keeps the patch copies byte-for-byte in sync without changing
the vendored OpenTTD base revision.
"""

from __future__ import annotations

import hashlib
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
PATCH = ROOT / "tools" / "patches" / "openttd-16.0-RC2-ttd3d.patch"
FILES = {
    "src/ttd3d_bridge.cpp": ROOT / "third_party" / "openttd" / "src" / "ttd3d_bridge.cpp",
    "src/ttd3d_bridge_protocol.h": ROOT / "src" / "ttd3d_bridge_protocol.h",
}


def new_file_hunk(relative_path: str, source_path: Path) -> str:
    source = source_path.read_text(encoding="utf-8").replace("\r\n", "\n")
    if not source.endswith("\n"):
        source += "\n"
    source_bytes = source.encode("utf-8")
    blob = hashlib.sha1(b"blob " + str(len(source_bytes)).encode("ascii") + b"\0" + source_bytes).hexdigest()
    lines = source.splitlines()
    prefixed = "".join("+" + line + "\n" for line in lines)
    return (
        f"diff --git a/{relative_path} b/{relative_path}\n"
        "new file mode 100644\n"
        f"index 0000000..{blob[:7]}\n"
        "--- /dev/null\n"
        f"+++ b/{relative_path}\n"
        f"@@ -0,0 +1,{len(lines)} @@\n"
        f"{prefixed}"
    )


def main() -> None:
    patch = PATCH.read_text(encoding="utf-8").replace("\r\n", "\n")
    for relative_path, source_path in FILES.items():
        marker = f"diff --git a/{relative_path} b/{relative_path}\n"
        start = patch.find(marker)
        if start < 0:
            raise SystemExit(f"Missing new-file section for {relative_path}")
        next_section = patch.find("diff --git ", start + len(marker))
        end = len(patch) if next_section < 0 else next_section
        patch = patch[:start] + new_file_hunk(relative_path, source_path) + patch[end:]
    PATCH.write_text(patch, encoding="utf-8", newline="\n")


if __name__ == "__main__":
    main()
