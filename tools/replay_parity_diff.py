"""Deterministic classic vs. Unreal replay trace diffing harness (#138 / A04)."""

from __future__ import annotations

import argparse
import json
import pathlib
import sys
from typing import Any

REQUIRED_META_KEYS = ("fixture_sha256", "seed", "map_width", "map_height", "start_date", "company_id")
REQUIRED_STEP_KEYS = (
    "action_id",
    "tick",
    "date",
    "before_cash",
    "after_cash",
    "loan",
    "command_cost",
    "error_code",
    "ui_feedback",
    "entity_snapshot",
)


def validate_trace(trace: Any, label: str) -> list[str]:
    errors: list[str] = []
    if not isinstance(trace, dict):
        return [f"{label}: trace root must be a JSON object"]
    meta = trace.get("metadata")
    if not isinstance(meta, dict):
        errors.append(f"{label}: missing or invalid 'metadata' object")
    else:
        for k in REQUIRED_META_KEYS:
            if k not in meta:
                errors.append(f"{label}: metadata missing '{k}'")
    steps = trace.get("steps")
    if not isinstance(steps, list):
        errors.append(f"{label}: missing or invalid 'steps' list")
    else:
        seen_ids: set[Any] = set()
        for idx, step in enumerate(steps):
            if not isinstance(step, dict):
                errors.append(f"{label}: step[{idx}] must be an object")
                continue
            for k in REQUIRED_STEP_KEYS:
                if k not in step:
                    errors.append(f"{label}: step[{idx}] missing '{k}'")
            aid = step.get("action_id")
            if aid in seen_ids:
                errors.append(f"{label}: duplicate action_id {aid!r} at step[{idx}]")
            seen_ids.add(aid)
    return errors


def diff_traces(baseline: dict[str, Any], candidate: dict[str, Any]) -> list[str]:
    diffs: list[str] = []
    diffs.extend(validate_trace(baseline, "baseline"))
    diffs.extend(validate_trace(candidate, "candidate"))
    if diffs:
        return diffs

    b_meta = baseline["metadata"]
    c_meta = candidate["metadata"]
    for k in REQUIRED_META_KEYS:
        if b_meta[k] != c_meta[k]:
            diffs.append(f"metadata.{k}: baseline={b_meta[k]!r} != candidate={c_meta[k]!r}")

    b_steps = baseline["steps"]
    c_steps = candidate["steps"]
    if len(b_steps) != len(c_steps):
        diffs.append(f"steps.length: baseline={len(b_steps)} != candidate={len(c_steps)}")

    for idx, (bs, cs) in enumerate(zip(b_steps, c_steps)):
        for k in REQUIRED_STEP_KEYS:
            if bs[k] != cs[k]:
                diffs.append(
                    f"step[{idx}] (action_id={bs.get('action_id')!r}).{k}: "
                    f"baseline={bs[k]!r} != candidate={cs[k]!r}"
                )

    return diffs


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Diff classic vs. Unreal deterministic replay traces.")
    parser.add_argument("baseline", type=pathlib.Path, help="Classic reference replay JSON")
    parser.add_argument("candidate", type=pathlib.Path, help="Bridged Unreal replay JSON")
    args = parser.parse_args(argv)

    baseline = json.loads(args.baseline.read_text(encoding="utf-8"))
    candidate = json.loads(args.candidate.read_text(encoding="utf-8"))
    diffs = diff_traces(baseline, candidate)
    if diffs:
        print(f"MISMATCH ({len(diffs)} differences):", file=sys.stderr)
        for d in diffs:
            print(f"  - {d}", file=sys.stderr)
        return 1

    print(f"OK: replay traces match ({len(baseline['steps'])} steps, seed={baseline['metadata']['seed']})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
