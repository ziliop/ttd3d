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
    "src/ttd3d_bridge.h": ROOT / "third_party" / "openttd" / "src" / "ttd3d_bridge.h",
    "src/ttd3d_bridge_protocol.h": ROOT / "src" / "ttd3d_bridge_protocol.h",
}
UPSTREAM_SOURCE_PATCH = (
    "diff --git a/src/fios_gui.cpp b/src/fios_gui.cpp\n"
    "--- a/src/fios_gui.cpp\n"
    "+++ b/src/fios_gui.cpp\n"
    "@@ -930,1 +930,2 @@\n"
    "-\t\t\t\tif (FioCheckFileExists(_file_to_saveload.name, Subdirectory::Save)) {\n"
    "+\t\t\t\t/* FiosMakeSavegameName already returns the selected directory path. */\n"
    "+\t\t\t\tif (FileExists(_file_to_saveload.name)) {\n"
    "@@ -938,1 +939,2 @@\n"
    "-\t\t\t\tif (FioCheckFileExists(_file_to_saveload.name, Subdirectory::Save)) {\n"
    "+\t\t\t\t/* FiosMakeHeightmapName already returns the selected heightmap directory path. */\n"
    "+\t\t\t\tif (FileExists(_file_to_saveload.name)) {\n"
)

OPENTTD_SOURCE_PATCH = (
    "diff --git a/src/openttd.cpp b/src/openttd.cpp\n"
    "--- a/src/openttd.cpp\n"
    "+++ b/src/openttd.cpp\n"
    "@@ -1199,2 +1199,5 @@\n"
    "-\t\t\tMakeHeightmapScreenshot(_file_to_saveload.name);\n"
    "-\t\t\tCloseWindowById(WindowClass::SaveLoad, 0);\n"
    "+\t\t\tif (!MakeHeightmapScreenshot(_file_to_saveload.name)) {\n"
    "+\t\t\t\tShowErrorMessage(GetEncodedString(STR_ERROR_SCREENSHOT_FAILED), {}, WarningLevel::Error);\n"
    "+\t\t\t} else {\n"
    "+\t\t\t\tCloseWindowById(WindowClass::SaveLoad, 0);\n"
    "+\t\t\t}\n"
)
REQUIRED_OPENTTD_PATCH_MARKERS = (
    "TTD3DBridge::NotifyProcessShutdown();",
    "void HandleConfirmedExitGameRequest()",
    "if (!MakeHeightmapScreenshot(_file_to_saveload.name))",
)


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
    upstream_marker = "diff --git a/src/fios_gui.cpp b/src/fios_gui.cpp\n"
    if upstream_marker in patch:
        start = patch.index(upstream_marker)
        next_section = patch.find("diff --git ", start + len(upstream_marker))
        end = len(patch) if next_section < 0 else next_section
        patch = patch[:start] + UPSTREAM_SOURCE_PATCH + patch[end:]
    else:
        bridge_marker = "diff --git a/src/ttd3d_bridge.cpp b/src/ttd3d_bridge.cpp\n"
        insertion = patch.index(bridge_marker)
        patch = patch[:insertion] + UPSTREAM_SOURCE_PATCH + patch[insertion:]
    # Keep all existing src/openttd.cpp integration hunks intact. Replacing
    # the entire file diff with this focused screenshot hunk drops other TTD3D
    # hooks such as confirmed quit and shutdown notification.
    heightmap_failure_marker = "if (!MakeHeightmapScreenshot(_file_to_saveload.name))"
    if heightmap_failure_marker not in patch:
        patch = patch.rstrip() + "\n" + OPENTTD_SOURCE_PATCH
    for relative_path, source_path in FILES.items():
        marker = f"diff --git a/{relative_path} b/{relative_path}\n"
        start = patch.find(marker)
        if start < 0:
            raise SystemExit(f"Missing new-file section for {relative_path}")
        next_section = patch.find("diff --git ", start + len(marker))
        end = len(patch) if next_section < 0 else next_section
        patch = patch[:start] + new_file_hunk(relative_path, source_path) + patch[end:]
    patch = patch.replace("\n+ \t", "\n+\t")
    openttd_marker = "diff --git a/src/openttd.cpp b/src/openttd.cpp\n"
    openttd_sections = []
    section_start = 0
    while True:
        section_start = patch.find(openttd_marker, section_start)
        if section_start < 0:
            break
        next_section = patch.find("diff --git ", section_start + len(openttd_marker))
        section_end = len(patch) if next_section < 0 else next_section
        openttd_sections.append(patch[section_start:section_end])
        section_start = section_end
    if not openttd_sections:
        raise SystemExit("Pinned OpenTTD patch is missing src/openttd.cpp integration hunks")
    openttd_patch_text = "\n".join(openttd_sections)
    for marker in REQUIRED_OPENTTD_PATCH_MARKERS:
        if marker not in openttd_patch_text:
            raise SystemExit(f"Pinned src/openttd.cpp patch is missing required integration hook: {marker}")
    PATCH.write_text(patch, encoding="utf-8", newline="\n")


if __name__ == "__main__":
    main()
