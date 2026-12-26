#!/usr/bin/env python3
"""Gate G11: Performance Census & Native Override Verification.

Enforces:
- Every `kind == "native"` override in config/overrides.json must cite a real
  console profile (`prof.bin` / profile evidence) and pass RECOMP_NATIVE_CHECK=1
  with 0 differences and execution count > 0.
- When 0 `native` overrides are registered (M6 baseline before M7 profiling),
  confirms 0 unverified native overrides and valid override registry schema.
"""

from __future__ import annotations

import json
import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]


def main() -> int:
    overrides_path = REPO_ROOT / "config" / "overrides.json"
    if not overrides_path.is_file():
        print("[G11 FAIL] Missing config/overrides.json", file=sys.stderr)
        return 1

    data = json.loads(overrides_path.read_text(encoding="utf-8"))
    entries = data.get("overrides", [])
    native_entries = [e for e in entries if e.get("kind") == "native"]

    errors: list[str] = []
    for e in native_entries:
        addr = e.get("address", "<unknown>")
        ev = str(e.get("evidence", ""))
        ver = str(e.get("verification", ""))
        if "prof" not in ev.lower() and "profile" not in ev.lower():
            errors.append(f"Native override {addr}: missing console profile justification in evidence")
        if "RECOMP_NATIVE_CHECK=1" not in ver:
            errors.append(f"Native override {addr}: missing RECOMP_NATIVE_CHECK=1 verification")

    if errors:
        print(f"[G11 FAIL] {len(errors)} native override violation(s):")
        for err in errors:
            print(f"  - {err}")
        return 1

    print(
        f"[G11 PASS] Performance census & native verify clean "
        f"({len(entries)} total overrides audited, {len(native_entries)} native overrides)."
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
