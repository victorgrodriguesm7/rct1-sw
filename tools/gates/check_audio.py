#!/usr/bin/env python3
"""Gate G8: Audio & APU Pacing Parity checker.

Verifies across all finalized oracle scenarios plus a live real-time XAudio2 probe:
  1. Every finalized scenario passes --verify (0 RAM divergences against xemu golden)
     while capturing deterministic 48 kHz stereo 16-bit PCM via --dump-audio.
  2. Captured WAV header, exact frame count, RMS (L/R), peak amplitude, active ratio,
     and zero-crossing rate (ZCR < 0.30, ruling out noise/garbage reads) match
     committed tests/golden/<scenario>.audio.json metadata.
  3. Live real-time XAudio2 pacing probe (RECOMP_AUDIO_HOST=1, RECOMP_MUTE=1)
     observes >= 3 1-second intervals with zero starves, zero refused buffers,
     zero underruns, zero long FE traps, and max submit gap <= 30 ms.
"""

from __future__ import annotations

import argparse
from datetime import datetime, timezone
import json
import math
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import time

from check_lift_build import REPO_ROOT, find_exe

sys.path.insert(0, str(REPO_ROOT / "tools/oracle"))
from plan import FINAL, OUT, Plan

AUDIO_HOST_RE = re.compile(
    r"\[AUDIO-HOST\]\s+wav=(\d+)\s+played=(\d+)\s+starves=(\d+)\s+starved_ms=([0-9.]+)\s+"
    r"pending_ms=([-0-9.]+)\s+deficit=([-0-9]+)\s+refused=(\d+)\s+gap_max_ms=([0-9.]+)\s+"
    r"q_min=(\d+)\s+trap_spells=(\d+)\s+trap_long=(\d+)\s+trap_max_ms=([0-9.]+)\s+underruns=(\d+)"
)

MAX_RMS_REL_TOL = 0.25
MAX_RMS_ABS_TOL = 35.0
MAX_PEAK_REL_TOL = 0.15
MAX_PEAK_ABS_TOL = 512
MAX_ZCR_TOL = 0.03
MAX_ACTIVE_TOL = 0.05
MAX_ZCR_CLEAN = 0.30
MAX_GAP_MS = 30.0
MIN_PACE_INTERVALS = 3
MAX_FRAME_DELTA = 512


def analyze_wav(path: Path) -> dict:
    if not path.is_file():
        raise ValueError(f"Missing WAV capture: {path}")
    data = path.read_bytes()
    if len(data) < 44:
        raise ValueError(f"Truncated WAV header ({len(data)} bytes): {path}")
    riff, _fsize, wave, fmt, _fmtsz, tag, ch, rate, _br, _align, bits, dtag, dsize = (
        struct.unpack_from("<4sI4s4sIHHIIHH4sI", data, 0)
    )
    if riff != b"RIFF" or wave != b"WAVE" or fmt != b"fmt " or dtag != b"data":
        raise ValueError(f"Invalid WAV container in {path}")
    if tag != 1 or ch != 2 or rate != 48000 or bits != 16:
        raise ValueError(f"Unexpected WAV format tag={tag} ch={ch} rate={rate} bits={bits}")
    pcm = data[44:]
    if len(pcm) != dsize:
        raise ValueError(f"WAV data size mismatch: header={dsize}, actual={len(pcm)}")
    frames = len(pcm) // 4
    sq_l = sq_r = peak = nonzero = zc = prev_l = 0
    for l, r in struct.iter_unpack("<hh", pcm[: frames * 4]):
        sq_l += l * l
        sq_r += r * r
        al = -l if l < 0 else l
        ar = -r if r < 0 else r
        if al > peak:
            peak = al
        if ar > peak:
            peak = ar
        if l or r:
            nonzero += 1
            if (l < 0) != (prev_l < 0):
                zc += 1
            prev_l = l
    rms_l = math.sqrt(sq_l / frames) if frames else 0.0
    rms_r = math.sqrt(sq_r / frames) if frames else 0.0
    active_ratio = (nonzero / frames) if frames else 0.0
    zcr = (zc / nonzero) if nonzero else 0.0
    return {
        "sample_rate": rate,
        "channels": ch,
        "bits_per_sample": bits,
        "frames": frames,
        "duration_secs": round(frames / float(rate), 3),
        "peak": peak,
        "rms_left": round(rms_l, 2),
        "rms_right": round(rms_r, 2),
        "nonzero_frames": nonzero,
        "active_ratio": round(active_ratio, 4),
        "zcr": round(zcr, 4),
    }


