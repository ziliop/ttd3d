#!/usr/bin/env python3
"""Generate a source-linked inventory of OpenTTD commands and TTD3D references.

This is a coverage index, not a conformance verdict: a lexical bridge reference
does not prove correct invocation, user reachability, or native-state convergence.
"""

from __future__ import annotations

import argparse
import csv
import re
import sys
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
OPENTTD = ROOT / "third_party" / "openttd"
SRC = OPENTTD / "src"
COMMAND_TYPES = SRC / "command_type.h"
PROTOCOL = SRC / "ttd3d_bridge_protocol.h"
BRIDGE = SRC / "ttd3d_bridge.cpp"
BASE_REVISION = OPENTTD / "TTD3D_BASE_REVISION"
DEFAULT_OUTPUT = ROOT / "Docs" / "OPENTTD_COMMAND_INVENTORY.csv"

FIELDS = [
    "openTTD_commit",
    "command_id",
    "command",
    "description",
    "procedure",
    "command_type",
        "flags",
    "trait_source",
    "bridge_direct_reference",
        "bridge_source_lines",
]


def split_macro_arguments(text: str) -> list[str]:
    """Split a macro argument list while respecting nested braces/parens."""
    args: list[str] = []
    start = 0
    depth = 0
    for index, char in enumerate(text):
        if char in "({[":
            depth += 1
        elif char in ")}]":
            depth -= 1
        elif char == "," and depth == 0:
            args.append(text[start:index].strip())
            start = index + 1
    args.append(text[start:].strip())
    return args


def macro_calls(text: str, name: str):
    """Yield complete balanced invocation bodies for one macro."""
    pattern = re.compile(rf"\b{name}\s*\(")
    for match in pattern.finditer(text):
        start = match.end()
        depth = 1
        for index in range(start, len(text)):
            if text[index] == "(":
                depth += 1
            elif text[index] == ")":
                depth -= 1
                if depth == 0:
                    yield match.start(), text[start:index]
                    break
        else:
            raise ValueError(f"Unclosed {name} macro invocation")


