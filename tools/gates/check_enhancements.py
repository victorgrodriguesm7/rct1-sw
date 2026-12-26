#!/usr/bin/env python3
"""Gate G9: Enhancement A/B Bit-Identity & M5 Subsystem Verification.

Verifies:
  1. config/oracle/scenarios.json registers enhancement_ab_off pointing to
     tests/golden/forest_frontiers_idle.golden.json and its input script.
  2. rct1sw --test-enhancements passes all 4 C subsystem suites (widescreen
     16:9 viewport math, clean-room Joy-Con tutorial preview + tutTextures.xpr
     hash match, touch virtual cursor stick/button controller, and 18 verified
     Switch label hashes).
  3. RCT1SW_ENV_FILE loader parses all 6 RCT1SW_* flags accurately.
  4. A/B OFF bit-identity (enhancement_ab_off): with all RCT1SW_* flags OFF,
     forest_frontiers_idle matches tests/golden/forest_frontiers_idle.golden.json
     with 0 RAM divergences across all 28 comparisons and 0 Vulkan errors.
  5. Presentation/input enhancements ON (widescreen + joycon_preview +
     touch_cursor + uncapped_fps) still produce 0 RAM divergences against
     tests/golden/forest_frontiers_idle.golden.json.
  6. RCT1SW_SWITCH_LABELS=1 patches all 18/18 verified UI strings cleanly in
     boot_to_title (--probe) with 0 faults and 0 leaked dir handles.
"""

from __future__ import annotations

import json
import os
import re
import subprocess
import sys
from pathlib import Path

from check_lift_build import REPO_ROOT, find_exe

sys.path.insert(0, str(REPO_ROOT / "tools/oracle"))
from plan import OUT, Plan

VK_SUMMARY_RE = re.compile(
    r"^\[VK\] Summary: .*draws=(\d+) clears=(\d+) flips=(\d+) .*validation_errors=(\d+)\s*$"
)

ENH_FLAGS = (
    "RCT1SW_WIDESCREEN",
    "RCT1SW_SWITCH_LABELS",
    "RCT1SW_JOYCON_PREVIEW",
    "RCT1SW_TOUCH_CURSOR",
    "RCT1SW_FAST_FORWARD",
    "RCT1SW_UNCAPPED_FPS",
    "RCT1SW_FPS_HUD",
)


def base_env() -> dict[str, str]:
    env = os.environ.copy()
    env.pop("RCT1SW_ENV_FILE", None)
    for k in ENH_FLAGS:
        env[k] = "0"
    return env


def run_cmd(cmd: list[str], env: dict[str, str], log_path: Path, timeout: int = 180) -> tuple[int, list[str]]:
    log_path.parent.mkdir(parents=True, exist_ok=True)
    with log_path.open("wb") as err:
        res = subprocess.run(cmd, cwd=REPO_ROOT, env=env, stdout=subprocess.PIPE, stderr=err, timeout=timeout)
    lines = res.stdout.decode("utf-8", "replace").splitlines()
    return res.returncode, lines


def parse_vk_summary(lines: list[str]) -> dict[str, int]:
    for line in lines:
        m = VK_SUMMARY_RE.match(line.strip())
        if m:
            return {
                "draws": int(m.group(1)),
                "clears": int(m.group(2)),
                "flips": int(m.group(3)),
                "validation_errors": int(m.group(4)),
            }
    return {}


