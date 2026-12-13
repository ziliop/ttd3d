"""Verify Docs/COMMAND_COVERAGE_LEDGER.csv and Docs/NON_COMMAND_COVERAGE_LEDGER.csv (#137)."""

from __future__ import annotations

import csv
import pathlib
import re
import subprocess
import sys

RK_PAT = re.compile(r"RequestKind::([A-Za-z0-9_]+)")
SYM_PAT = re.compile(
    r"\b((?:ATtdPlayerController|ATtdGameWorldActor|FTtdOpenTTDClient|UTtd[A-Za-z0-9_]*)::[A-Za-z0-9_]+)\b"
)


def git_grep_exists(repo_root: pathlib.Path, text: str) -> bool:
    p = subprocess.run(
        ["git", "-C", str(repo_root), "grep", "-q", "-F", text, "--", "src/", "ue_project/", "third_party/openttd/src/ttd3d_bridge"],
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )
    return p.returncode == 0


def main() -> int:
    root = pathlib.Path(__file__).resolve().parent.parent
    cmd_path = root / "Docs" / "COMMAND_COVERAGE_LEDGER.csv"
    nc_path = root / "Docs" / "NON_COMMAND_COVERAGE_LEDGER.csv"

    with cmd_path.open("r", encoding="utf-8", newline="") as f:
        cmd_rows = list(csv.DictReader(f))
    assert len(cmd_rows) == 146, f"Expected 146 command rows, got {len(cmd_rows)}"
    ids = [int(r["native_id"]) for r in cmd_rows]
    assert ids == list(range(146)), "Command native_id list must be 0..145"
    for r in cmd_rows:
        assert int(r["review_issue"]) > 0
        assert r["verification_status"] == "unverified"

    with nc_path.open("r", encoding="utf-8", newline="") as f:
        nc_rows = list(csv.DictReader(f))
    assert len(nc_rows) >= 25, f"Expected >=25 non-command rows, got {len(nc_rows)}"

    seen_wf: set[str] = set()
    checked_rk: set[str] = set()
    checked_sym: set[str] = set()

    for r in nc_rows:
        wf = r["workflow_id"].strip()
        assert wf and wf not in seen_wf, f"Duplicate or empty workflow_id: {wf!r}"
        seen_wf.add(wf)
        issue_num = int(r["review_issue"])
        assert issue_num > 0, f"Invalid review_issue on {wf}"
        assert r["verification_status"] == "unverified", f"Expected unverified on {wf}"

        rks = [x.strip() for x in r["bridge_request_kinds"].split(";") if x.strip() and x.strip() != "None"]
        for rk in rks:
            if rk not in checked_rk:
                checked_rk.add(rk)
                assert git_grep_exists(root, rk), f"Missing RequestKind '{rk}' cited in {wf}"

        for field in (r["ue_entry_point"], r["evidence_gaps"]):
            for m in RK_PAT.findall(field):
                if m not in checked_rk:
                    checked_rk.add(m)
                    assert git_grep_exists(root, m), f"Missing RequestKind '{m}' cited in {wf}"
            for s in SYM_PAT.findall(field):
                if s not in checked_sym:
                    checked_sym.add(s)
                    method = s.split("::", 1)[1]
                    assert git_grep_exists(root, s) or git_grep_exists(root, method), (
                        f"Missing C++ symbol '{s}' cited in {wf}"
                    )

    print(
        f"OK: ledgers verified (commands={len(cmd_rows)}, non_command={len(nc_rows)}, "
        f"request_kinds={len(checked_rk)}, symbols={len(checked_sym)})"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
