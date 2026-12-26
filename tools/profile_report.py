#!/usr/bin/env python3
"""Decode Nintendo Switch RECOMP_NX_PROFILE binary output (prof.bin).

Usage:
    python tools/profile_report.py path/to/prof.bin [--top 30]
"""

from __future__ import annotations

import argparse
import json
import struct
import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[1]

HEADER_FMT = "<4sIQQQQQQQQQII"
HEADER_SIZE = struct.calcsize(HEADER_FMT)
ENTRY_FMT = "<II"
ENTRY_SIZE = struct.calcsize(ENTRY_FMT)


def load_sections() -> list[tuple[int, int, str]]:
    manifest_path = REPO_ROOT / "docs" / "binary-manifest.json"
    if not manifest_path.is_file():
        return []
    data = json.loads(manifest_path.read_text(encoding="utf-8"))
    target = None
    for exe in data.get("executables", []):
        if exe.get("file") == "rct_american.xbe":
            target = exe
            break
    if not target:
        return []
    sections = []
    for sec in target.get("sections", []):
        va = int(sec["va"], 16) if isinstance(sec["va"], str) else int(sec["va"])
        vsize = int(sec["vsize"], 16) if isinstance(sec["vsize"], str) else int(sec["vsize"])
        sections.append((va, va + vsize, sec.get("name", "?")))
    return sections


def section_for_va(va: int, sections: list[tuple[int, int, str]]) -> str:
    if 0xFE000000 <= va < 0xFE010000:
        return "KERNEL"
    for lo, hi, name in sections:
        if lo <= va < hi:
            return name
    return "?"


def main() -> int:
    parser = argparse.ArgumentParser(description="Inspect Switch RECOMP_NX_PROFILE prof.bin")
    parser.add_argument("prof_bin", type=Path, help="Path to prof.bin copied from Switch SD")
    parser.add_argument("--top", type=int, default=30, help="Number of top VAs to display")
    args = parser.parse_args()

    raw = args.prof_bin.read_bytes()
    if len(raw) < HEADER_SIZE:
        print(f"ERROR: {args.prof_bin} too small ({len(raw)} bytes)", file=sys.stderr)
        return 1

    (
        magic,
        version,
        total_samples,
        duration_ms,
        flips,
        draws,
        triangles,
        draw_ns,
        flip_ns,
        tex_hits,
        tex_misses,
        entry_count,
        _reserved,
    ) = struct.unpack_from(HEADER_FMT, raw, 0)

    if magic != b"RCTP" or version != 1:
        print(f"ERROR: invalid prof.bin header (magic={magic!r}, version={version})", file=sys.stderr)
        return 1

    entries: list[tuple[int, int]] = []
    off = HEADER_SIZE
    for _ in range(entry_count):
        if off + ENTRY_SIZE > len(raw):
            break
        va, samples = struct.unpack_from(ENTRY_FMT, raw, off)
        entries.append((va, samples))
        off += ENTRY_SIZE

    entries.sort(key=lambda kv: (-kv[1], kv[0]))
    sections = load_sections()

    dur_s = max(duration_ms / 1000.0, 0.001)
    fps = flips / dur_s
    draws_per_f = draws / flips if flips else 0.0
    tris_per_f = triangles / flips if flips else 0.0
    draw_ms_f = (draw_ns / 1e6) / flips if flips else 0.0
    flip_ms_f = (flip_ns / 1e6) / flips if flips else 0.0
    tex_total = tex_hits + tex_misses
    hit_pct = (100.0 * tex_hits / tex_total) if tex_total else 0.0

    print("=== rct1-sw Switch Console Profile Report ===")
    print(f"Duration:     {dur_s:.2f} s  ({total_samples} CPU samples)")
    print(f"Frame rate:   {fps:.2f} FPS ({flips} flips)")
    print(f"GPU/frame:    {draws_per_f:.1f} draws, {tris_per_f:.1f} tris, "
          f"draw={draw_ms_f:.2f} ms, flip={flip_ms_f:.2f} ms")
    print(f"Tex cache:    {tex_hits} hits / {tex_misses} misses ({hit_pct:.1f}% hit rate)")
    print()
    print(f"{'Rank':>4}  {'Guest VA':<10}  {'Section':<10}  {'Samples':>8}  {'%':>6}  {'Cum%':>6}")
    print("-" * 56)

    cum = 0.0
    for idx, (va, samples) in enumerate(entries[: args.top], start=1):
        pct = (100.0 * samples / total_samples) if total_samples else 0.0
        cum += pct
        sec = section_for_va(va, sections)
        print(f"{idx:4d}  0x{va:08X}  {sec:<10}  {samples:8d}  {pct:5.2f}%  {cum:5.2f}%")

    return 0


if __name__ == "__main__":
    sys.exit(main())