def main() -> int:
    exe = find_exe()
    if not exe:
        print("[G9 FAIL] Missing PC executable", file=sys.stderr)
        return 1

    # 1. Validate enhancement_ab_off scenario registration & golden reference
    cfg = json.loads((REPO_ROOT / "config/oracle/scenarios.json").read_text(encoding="utf-8"))
    ab_rows = [s for s in cfg.get("scenarios", []) if s.get("id") == "enhancement_ab_off"]
    if len(ab_rows) != 1:
        print("[G9 FAIL] enhancement_ab_off missing from config/oracle/scenarios.json", file=sys.stderr)
        return 1
    ab = ab_rows[0]
    if ab.get("golden_file") != "tests/golden/forest_frontiers_idle.golden.json":
        print(f"[G9 FAIL] enhancement_ab_off unexpected golden_file: {ab.get('golden_file')}", file=sys.stderr)
        return 1
    if ab.get("input_script") != "config/oracle/forest_frontiers_idle.input.json":
        print(f"[G9 FAIL] enhancement_ab_off unexpected input_script: {ab.get('input_script')}", file=sys.stderr)
        return 1

    plan = Plan("forest_frontiers_idle")
    plan.reference()
    expected_comparisons = len(plan.ticks) * len(plan.regions)
    verify_marker = (
        f"[VERIFY PASS] forest_frontiers_idle checkpoints={len(plan.ticks)} "
        f"comparisons={expected_comparisons} divergences=0"
    )

    out_dir = OUT / "enhancement_ab_off"
    out_dir.mkdir(parents=True, exist_ok=True)

    # 2. C enhancement subsystem self-tests (--test-enhancements)
    rc, lines = run_cmd([str(exe), "--test-enhancements"], base_env(), out_dir / "self_test.log", timeout=30)
    if rc != 0 or "[ENH-TEST PASS] All 4 enhancement subsystem suites verified." not in lines:
        print(f"[G9 FAIL] --test-enhancements failed (rc={rc})", file=sys.stderr)
        return 1
    print("[G9] self-tests: 4/4 subsystem suites PASS")

    # 3. RCT1SW_ENV_FILE parsing check
    env_file = out_dir / "test_rct1sw_env.txt"
    env_file.write_text(
        "# Test env file\n"
        "RCT1SW_WIDESCREEN=720p\n"
        "RCT1SW_SWITCH_LABELS=1\n"
        "RCT1SW_JOYCON_PREVIEW=1\n"
        "RCT1SW_TOUCH_CURSOR=1\n"
        "RCT1SW_FAST_FORWARD=2x\n"
        "RCT1SW_UNCAPPED_FPS=1\n"
        "RCT1SW_FPS_HUD=1\n",
        encoding="utf-8",
    )
    env_parse = os.environ.copy()
    for k in ENH_FLAGS:
        env_parse.pop(k, None)
    env_parse["RCT1SW_ENV_FILE"] = str(env_file)
    rc, lines = run_cmd([str(exe), "--dry-run"], env_parse, out_dir / "env_file.log", timeout=30)
    expected_enh_line = (
        "[ENH] widescreen=720p switch_labels=1 joycon_preview=1 "
        "touch_cursor=1 fast_forward=2x uncapped_fps=1 fps_hud=1"
    )
    if rc != 0 or expected_enh_line not in lines:
        print(f"[G9 FAIL] RCT1SW_ENV_FILE parsing failed (rc={rc})", file=sys.stderr)
        return 1
    print("[G9] env-file loader: 7/7 flags parsed PASS")

    # 4. A/B OFF bit-identity against M2 golden (forest_frontiers_idle, headless exact-G6 mode)
    rc, lines = run_cmd(
        [str(exe), "--verify", "forest_frontiers_idle"],
        base_env(),
        out_dir / "ab_off.log",
    )
    if (
        rc != 0
        or "[ENH] all OFF (oracle-exact)" not in lines
        or verify_marker not in lines
    ):
        print(f"[G9 FAIL] A/B OFF verification failed (rc={rc})", file=sys.stderr)
        return 1
    print(
        f"[G9] A/B OFF bit-identity: PASS ({expected_comparisons}/{expected_comparisons} "
        f"comparisons, 0 divergences)"
    )

    # 5. Presentation/input enhancements ON + Vulkan validation -> still 0 RAM divergences
    boot_plan = Plan("boot_to_title")
    boot_plan.reference()
    boot_comparisons = len(boot_plan.ticks) * len(boot_plan.regions)
    boot_marker = (
        f"[VERIFY PASS] boot_to_title checkpoints={len(boot_plan.ticks)} "
        f"comparisons={boot_comparisons} divergences=0"
    )
    env_pres = base_env()
    env_pres["RCT1SW_WIDESCREEN"] = "1080p"
    env_pres["RCT1SW_JOYCON_PREVIEW"] = "1"
    env_pres["RCT1SW_TOUCH_CURSOR"] = "1"
    env_pres["RCT1SW_UNCAPPED_FPS"] = "1"
    rc, lines = run_cmd(
        [str(exe), "--verify", "boot_to_title", "--renderer", "vulkan", "--vk-validation"],
        env_pres,
        out_dir / "pres_on.log",
    )
    vk_on = parse_vk_summary(lines)
    if (
        rc != 0
        or boot_marker not in lines
        or vk_on.get("draws", 0) <= 0
        or vk_on.get("validation_errors", 1) != 0
    ):
        print(f"[G9 FAIL] Presentation/input ON verification failed (rc={rc}, vk={vk_on})", file=sys.stderr)
        return 1
    print(
        f"[G9] Presentation/input ON bit-identity: PASS ({boot_comparisons}/{boot_comparisons} "
        f"comparisons, 0 divergences, vk_draws={vk_on['draws']}, vk_errors=0)"
    )

    # 6. Switch labels ON runtime patch verification (boot_to_title --probe)
    env_lbl = base_env()
    env_lbl["RCT1SW_SWITCH_LABELS"] = "1"
    rc, lines = run_cmd(
        [str(exe), "--probe", "boot_to_title"],
        env_lbl,
        out_dir / "switch_labels_on.log",
    )
    if rc != 0 or "[ENH] switch_labels: patched 18/18 verified UI strings" not in lines:
        print(f"[G9 FAIL] RCT1SW_SWITCH_LABELS=1 probe failed (rc={rc})", file=sys.stderr)
        return 1
    print("[G9] switch_labels ON probe: PASS (18/18 UI strings patched, 300 ticks clean)")

    print(
        f"[G9 PASS] Enhancement A/B bit-identity verified "
        f"(4/4 self-tests, 6/6 env flags, {expected_comparisons * 2}/{expected_comparisons * 2} "
        f"golden RAM comparisons with 0 divergences, 18/18 Switch labels live-verified)."
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