def read_commands() -> tuple[list[dict[str, str | int]], int]:
    text = COMMAND_TYPES.read_text(encoding="utf-8-sig")
    match = re.search(r"enum class Commands\s*:\s*uint8_t\s*\{(.*?)\n\};", text, re.S)
    if not match:
        raise ValueError(f"Commands enum not found in {COMMAND_TYPES}")

    enum_entries: list[tuple[str, str]] = []
    for line in match.group(1).splitlines():
        entry, _, comment = line.partition("///<")
        entry = entry.partition("//")[0].strip().rstrip(",").strip()
        if not entry:
            continue
        name, separator, value = entry.partition("=")
        if separator:
            raise ValueError(f"Unexpected explicit command ID {entry!r}; update parser to honor it")
        enum_entries.append((name.strip(), comment.strip()))

    if not enum_entries or enum_entries[-1][0] != "End":
        raise ValueError("Commands enum sentinel changed; inventory needs review")
    enum_entries.pop()
    commands = {
        name: {
            "command_id": command_id,
            "description": description,
        }
        for command_id, (name, description) in enumerate(enum_entries)
    }

    traits: dict[str, dict[str, str]] = {}
    for path in sorted(SRC.rglob("*_cmd.h")):
        header = path.read_text(encoding="utf-8-sig")
        for macro_start, macro_body in macro_calls(header, "DEF_CMD_TRAIT"):
            args = split_macro_arguments(macro_body)
            if len(args) != 4:
                continue
            native_command = re.fullmatch(r"Commands::(\w+)", args[0])
            procedure = re.fullmatch(r"(\w+)", args[1])
            command_type = re.fullmatch(r"CommandType::(\w+)", args[3])
            if not (native_command and procedure and command_type):
                continue
            name = native_command.group(1)
            line = header.count("\n", 0, macro_start) + 1
            if name in traits:
                raise ValueError(f"Duplicate command trait for {name}")
            traits[name] = {
                "procedure": procedure.group(1),
                "command_type": command_type.group(1),
                "flags": args[2],
                "trait_source": f"{path.relative_to(ROOT).as_posix()}:{line}",
            }

    missing = set(commands) - set(traits)
    extra = set(traits) - set(commands)
    if missing or extra:
        raise ValueError(f"Command/trait inventory mismatch; missing={sorted(missing)}, extra={sorted(extra)}")

    bridge_text = BRIDGE.read_text(encoding="utf-8-sig")
    bridge_lines: dict[str, list[int]] = {}
    for line_number, line in enumerate(bridge_text.splitlines(), start=1):
        for name in set(re.findall(r"Commands::(\w+)", line)):
            bridge_lines.setdefault(name, []).append(line_number)

    protocol_text = PROTOCOL.read_text(encoding="utf-8-sig")
    request_match = re.search(r"enum class RequestKind\s*:\s*uint32_t\s*\{(.*?)\n\};", protocol_text, re.S)
    if not request_match:
        raise ValueError(f"RequestKind enum not found in {PROTOCOL}")
    request_names = []
    for line in request_match.group(1).splitlines():
        entry = line.split("//", 1)[0].strip().rstrip(",").strip()
        if entry:
            request_names.append(entry.partition("=")[0].strip())
    if len(request_names) != len(set(request_names)) or "None" not in request_names:
        raise ValueError("RequestKind enum changed unexpectedly; inventory needs review")

    try:
        commit = BASE_REVISION.read_text(encoding="ascii").strip()
    except OSError as error:
        raise ValueError("Cannot read the vendored OpenTTD base revision") from error
    if not re.fullmatch(r"[0-9a-f]{40}", commit):
        raise ValueError(f"Invalid vendored OpenTTD base revision: {commit!r}")

    rows: list[dict[str, str | int]] = []
    for name, command in commands.items():
        trait = traits[name]
        references = bridge_lines.get(name, [])
        rows.append({
            "openTTD_commit": commit,
            "command_id": command["command_id"],
            "command": name,
            "description": command["description"],
            **trait,
            "bridge_direct_reference": "yes" if references else "no",
            "bridge_source_lines": ";".join(map(str, references)),
        })
    return rows, len(request_names) - 1


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=DEFAULT_OUTPUT)
    parser.add_argument("--check", action="store_true", help="validate sources and require the generated inventory to be current")
    args = parser.parse_args()
    try:
        rows, request_count = read_commands()
    except (OSError, ValueError) as error:
        print(f"error: {error}", file=sys.stderr)
        return 1

    referenced = sum(row["bridge_direct_reference"] == "yes" for row in rows)
    if args.check:
        print(f"OpenTTD command traits: {len(rows)}; bridge request kinds: {request_count}; "
              f"direct command references: {referenced}; unreferenced command IDs: {len(rows) - referenced}")
        print("Direct reference is lexical evidence only, not workflow-conformance evidence.")
        try:
            with args.output.open(encoding="utf-8-sig", newline="") as inventory:
                reader = csv.DictReader(inventory)
                current_fields = reader.fieldnames
                current_rows = list(reader)
        except (OSError, csv.Error, UnicodeError) as error:
            print(f"error: cannot read generated inventory {args.output}: {error}", file=sys.stderr)
            return 1
        expected_rows = [{key: str(row[key]) for key in FIELDS} for row in rows]
        if current_fields != FIELDS or current_rows != expected_rows:
            print(f"error: generated inventory is stale: {args.output}; regenerate it before reviewing coverage", file=sys.stderr)
            return 1
        print(f"Generated inventory matches the current sources: {args.output}")
        return 0

    args.output.parent.mkdir(parents=True, exist_ok=True)
    with args.output.open("w", encoding="utf-8-sig", newline="") as output:
        writer = csv.DictWriter(output, fieldnames=FIELDS)
        writer.writeheader()
        writer.writerows(rows)
    print(f"Wrote {len(rows)} OpenTTD command rows ({request_count} bridge request kinds, "
          f"{referenced} direct command references) to {args.output}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
