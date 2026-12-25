#!/usr/bin/env python3
"""Gate G7: Visual & Framebuffer Parity checker.

Verifies across all finalized oracle scenarios:
  1. Committed tests/golden/<scenario>.visual.json metadata matches the scenario plan.
  2. PC host passes --verify with both --renderer cpu and --renderer vulkan --vk-validation
     (0 RAM divergences, Vulkan draws > 0, validation_errors == 0).
  3. CPU presenter vs Vulkan renderer frames match within tight pixel MAE budget
     at every checkpoint, with non-black rendered output.
  4. When local xemu reference frames (work/oracle_out/<scenario>/<tick>/xemu_frame.ppm)
     exist, verifies their SHA-256 against tests/golden/<scenario>.visual.json and
     checks Vulkan vs xemu pixel MAE.
"""

from __future__ import annotations

import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

from check_lift_build import REPO_ROOT, find_exe

sys.path.insert(0, str(REPO_ROOT / "tools/oracle"))
from plan import FINAL, OUT, Plan

VK_SUMMARY_RE = re.compile(
    r"^\[VK\] Summary: .*draws=(\d+) clears=(\d+) flips=(\d+) .*validation_errors=(\d+)\s*$"
)

MAX_CPU_VK_MAE = 5.0
MAX_XEMU_VK_MAE = 12.0
MIN_NON_BLACK_RATIO = 0.05


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        while chunk := f.read(1024 * 1024):
            h.update(chunk)
    return h.hexdigest()


def read_ppm_rgb(path: Path) -> tuple[int, int, bytes]:
    data = path.read_bytes()
    tokens: list[bytes] = []
    pos = 0
    n = len(data)
    while len(tokens) < 4 and pos < n:
        while pos < n and data[pos] in b" \t\r\n":
            pos += 1
        if pos < n and data[pos] == ord("#"):
            while pos < n and data[pos] != ord("\n"):
                pos += 1
            continue
        start = pos
        while pos < n and data[pos] not in b" \t\r\n#":
            pos += 1
        if pos > start:
            tokens.append(data[start:pos])
    if len(tokens) != 4 or tokens[0] != b"P6" or tokens[3] != b"255":
        raise ValueError(f"Unsupported PPM header in {path}")
    w, h = int(tokens[1]), int(tokens[2])
    if pos < n and data[pos] in b" \t\r\n":
        pos += 1
    rgb = data[pos:]
    expected = w * h * 3
    if len(rgb) != expected:
        raise ValueError(f"Truncated PPM {path}: got {len(rgb)} bytes, expected {expected}")
    return w, h, rgb


def frame_mae(a: bytes, b: bytes) -> float:
    total = sum(abs(x - y) for x, y in zip(a, b))
    return total / len(a)


def non_black_ratio(rgb: bytes) -> float:
    pixels = len(rgb) // 3
    non_black = 0
    for i in range(0, len(rgb), 3):
        if rgb[i] or rgb[i + 1] or rgb[i + 2]:
            non_black += 1
    return non_black / pixels if pixels else 0.0


def load_visual_golden(plan: Plan) -> dict[int, dict]:
    vpath = REPO_ROOT / "tests" / "golden" / f"{plan.name}.visual.json"
    if not vpath.is_file():
        raise ValueError(f"Missing visual golden: {vpath.relative_to(REPO_ROOT)}")
    data = json.loads(vpath.read_text(encoding="utf-8"))
    for key in ("scenario_id", "xbe_sha256", "input_sha256", "regions_sha256", "boundary_va", "oracle_tool"):
        if str(data.get(key, "")).lower() != str(plan.metadata[key]).lower():
            raise ValueError(f"{vpath.name}: {key} mismatch")
    frames = {}
    for entry in data.get("frames", []):
        tick = int(entry["tick"])
        sha = entry.get("xemu_ppm_sha256", "")
        if len(sha) != 64 or any(c not in "0123456789abcdef" for c in sha.lower()):
            raise ValueError(f"{vpath.name}: invalid xemu_ppm_sha256 at tick {tick}")
        frames[tick] = entry
    if sorted(frames.keys()) != sorted(plan.ticks):
        raise ValueError(f"{vpath.name}: ticks {sorted(frames.keys())} != {sorted(plan.ticks)}")
    return frames


