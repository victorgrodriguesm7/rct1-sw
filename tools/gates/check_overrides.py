#!/usr/bin/env python3
"""Gate G3: Override & Seed Provenance checker."""

from __future__ import annotations

import json
import re
import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
HEX_ADDR_RE = re.compile(r"^0x[0-9a-fA-F]{6,8}$")

REQUIRED_OVERRIDE_FIELDS = {
    "xbe_sha256",
    "address",
    "symbol",
    "kind",
    "reason",
    "evidence",
    "verification",
}


def main() -> int:
    errors: list[str] = []

    ov_path = REPO_ROOT / "config" / "overrides.json"
    seed_path = REPO_ROOT / "config" / "seed_functions.json"
    manifest_path = REPO_ROOT / "docs" / "binary-manifest.json"

    ov_data = json.loads(ov_path.read_text(encoding="utf-8"))
    seed_data = json.loads(seed_path.read_text(encoding="utf-8"))
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))

    allowed_kinds = set(ov_data.get("allowed_kinds", ["wrap", "replace", "native"]))
    overrides = ov_data.get("overrides", [])
    seen_addrs: set[tuple[str, str]] = set()

    # Build executable VA ranges for primary target
    exec_ranges: list[tuple[int, int]] = []
    for exe in manifest.get("executables", []):
        if exe.get("role") == "primary_target":
            for sec in exe.get("sections", []):
                if sec["name"] in {".text", "CODESEG", "DSOUND", "D3D", "D3DX", "XGRPH", "XPP"}:
                    va = int(sec["va"], 16)
                    vs = int(sec["vsize"], 16)
                    exec_ranges.append((va, va + vs))

    for i, ov in enumerate(overrides):
        missing = REQUIRED_OVERRIDE_FIELDS - set(ov.keys())
        if missing:
            errors.append(f"overrides[{i}]: missing required fields {sorted(missing)}")
            continue
        if ov["kind"] not in allowed_kinds:
            errors.append(f"overrides[{i}]: invalid kind '{ov['kind']}' (allowed: {sorted(allowed_kinds)})")
        if not HEX_ADDR_RE.match(ov["address"]):
            errors.append(f"overrides[{i}]: invalid address format '{ov['address']}'")
        key = (ov["xbe_sha256"].lower(), ov["address"].lower())
        if key in seen_addrs:
            errors.append(f"overrides[{i}]: duplicate override for {ov['address']}")
        seen_addrs.add(key)
        for field in ("reason", "evidence", "verification"):
            if not str(ov[field]).strip():
                errors.append(f"overrides[{i}]: empty '{field}'")

    seeds = seed_data.get("seeds", [])
    seen_seeds: set[str] = set()
    for i, s in enumerate(seeds):
        start = s.get("start", "")
        note = s.get("note", "")
        if not HEX_ADDR_RE.match(start):
            errors.append(f"seeds[{i}]: invalid start VA '{start}'")
            continue
        if not str(note).strip():
            errors.append(f"seeds[{i}] ({start}): empty note — every seed needs evidence")
        if start.lower() in seen_seeds:
            errors.append(f"seeds[{i}]: duplicate seed {start}")
        seen_seeds.add(start.lower())
        va = int(start, 16)
        end = s.get("end")
        if end is not None and (not isinstance(end, str) or not HEX_ADDR_RE.fullmatch(end)):
            errors.append(f"seeds[{i}]: invalid end VA {end!r}")
            continue
        limit = int(end, 16) if end else va + 1
        if limit <= va or not any(lo <= va < limit <= hi for lo, hi in exec_ranges):
            errors.append(f"seeds[{i}]: invalid extent in executable sections of primary target")

    # Verify every sub_XXXXXXXX override in src/overrides/ is registered
    ov_dir = REPO_ROOT / "src" / "overrides"
    if ov_dir.is_dir():
        reg_syms = {ov.get("symbol") for ov in overrides}
        for path in sorted(ov_dir.rglob("*.c")):
            text = path.read_text(encoding="utf-8", errors="replace")
            for m in re.finditer(r"\bvoid\s+(sub_[0-9A-Fa-f]{8})\s*\(", text):
                sym = m.group(1)
                if sym not in reg_syms:
                    errors.append(
                        f"{path.relative_to(REPO_ROOT).as_posix()}: unregistered override '{sym}' (add to config/overrides.json)"
                    )

    if errors:
        print(f"[G3 FAIL] {len(errors)} override/seed provenance error(s):")
        for e in errors:
            print(f"  - {e}")
        return 1

    print(
        f"[G3 PASS] Override & seed provenance valid "
        f"({len(overrides)} overrides, {len(seeds)} seeds, {len(exec_ranges)} exec ranges checked)."
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
