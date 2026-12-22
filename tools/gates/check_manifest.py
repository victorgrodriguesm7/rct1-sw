#!/usr/bin/env python3
"""Gate G1: Manifest & Config Integrity checker."""

from __future__ import annotations

import argparse
import hashlib
import json
import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        while chunk := f.read(1024 * 1024):
            h.update(chunk)
    return h.hexdigest()


def load_json(rel: str, errors: list[str]) -> dict | None:
    p = REPO_ROOT / rel
    if not p.is_file():
        errors.append(f"Missing required JSON file: {rel}")
        return None
    try:
        return json.loads(p.read_text(encoding="utf-8"))
    except json.JSONDecodeError as exc:
        errors.append(f"Invalid JSON in {rel}: {exc}")
        return None


def main() -> int:
    parser = argparse.ArgumentParser(description="Gate G1: Manifest & Config Integrity")
    parser.add_argument(
        "--ci",
        action="store_true",
        help="CI mode: do not require local work/ game files to exist on disk",
    )
    args = parser.parse_args()

    errors: list[str] = []
    verified_local = 0

    project = load_json("config/project.json", errors)
    gates = load_json("config/gates.json", errors)
    overrides = load_json("config/overrides.json", errors)
    seeds = load_json("config/seed_functions.json", errors)
    scenarios = load_json("config/oracle/scenarios.json", errors)
    ram_regions = load_json("config/oracle/ram-regions.json", errors)
    manifest = load_json("docs/binary-manifest.json", errors)

    if project and manifest:
        pt = project.get("primary_target", {})
        primary_sha = pt.get("sha256", "").lower()
        exes = {e["file"]: e for e in manifest.get("executables", [])}
        primary_exe = exes.get(pt.get("filename", ""))
        if not primary_exe:
            errors.append(
                f"Primary target {pt.get('filename')} not found in docs/binary-manifest.json"
            )
        elif primary_exe.get("sha256", "").lower() != primary_sha:
            errors.append("Primary target SHA-256 mismatch between project.json and binary-manifest.json")

        for cfg_name, cfg in (
            ("config/seed_functions.json", seeds),
            ("config/oracle/scenarios.json", scenarios),
            ("config/oracle/ram-regions.json", ram_regions),
        ):
            if cfg and cfg.get("xbe_sha256", "").lower() != primary_sha:
                errors.append(f"{cfg_name} xbe_sha256 does not match config/project.json")

        # If local work/ exists (and not --ci), verify pinned hashes on disk
        work_dir = REPO_ROOT / "work"
        if work_dir.is_dir() and not args.ci:
            for exe in manifest.get("executables", []):
                relp = exe.get("local_relpath")
                if not relp:
                    continue
                p = REPO_ROOT / relp
                if p.is_file():
                    actual = sha256_file(p)
                    if actual.lower() != exe["sha256"].lower():
                        errors.append(f"Local file hash mismatch: {relp}")
                    else:
                        verified_local += 1

    if gates:
        ids = [g.get("id") for g in gates.get("gates", [])]
        if len(ids) != len(set(ids)):
            errors.append("Duplicate gate IDs in config/gates.json")
        if not ids:
            errors.append("config/gates.json defines zero gates")

    if overrides and "overrides" not in overrides:
        errors.append("config/overrides.json missing 'overrides' list")

    if errors:
        print(f"[G1 FAIL] {len(errors)} manifest/config error(s):")
        for e in errors:
            print(f"  - {e}")
        return 1

    local_note = (
        f", {verified_local} local XBE hashes verified"
        if verified_local
        else (", CI mode (local work/ skipped)" if args.ci else ", no local work/ files checked")
    )
    print(f"[G1 PASS] All 7 manifest/config files valid{local_note}.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
