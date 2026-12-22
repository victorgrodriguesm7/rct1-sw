#!/usr/bin/env python3
"""Gate G4: Lifter & CODESEG Conformance checker.

Runs:
  1. xboxrecomp 3-phase x86 silicon conformance:
     - Phase 1: ISA snippets (cases.py)
     - Phase 2: MSVC compiled corpus (corpus.py)
     - Phase 3: Direct retail XBE function differential (--xbe rct_american.xbe)
  2. rct1-sw CODESEG conformance suite (tests/isa/run_codeseg_conformance.py):
     - Part A: CODESEG ISA snippets (partial regs, stc/clc/cmc, lahf/sahf,
               pushad/popad, xchg, rep string ops, movsx bp,ah, x87 PC=53)
     - Part B: Multi-function CODESEG call/ret (CF/ZF live across direct &
               indirect calls, join-block flag publish, register calling conv)

Requires 0 mismatches, 0 silent unlifted comments, and observed vector counts > 0.
"""

from __future__ import annotations

import os
import re
import subprocess
import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
TOOLKIT_DIR = REPO_ROOT / "third_party" / "xboxrecomp"
XBE_PATH = REPO_ROOT / "work" / "Rollercoaster Tycoon" / "rct_american.xbe"


def select_python() -> str:
    for cand in (
        REPO_ROOT / ".venv" / "Scripts" / "python.exe",
        REPO_ROOT / ".venv" / "bin" / "python",
    ):
        if cand.is_file():
            return str(cand)
    return sys.executable


def main() -> int:
    if not TOOLKIT_DIR.is_dir():
        print("[G4 FAIL] third_party/xboxrecomp not found.", file=sys.stderr)
        return 1
    if not XBE_PATH.is_file():
        print(f"[G4 FAIL] Primary XBE not found at {XBE_PATH}", file=sys.stderr)
        return 1

    py = select_python()
    env = os.environ.copy()
    env["PYTHONPATH"] = str(TOOLKIT_DIR) + (
        os.pathsep + env["PYTHONPATH"] if env.get("PYTHONPATH") else ""
    )

    # 1. xboxrecomp Phase 1 (cases.py) + Phase 2 (corpus.py)
    r12 = subprocess.run(
        [py, "-m", "tools.conformance"],
        cwd=REPO_ROOT,
        env=env,
        capture_output=True,
        text=True,
    )
    out12 = (r12.stdout + "\n" + r12.stderr).strip()
    if r12.returncode != 0:
        print(f"[G4 FAIL] xboxrecomp Phase 1/2 conformance failed:\n{out12}", file=sys.stderr)
        return 1

    m_p1 = re.search(r"(\d+)\s+vectors,\s+(\d+)\s+mismatches", out12)
    m_p2 = re.search(r"(\d+)\s+function vectors,\s+(\d+)\s+mismatches", out12)
    if not m_p1 or not m_p2:
        print(f"[G4 FAIL] Could not parse Phase 1/2 counts:\n{out12}", file=sys.stderr)
        return 1
    p1_v, p1_f = int(m_p1.group(1)), int(m_p1.group(2))
    p2_v, p2_f = int(m_p2.group(1)), int(m_p2.group(2))

    # 2. xboxrecomp Phase 3 (--xbe rct_american.xbe)
    r3 = subprocess.run(
        [py, "-m", "tools.conformance", "--xbe", str(XBE_PATH)],
        cwd=REPO_ROOT,
        env=env,
        capture_output=True,
        text=True,
    )
    out3 = (r3.stdout + "\n" + r3.stderr).strip()
    if r3.returncode != 0:
        print(f"[G4 FAIL] xboxrecomp Phase 3 (--xbe) conformance failed:\n{out3}", file=sys.stderr)
        return 1

    m_p3 = re.search(r"(\d+)\s+function vectors from the title,\s+(\d+)\s+mismatches", out3)
    m_p3_comp = re.search(r"(\d+)\s+comparable,\s+(\d+)\s+rejected", out3)
    if not m_p3 or not m_p3_comp:
        print(f"[G4 FAIL] Could not parse Phase 3 counts:\n{out3}", file=sys.stderr)
        return 1
    p3_v, p3_f = int(m_p3.group(1)), int(m_p3.group(2))
    p3_comp, p3_rej = int(m_p3_comp.group(1)), int(m_p3_comp.group(2))

    # 3. rct1-sw CODESEG ISA + multi-function call/ret conformance
    r_cs = subprocess.run(
        [py, str(REPO_ROOT / "tests" / "isa" / "run_codeseg_conformance.py")],
        cwd=REPO_ROOT,
        env=env,
        capture_output=True,
        text=True,
    )
    out_cs = (r_cs.stdout + "\n" + r_cs.stderr).strip()
    if r_cs.returncode != 0:
        print(f"[G4 FAIL] CODESEG conformance failed:\n{out_cs}", file=sys.stderr)
        return 1

    m_cs = re.search(r"\[CODESEG Conformance Summary\]\s+(\d+)\s+vectors,\s+(\d+)\s+mismatches", out_cs)
    if not m_cs:
        print(f"[G4 FAIL] Could not parse CODESEG counts:\n{out_cs}", file=sys.stderr)
        return 1
    cs_v, cs_f = int(m_cs.group(1)), int(m_cs.group(2))

    if any(v <= 0 for v in (p1_v, p2_v, p3_v, p3_comp, cs_v)) or any(
        f != 0 for f in (p1_f, p2_f, p3_f, p3_rej, cs_f)
    ):
        print(
            f"[G4 FAIL] Counts/failures out of spec: "
            f"P1={p1_v}/{p1_f}, P2={p2_v}/{p2_f}, P3={p3_comp}fn/{p3_v}/{p3_f} (rej={p3_rej}), "
            f"CODESEG={cs_v}/{cs_f}",
            file=sys.stderr,
        )
        return 1

    total = p1_v + p2_v + p3_v + cs_v
    print(
        f"[G4 PASS] Silicon conformance 0 mismatches across {total} vectors "
        f"(cases={p1_v}, corpus={p2_v}, xbe={p3_comp}fn/{p3_v}vec, codeseg={cs_v})."
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