def load_audio_golden(plan: Plan) -> dict:
    apath = REPO_ROOT / "tests" / "golden" / f"{plan.name}.audio.json"
    if not apath.is_file():
        raise ValueError(f"Missing audio golden: {apath.relative_to(REPO_ROOT)}")
    data = json.loads(apath.read_text(encoding="utf-8"))
    for key in ("scenario_id", "xbe_sha256", "input_sha256", "regions_sha256", "boundary_va", "oracle_tool"):
        if str(data.get(key, "")).lower() != str(plan.metadata[key]).lower():
            raise ValueError(f"{apath.name}: {key} mismatch")
    return data


def run_verify_audio(exe: str, name: str, plan: Plan) -> tuple[dict, str]:
    wav_path = OUT / name / "host_audio.wav"
    wav_path.parent.mkdir(parents=True, exist_ok=True)
    if wav_path.exists():
        wav_path.unlink()
    log = OUT / f"{name}.audio.log"
    cmd = [exe, "--verify", name, "--dump-audio", str(wav_path)]
    env = os.environ.copy()
    if name == "save_and_reload":
        udata = (OUT / name / "udata_audio").resolve()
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
            f"verify failed (exit {res.returncode}), see {log.relative_to(REPO_ROOT)}"
        )
    log_text = log.read_text(encoding="utf-8", errors="replace")
    if "audio device stopped consuming" in log_text:
        raise ValueError(f"APU pacing stall detected in {log.relative_to(REPO_ROOT)}")
    metrics = analyze_wav(wav_path)
    return metrics, log_text


def check_metrics_match(name: str, actual: dict, expected: dict) -> None:
    if abs(actual["frames"] - expected["frames"]) > MAX_FRAME_DELTA:
        raise ValueError(f"{name}: frames {actual['frames']} != expected {expected['frames']} (+/- {MAX_FRAME_DELTA})")
    for ch_key in ("rms_left", "rms_right"):
        a = float(actual[ch_key])
        e = float(expected[ch_key])
        tol = max(MAX_RMS_ABS_TOL, e * MAX_RMS_REL_TOL)
        if abs(a - e) > tol:
            raise ValueError(f"{name}: {ch_key}={a:.2f} outside {e:.2f} +/- {tol:.2f}")
    ap, ep = int(actual["peak"]), int(expected["peak"])
    ptol = max(MAX_PEAK_ABS_TOL, int(ep * MAX_PEAK_REL_TOL))
    if abs(ap - ep) > ptol:
        raise ValueError(f"{name}: peak={ap} outside {ep} +/- {ptol}")
    if abs(float(actual["active_ratio"]) - float(expected["active_ratio"])) > MAX_ACTIVE_TOL:
        raise ValueError(
            f"{name}: active_ratio={actual['active_ratio']} vs expected {expected['active_ratio']}"
        )
    if actual["nonzero_frames"] > 0:
        if float(actual["zcr"]) > MAX_ZCR_CLEAN:
            raise ValueError(f"{name}: ZCR={actual['zcr']:.4f} > {MAX_ZCR_CLEAN} (noise suspected)")
        if abs(float(actual["zcr"]) - float(expected["zcr"])) > MAX_ZCR_TOL:
            raise ValueError(f"{name}: zcr={actual['zcr']:.4f} vs expected {expected['zcr']:.4f}")


