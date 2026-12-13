"""Generate reproducible parity audit summary from coverage ledgers (#227 / I06)."""

from __future__ import annotations

import argparse
import csv
import json
import pathlib
import sys


def summarize_ledgers(cmd_csv: pathlib.Path, nc_csv: pathlib.Path) -> dict:
    with cmd_csv.open("r", encoding="utf-8", newline="") as f:
        cmd_rows = list(csv.DictReader(f))
    with nc_csv.open("r", encoding="utf-8", newline="") as f:
        nc_rows = list(csv.DictReader(f))

    unowned_cmd = [r["native_id"] for r in cmd_rows if not r.get("review_issue", "").strip().isdigit()]
    unowned_nc = [r["workflow_id"] for r in nc_rows if not r.get("review_issue", "").strip().isdigit()]

    cmd_verified = sum(1 for r in cmd_rows if r.get("verification_status") == "verified")
    nc_verified = sum(1 for r in nc_rows if r.get("verification_status") == "verified")
    cmd_traced = sum(
        1
        for r in cmd_rows
        if r.get("observed_request_kinds", "").strip() not in ("", "unverified", "none")
        and "missing" not in r.get("evidence_gaps", "").lower()
    )

    all_verified = (
        len(cmd_rows) == 146
        and len(unowned_cmd) == 0
        and len(unowned_nc) == 0
        and cmd_verified == len(cmd_rows)
        and nc_verified == len(nc_rows)
    )

    return {
        "command_total": len(cmd_rows),
        "command_traced": cmd_traced,
        "command_verified": cmd_verified,
        "non_command_total": len(nc_rows),
        "non_command_verified": nc_verified,
        "unowned_commands": unowned_cmd,
        "unowned_non_command": unowned_nc,
        "full_parity_achieved": all_verified,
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
            f"Parity audit: commands={summary['command_traced']}/{summary['command_total']} traced "
            f"({summary['command_verified']} verified), "
            f"non_command={summary['non_command_verified']}/{summary['non_command_total']} verified, "
            f"full_parity_achieved={summary['full_parity_achieved']}"
        )
    if summary["unowned_commands"] or summary["unowned_non_command"]:
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
