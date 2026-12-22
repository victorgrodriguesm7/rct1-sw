#!/usr/bin/env python3
"""Gate G2: Anti-Drift & Anti-Theatre Linter.

Scans src/ (excluding src/platform/) and tests/ for:
  1. Wall-clock timers, host RNG, and float delta-time physics in simulation/override code.
  2. Unbacked @guest / @rom provenance comments (must reference a registered override/evidence).
  3. Bare 'drift-ok' suppressions without an explicit reason.
  4. Parity/oracle/golden tests that do not load an oracle golden digest (anti-tautology).
"""

from __future__ import annotations

import json
import re
import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]

CODE_EXTS = {".c", ".h", ".cpp", ".hpp", ".cc", ".py"}

FORBIDDEN_SIM_PATTERNS = [
    (re.compile(r"\b(gettimeofday|clock_gettime|GetTickCount64?|time\s*\(\s*NULL\s*\)|SDL_GetTicks64?|SDL_GetPerformanceCounter)\b"),
     "Wall-clock timer in non-platform code"),
    (re.compile(r"\b(rand\s*\(|srand\s*\(|random\s*\(|arc4random|std::mt19937|random\.random\s*\(|random\.randint\s*\()"),
     "Host RNG in non-platform code"),
    (re.compile(r"\b(delta_time|frame_dt|dt_sec)\b"),
     "Float delta-time variable in non-platform code"),
]

DRIFT_OK_RE = re.compile(r"drift-ok(?:\s*:\s*(\S.*))?")
PROVENANCE_RE = re.compile(r"@(?:guest|rom)\s+(0x[0-9a-fA-F]+)")


def load_registered_addresses() -> set[str]:
    ov_path = REPO_ROOT / "config" / "overrides.json"
    addrs: set[str] = set()
    if ov_path.is_file():
        data = json.loads(ov_path.read_text(encoding="utf-8"))
        for item in data.get("overrides", []):
            if "address" in item:
                addrs.add(item["address"].lower())
    return addrs


def main() -> int:
    errors: list[str] = []
    scanned_files = 0
    scanned_lines = 0
    registered_addrs = load_registered_addresses()

    # 1. Scan src/ (excluding src/platform/)
    src_dir = REPO_ROOT / "src"
    if src_dir.is_dir():
        for path in sorted(src_dir.rglob("*")):
            if not path.is_file() or path.suffix.lower() not in CODE_EXTS:
                continue
            rel = path.relative_to(REPO_ROOT).as_posix()
            if rel.startswith("src/platform/"):
                continue
            scanned_files += 1
            for lineno, line in enumerate(path.read_text(encoding="utf-8", errors="replace").splitlines(), 1):
                scanned_lines += 1
                m_ok = DRIFT_OK_RE.search(line)
                if m_ok:
                    if not m_ok.group(1):
                        errors.append(f"{rel}:{lineno}: bare 'drift-ok' without ': <reason>'")
                    continue

                for rx, msg in FORBIDDEN_SIM_PATTERNS:
                    if rx.search(line):
                        errors.append(f"{rel}:{lineno}: {msg}")

                for pm in PROVENANCE_RE.finditer(line):
                    addr = pm.group(1).lower()
                    if addr not in registered_addrs:
                        errors.append(
                            f"{rel}:{lineno}: provenance theatre — @guest/@rom {addr} not registered in config/overrides.json"
                        )

    # 2. Scan tests/ for tautological parity tests
    tests_dir = REPO_ROOT / "tests"
    if tests_dir.is_dir():
        for path in sorted(tests_dir.rglob("*")):
            if not path.is_file() or path.suffix.lower() not in CODE_EXTS:
                continue
            rel = path.relative_to(REPO_ROOT).as_posix()
            scanned_files += 1
            text = path.read_text(encoding="utf-8", errors="replace")
            scanned_lines += len(text.splitlines())
            lname = path.name.lower()
            if any(k in lname for k in ("parity", "oracle", "golden")):
                if "tests/golden" not in text and ".golden.json" not in text:
                    errors.append(
                        f"{rel}: parity/oracle test does not load a golden digest from tests/golden/ (possible tautology)"
                    )

    if errors:
        print(f"[G2 FAIL] {len(errors)} drift/theatre violation(s) ({scanned_files} files, {scanned_lines} lines):")
        for e in errors:
            print(f"  - {e}")
        return 1

    print(f"[G2 PASS] Zero drift/theatre violations ({scanned_files} code files, {scanned_lines} lines scanned).")
    return 0


if __name__ == "__main__":
    sys.exit(main())