def run_host(exe: str, name: str, renderer: str, dump_dir: Path, plan: Plan) -> dict[str, int]:
    dump_dir.mkdir(parents=True, exist_ok=True)
    log = OUT / f"{name}.{renderer}.visual.log"
    cmd = [exe, "--verify", name, "--renderer", renderer, "--dump-frames", str(dump_dir)]
    if renderer == "vulkan":
        cmd.append("--vk-validation")
    env = os.environ.copy()
    if name == "save_and_reload":
        udata = (OUT / name / f"udata_{renderer}").resolve()
        if udata.exists():
            shutil.rmtree(udata)
        env["RECOMP_SAVE_DIR"] = str(udata)
    with log.open("wb") as err:
        res = subprocess.run(cmd, cwd=REPO_ROOT, env=env, stdout=subprocess.PIPE, stderr=err, timeout=180)
    count = len(plan.ticks) * len(plan.regions)
    marker = f"[VERIFY PASS] {name} checkpoints={len(plan.ticks)} comparisons={count} divergences=0"
    lines = res.stdout.decode("utf-8", "replace").splitlines()
    if res.returncode != 0 or marker not in lines:
        raise ValueError(
            f"{renderer} run failed (exit {res.returncode}), see {log.relative_to(REPO_ROOT)}"
        )
    vk_stats: dict[str, int] = {}
    if renderer == "vulkan":
        for line in lines:
            m = VK_SUMMARY_RE.match(line.strip())
            if m:
                vk_stats = {
                    "draws": int(m.group(1)),
                    "clears": int(m.group(2)),
                    "flips": int(m.group(3)),
                    "validation_errors": int(m.group(4)),
                }
        if not vk_stats:
            raise ValueError(f"Missing [VK] Summary line in vulkan run for {name}")
        if vk_stats["draws"] <= 0:
            raise ValueError(f"Vulkan draws == 0 for {name}")
        if vk_stats["validation_errors"] != 0:
            raise ValueError(
                f"Vulkan validation_errors={vk_stats['validation_errors']} for {name}"
            )
    return vk_stats


def main() -> int:
    exe = find_exe()
    if not exe:
        print("[G7 FAIL] Missing PC executable", file=sys.stderr)
        return 1

    failed = 0
    total_checkpoints = 0
    total_vk_draws = 0
    total_xemu_checked = 0

    for name in FINAL:
        try:
            plan = Plan(name)
            plan.reference()
            visual_golden = load_visual_golden(plan)

            cpu_dir = OUT / name / "cpu_frames"
            vk_dir = OUT / name / "vk_frames"
            run_host(exe, name, "cpu", cpu_dir, plan)
            vk_stats = run_host(exe, name, "vulkan", vk_dir, plan)
            total_vk_draws += vk_stats["draws"]

            for tick in plan.ticks:
                cw, ch, crgb = read_ppm_rgb(cpu_dir / f"{tick}.ppm")
                vw, vh, vrgb = read_ppm_rgb(vk_dir / f"{tick}.ppm")
                if (cw, ch) != (640, 480) or (vw, vh) != (640, 480):
                    raise ValueError(
                        f"{name} tick={tick}: unexpected frame size cpu={cw}x{ch} vk={vw}x{vh}"
                    )

                cv_mae = frame_mae(crgb, vrgb)
                if cv_mae > MAX_CPU_VK_MAE:
                    raise ValueError(
                        f"{name} tick={tick}: CPU vs Vulkan MAE {cv_mae:.2f} > {MAX_CPU_VK_MAE}"
                    )

                nb = non_black_ratio(vrgb)
                if (name != "boot_to_title" or tick > 0) and nb < MIN_NON_BLACK_RATIO:
                    raise ValueError(
                        f"{name} tick={tick}: Vulkan frame mostly black ({nb*100:.1f}%)"
                    )

                xemu_note = "xemu=skipped(no local ppm)"
                xemu_ppm = OUT / name / str(tick) / "xemu_frame.ppm"
                if xemu_ppm.is_file():
                    expected_sha = visual_golden[tick]["xemu_ppm_sha256"].lower()
                    actual_sha = sha256_file(xemu_ppm).lower()
                    if actual_sha != expected_sha:
                        raise ValueError(
                            f"{name} tick={tick}: local xemu_frame.ppm SHA-256 mismatch "
                            f"(expected {expected_sha[:12]}, got {actual_sha[:12]})"
                        )
                    xw, xh, xrgb = read_ppm_rgb(xemu_ppm)
                    if (xw, xh) != (640, 480):
                        raise ValueError(f"{name} tick={tick}: xemu size {xw}x{xh} != 640x480")
                    xv_mae = frame_mae(xrgb, vrgb)
                    total_xemu_checked += 1
                    xemu_note = f"vk_vs_xemu_mae={xv_mae:.2f}"
                    if (name != "boot_to_title" or tick > 0) and xv_mae > MAX_XEMU_VK_MAE:
                        raise ValueError(
                            f"{name} tick={tick}: Vulkan vs xemu MAE {xv_mae:.2f} > {MAX_XEMU_VK_MAE}"
                        )

                print(
                    f"[VISUAL] {name} tick={tick:3d} cpu_vs_vk_mae={cv_mae:.2f} "
                    f"non_black={nb*100:5.1f}% {xemu_note}"
                )
                total_checkpoints += 1

            print(
                f"[G7 SCENARIO PASS] {name} vk_draws={vk_stats['draws']} "
                f"vk_flips={vk_stats['flips']} vk_errors=0"
            )
        except (OSError, ValueError, TypeError, KeyError, subprocess.TimeoutExpired) as exc:
            print(f"[G7 FAIL] {name}: {exc}", file=sys.stderr)
            failed += 1

    if failed or not total_checkpoints:
        return 1

    print(
        f"[G7 PASS] {len(FINAL)} scenarios, {total_checkpoints} checkpoints, "
        f"{total_vk_draws} Vulkan draws, 0 Vulkan errors, {total_xemu_checked} xemu frame diffs verified."
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
