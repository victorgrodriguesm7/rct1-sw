#!/usr/bin/env python3
"""Run rct1-sw quality gates up to a requested tier.

Usage:
    python tools/gates/run_gates.py --tier static
    python tools/gates/run_gates.py --tier static --ci
"""

from __future__ import annotations

import argparse
import json
import subprocess
import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]


def main() -> int:
    parser = argparse.ArgumentParser(description="Run rct1-sw quality gates")
    parser.add_argument(
        "--tier",
        default="static",
        choices=["static", "lift", "oracle", "pc", "switch"],
        help="Cumulative gate tier to run (default: static)",
    )
    parser.add_argument(
        "--ci",
        action="store_true",
        help="Pass --ci to gates that support CI mode without local game files",
    )
    args = parser.parse_args()

    cfg = json.loads((REPO_ROOT / "config" / "gates.json").read_text(encoding="utf-8"))
    project = json.loads((REPO_ROOT / "config" / "project.json").read_text(encoding="utf-8"))
    tiers = cfg["tiers"]
    max_idx = tiers.index(args.tier)

    selected = [g for g in cfg["gates"] if tiers.index(g["tier"]) <= max_idx]
    print(
        f"=== rct1-sw Quality Gates | tier={args.tier} | "
        f"milestone={project['current_milestone']} | gates={len(selected)} ==="
    )

    passed = 0
    failed = 0
    unimplemented = 0

    for g in selected:
        cmd = g.get("command")
        if not cmd:
            print(f"[{g['id']} PENDING] {g['name']} (active from {g['min_milestone']})")
            unimplemented += 1
            continue

        run_cmd = list(cmd)
        if run_cmd[0] == "python":
            run_cmd[0] = sys.executable
        if args.ci and g["id"] == "G1":
            run_cmd.append("--ci")

        res = subprocess.run(run_cmd, cwd=REPO_ROOT)
        if res.returncode == 0:
            passed += 1
        else:
            failed += 1

    print(
        f"=== Summary: {passed} passed, {failed} failed, {unimplemented} pending (not yet wired) ==="
    )
    if failed > 0:
        return 1
    if passed == 0:
        print("ERROR: zero gates executed — refusing to report success.", file=sys.stderr)
        return 1
    if args.tier != "static" and unimplemented > 0:
        print(
            f"ERROR: tier '{args.tier}' requested but {unimplemented} gate(s) are not implemented yet.",
            file=sys.stderr,
        )
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
