"""Generate reproducible parity audit summary from coverage ledgers (#227 / I06)."""

from __future__ import annotations

import argparse
import csv
import json
import pathlib
import re
import sys


def summarize_ledgers(cmd_csv: pathlib.Path, nc_csv: pathlib.Path) -> dict:
    with cmd_csv.open("r", encoding="utf-8", newline="") as f:
        cmd_rows = list(csv.DictReader(f))
    with nc_csv.open("r", encoding="utf-8", newline="") as f:
        nc_rows = list(csv.DictReader(f))

    required_cmd = {"native_id", "review_issue", "verification_status", "observed_request_kinds"}
    required_nc = {"workflow_id", "review_issue", "verification_status"}
    if not cmd_rows or any(not required_cmd <= r.keys() for r in cmd_rows):
        raise ValueError("Command ledger is empty or missing required columns")
    if not nc_rows or any(not required_nc <= r.keys() for r in nc_rows):
        raise ValueError("Non-command ledger is empty or missing required columns")

    cmd_ids = [r["native_id"].strip() for r in cmd_rows]
    if any(not re.fullmatch(r"(?:0|[1-9][0-9]*)", x) for x in cmd_ids):
        raise ValueError("Malformed command ID")
    if len(set(cmd_ids)) != len(cmd_ids) or set(map(int, cmd_ids)) != set(range(146)):
        raise ValueError("Command IDs must contain each ID from 0 to 145 exactly once")
    nc_ids = [r["workflow_id"].strip() for r in nc_rows]
    if any(not re.fullmatch(r"NC[0-9]+", x) for x in nc_ids) or len(set(nc_ids)) != len(nc_ids):
        raise ValueError("Malformed or duplicate non-command ID")

    unowned_cmd = [r["native_id"] for r in cmd_rows if not r["review_issue"].strip().isdigit() or int(r["review_issue"]) <= 0]
    unowned_nc = [r["workflow_id"] for r in nc_rows if not r["review_issue"].strip().isdigit() or int(r["review_issue"]) <= 0]
    request_kinds = [r["observed_request_kinds"].strip().lower() for r in cmd_rows]
    if any(not x for x in request_kinds):
        raise ValueError("Command request kind must not be empty")
    cmd_missing = request_kinds.count("missing")
    cmd_unverified = request_kinds.count("unverified")
    cmd_named = sum(x not in ("missing", "unverified", "none") for x in request_kinds)

    return {
        "command_total": len(cmd_rows),
        "command_named_requests": cmd_named,
        "command_missing_requests": cmd_missing,
        "command_unverified_requests": cmd_unverified,
        "command_verified": sum(r["verification_status"].strip() == "verified" for r in cmd_rows),
        "non_command_total": len(nc_rows),
        "non_command_verified": sum(r["verification_status"].strip() == "verified" for r in nc_rows),
        "unowned_commands": unowned_cmd,
        "unowned_non_command": unowned_nc,
        # Ledger statuses alone cannot substitute for a final integrated audit.
        "full_parity_achieved": False,
    }


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Summarize TTD3D parity coverage ledgers.")
    parser.add_argument("--json", action="store_true")
    args = parser.parse_args(argv)

    root = pathlib.Path(__file__).resolve().parent.parent
    summary = summarize_ledgers(
        root / "Docs" / "COMMAND_COVERAGE_LEDGER.csv",
        root / "Docs" / "NON_COMMAND_COVERAGE_LEDGER.csv",
    )
    if args.json:
        print(json.dumps(summary, indent=2))
    else:
        print(
            f"Parity audit: commands={summary['command_named_requests']}/{summary['command_total']} with named requests, "
            f"{summary['command_missing_requests']} missing, {summary['command_unverified_requests']} unverified requests "
            f"({summary['command_verified']} verified), "
            f"non_command={summary['non_command_verified']}/{summary['non_command_total']} verified, "
            f"full_parity_achieved={summary['full_parity_achieved']}"
        )
    if summary["unowned_commands"] or summary["unowned_non_command"]:
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