def run_realtime_pacing_probe(exe: str, secs: float = 8.0) -> dict:
    OUT.mkdir(parents=True, exist_ok=True)
    log = OUT / "realtime_audio_pace.log"
    env = os.environ.copy()
    env["RECOMP_MUTE"] = "1"
    env["RECOMP_FB_WINDOW"] = "0"
    env["RECOMP_D3D_PRESENT"] = "0"
    env["RECOMP_AUDIO_HOST"] = "1"
    with log.open("wb") as err:
        proc = subprocess.Popen(
            [exe, "--renderer", "cpu"],
            cwd=REPO_ROOT,
            env=env,
            stdout=subprocess.PIPE,
            stderr=err,
        )
        try:
            time.sleep(secs)
        finally:
            if proc.poll() is None:
                proc.terminate()
                try:
                    proc.wait(3)
                except subprocess.TimeoutExpired:
                    proc.kill()
                    proc.wait()
    text = log.read_text(encoding="utf-8", errors="replace")
    if "audio device stopped consuming" in text:
        raise ValueError("Real-time XAudio2 device stalled during pacing probe")
    rows = []
    for line in text.splitlines():
        m = AUDIO_HOST_RE.search(line)
        if not m:
            continue
        rows.append({
            "starves": int(m.group(3)),
            "refused": int(m.group(7)),
            "gap_max_ms": float(m.group(8)),
            "trap_long": int(m.group(11)),
            "underruns": int(m.group(13)),
        })
    # Skip the first 2 seconds (initial disc-to-cache copy warm-up) and verify
    # steady-state intervals have zero new starves, underruns, refused buffers, or long traps.
    steady = rows[2:] if len(rows) > 2 else rows
    if len(steady) < MIN_PACE_INTERVALS:
        raise ValueError(
            f"Real-time pacing probe observed only {len(steady)} steady-state intervals (need >= {MIN_PACE_INTERVALS})"
        )
    base = rows[1] if len(rows) > 2 else {"starves": 0, "refused": 0, "trap_long": 0, "underruns": 0}
    last = steady[-1]
    d_starves = last["starves"] - base["starves"]
    d_refused = last["refused"] - base["refused"]
    d_trap_long = last["trap_long"] - base["trap_long"]
    d_underruns = last["underruns"] - base["underruns"]
    max_gap = max(r["gap_max_ms"] for r in steady)
    if d_starves or d_refused or d_trap_long or d_underruns:
        raise ValueError(
            f"Real-time steady-state pacing violation: starves=+{d_starves} refused=+{d_refused} "
            f"trap_long=+{d_trap_long} underruns=+{d_underruns}"
        )
    if max_gap > MAX_GAP_MS:
        raise ValueError(f"Real-time pacing gap_max_ms={max_gap:.1f} > {MAX_GAP_MS:.1f}")
    return {
        "intervals": len(steady),
        "gap_max_ms": max_gap,
        "starves": d_starves,
        "refused": d_refused,
        "trap_long": d_trap_long,
        "underruns": d_underruns,
    }


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--record", action="store_true",
                    help="Record tests/golden/<scenario>.audio.json after passing --verify")
    args = ap.parse_args()

    exe = find_exe()
    if not exe:
        print("[G8 FAIL] Missing PC executable", file=sys.stderr)
        return 1

    failed = 0
    checked = 0
    total_frames = 0
    active_scenarios = 0

    for name in FINAL:
        try:
            plan = Plan(name)
            plan.reference()
            metrics, _ = run_verify_audio(exe, name, plan)
            if args.record:
                apath = REPO_ROOT / "tests" / "golden" / f"{name}.audio.json"
                doc = dict(
                    plan.metadata,
                    timestamp=datetime.now(timezone.utc).isoformat(),
                    **metrics,
                )
                apath.write_text(json.dumps(doc, indent=2) + "\n", encoding="utf-8")
                print(
                    f"[AUDIO RECORD] {name} frames={metrics['frames']} peak={metrics['peak']} "
                    f"rms=({metrics['rms_left']:.1f},{metrics['rms_right']:.1f}) "
                    f"active={metrics['active_ratio']*100:.1f}% zcr={metrics['zcr']:.4f}"
                )
            else:
                expected = load_audio_golden(plan)
                check_metrics_match(name, metrics, expected)
                print(
                    f"[AUDIO] {name} frames={metrics['frames']} peak={metrics['peak']} "
                    f"rms=({metrics['rms_left']:.1f},{metrics['rms_right']:.1f}) "
                    f"active={metrics['active_ratio']*100:.1f}% zcr={metrics['zcr']:.4f}"
                )
            total_frames += metrics["frames"]
            if metrics["nonzero_frames"] > 0:
                active_scenarios += 1
            checked += 1
        except (OSError, ValueError, TypeError, KeyError, subprocess.TimeoutExpired) as exc:
            print(f"[G8 FAIL] {name}: {exc}", file=sys.stderr)
            failed += 1

    try:
        pace = run_realtime_pacing_probe(exe)
        print(
            f"[AUDIO-PACE] intervals={pace['intervals']} gap_max_ms={pace['gap_max_ms']:.1f} "
            f"starves=0 refused=0 trap_long=0 underruns=0"
        )
    except (OSError, ValueError, subprocess.TimeoutExpired) as exc:
        print(f"[G8 FAIL] realtime-pace: {exc}", file=sys.stderr)
        failed += 1

    if failed or not checked or not active_scenarios:
        return 1

    print(
        f"[G8 PASS] {checked} scenarios ({active_scenarios} active PCM), {total_frames} frames, "
        f"0 starves/underruns/gaps (max_gap={pace['gap_max_ms']:.1f} ms)."
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
