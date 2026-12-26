#!/usr/bin/env python3
"""Gate G10: Switch Hardware & Horizon Safety audit.

Checks:
1. All Horizon safety invariants in source & toolchain:
   - Guest RAM via svcCreateCodeMemory + svcControlCodeMemory + svcMapMemory
   - Static .bss IPC bounce buffer in NtReadFile / NtWriteFile
   - AArch64 unaligned atomic spinlock fallback in recomp_types.h & win32_compat.c
   - Audio thread priority 0x2B in apu_core.c
   - Core 0-2 thread spreading (never OS core 3) in win32_compat.c & switch_nx.c
   - Directory handle cleanup (xbox_dir_context_drop) on NtClose
   - RAM-buffered `log:` devoptab, __libnx_exception_handler, rct1sw_env.txt loader
   - Gate G5 strict FP/aliasing flags in switch/toolchain-switch.cmake
2. Runtime Horizon safety self-test (`rct1sw --test-nx-safety`).
3. Compiled Nintendo Switch NRO (`build-switch/rct1sw.nro`) with valid NRO0 header.
4. Real-hardware telemetry confirmation (`tests/golden/switch_hardware.json`).
"""

from __future__ import annotations

import argparse
import json
import subprocess
import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]


def check_patterns(rel_path: str, patterns: list[str], errors: list[str]) -> int:
    path = REPO_ROOT / rel_path
    if not path.is_file():
        errors.append(f"Missing required file: {rel_path}")
        return 0
    text = path.read_text(encoding="utf-8", errors="replace")
    hits = 0
    for pat in patterns:
        if pat in text:
            hits += 1
        else:
            errors.append(f"{rel_path}: missing required Horizon safety symbol/flag '{pat}'")
    return hits


def find_pc_exe() -> Path | None:
    candidates = [
        REPO_ROOT / "build" / "Release" / "rct1sw.exe",
        REPO_ROOT / "build" / "rct1sw.exe",
        REPO_ROOT / "build" / "rct1sw",
    ]
    for c in candidates:
        if c.is_file():
            return c
    return None


def main() -> int:
    parser = argparse.ArgumentParser(description="Gate G10: Switch Hardware & Horizon Safety")
    parser.add_argument(
        "--host-only",
        action="store_true",
        help="Run static Horizon safety audit + PC self-tests without requiring NRO/hardware confirmation",
    )
    args = parser.parse_args()

    errors: list[str] = []
    checks = 0

    # 1. Source & toolchain Horizon safety invariants
    checks += check_patterns(
        "third_party/xboxrecomp/src/platform/win32_compat.c",
        [
            "svcCreateCodeMemory",
            "svcControlCodeMemory",
            "svcMapMemory",
            "g_recomp_unaligned_atomic_lock",
            "svcSetThreadCoreMask",
            "0x2Bu",
        ],
        errors,
    )
    checks += check_patterns(
        "third_party/xboxrecomp/templates/runtime/recomp_types.h",
        [
            "g_recomp_unaligned_atomic_lock",
            "recomp_atomic_add32_a64",
            "recomp_atomic_cas32_a64",
            "recomp_atomic_cas64_a64",
        ],
        errors,
    )
    checks += check_patterns(
        "third_party/xboxrecomp/src/kernel/kernel_file.c",
        [
            "s_nx_ipc_bounce",
            "XBOX_NX_IPC_BOUNCE_SIZE",
            "xbox_dir_context_drop",
        ],
        errors,
    )
    checks += check_patterns(
        "third_party/xboxrecomp/src/apu/apu_core.c",
        [
            "svcSetThreadPriority(CUR_THREAD_HANDLE, 0x2B)",
            "svcSetThreadCoreMask(CUR_THREAD_HANDLE, 2, (1u << 2))",
        ],
        errors,
    )
    checks += check_patterns(
        "src/platform/switch_nx.c",
        [
            "s_nx_log_devoptab",
            "__libnx_exception_handler",
            "appletGetAppletType",
            "rct1sw_load_env_file",
            "RCT1SW_NX_AUDIO_PRIORITY",
            "RCT1SW_NX_VALID_CORE_MASK",
        ],
        errors,
    )
    checks += check_patterns(
        "switch/toolchain-switch.cmake",
        [
            "aarch64-none-elf-gcc",
            "-D__SWITCH__",
            "-fno-strict-aliasing",
            "-ffp-contract=off",
            "-fno-fast-math",
            "nacptool",
            "elf2nro",
        ],
        errors,
    )
    for script in ("switch/build_switch.sh", "switch/build_switch.ps1", "switch/rct1sw_env.txt.example"):
        if (REPO_ROOT / script).is_file():
            checks += 1
        else:
            errors.append(f"Missing Switch deliverable: {script}")

    # 2. Run PC Horizon safety self-test
    exe = find_pc_exe()
    if exe is None:
        errors.append("PC host executable not built (run cmake --build build --config Release)")
    else:
        res = subprocess.run(
            [str(exe), "--test-nx-safety"],
            cwd=REPO_ROOT,
            capture_output=True,
            text=True,
        )
        if res.returncode != 0:
            errors.append(
                f"Horizon safety self-test failed (rc={res.returncode}): {res.stderr.strip() or res.stdout.strip()}"
            )
        else:
            checks += 3  # ram_log_ring, core_mask, unaligned_atomics

    # 3. Check compiled Switch NRO & real-hardware telemetry (unless --host-only)
    nro_path = REPO_ROOT / "build-switch" / "rct1sw.nro"
    nro_ok = False
    if nro_path.is_file():
        hdr = nro_path.read_bytes()[:0x20]
        if len(hdr) >= 0x14 and hdr[0x10:0x14] == b"NRO0":
            nro_ok = True
            checks += 1
        else:
            errors.append(f"{nro_path} exists but lacks valid NRO0 magic at offset 0x10")
    elif not args.host_only:
        errors.append(
            "Switch NRO not built yet (build-switch/rct1sw.nro missing — build via switch/build_switch.sh or switch/build_switch.ps1)"
        )

    hw_report = REPO_ROOT / "tests" / "golden" / "switch_hardware.json"
    hw_ok = False
    if hw_report.is_file():
        try:
            hw = json.loads(hw_report.read_text(encoding="utf-8"))
            if hw.get("verified_on_real_hardware") is True and hw.get("unaligned_atomic_faults", 1) == 0 and hw.get("dir_handle_leaks", 1) == 0:
                hw_ok = True
                checks += 1
            else:
                errors.append("tests/golden/switch_hardware.json present but does not confirm clean real-hardware pass")
        except Exception as exc:
            errors.append(f"Invalid tests/golden/switch_hardware.json: {exc}")
    elif not args.host_only:
        errors.append(
            "Real Switch hardware verification pending (tests/golden/switch_hardware.json not recorded yet)"
        )

    if errors:
        print(f"[G10 FAIL] {len(errors)} issue(s) ({checks} safety checks passed):")
        for e in errors:
            print(f"  - {e}")
        return 1

    mode = "host-only" if args.host_only else f"nro={'OK' if nro_ok else 'skip'}, hardware={'OK' if hw_ok else 'skip'}"
    print(f"[G10 PASS] Switch Horizon safety verified ({checks} checks passed, {mode}).")
    return 0


if __name__ == "__main__":
    sys.exit(main())
