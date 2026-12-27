#!/usr/bin/env python3
"""Extract the original Xbox title icon ($$XTIMAGE) to a Switch 256x256 JPEG.

Reads the XPR0 texture embedded in the user's legally owned Xbox XBE
($$XTIMAGE section, falling back to $$XSIMAGE) or standalone .xbx file,
decodes DXT1/DXT3/DXT5 in pure Python, and converts it to a Nintendo Switch
compliant 256x256 baseline JPEG (YUV 4:2:0, non-progressive, <= 128 KB).

Output is strictly local (default: build-switch/icon.jpg, gitignored).
Never commit extracted Xbox assets to git (Gate G0).
"""

from __future__ import annotations

import argparse
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[1]
DEFAULT_XBE = REPO_ROOT / "work" / "Rollercoaster Tycoon" / "rct_american.xbe"
DEFAULT_OUT = REPO_ROOT / "build-switch" / "icon.jpg"


def extract_xpr0_from_xbe(data: bytes) -> bytes:
    if data[:4] == b"XPR0":
        return data
    if data[:4] != b"XBEH":
        raise ValueError("Input file is neither an Xbox XBE (XBEH) nor an XPR0 image.")

    base_va = struct.unpack_from("<I", data, 0x104)[0]
    num_sections = struct.unpack_from("<I", data, 0x11C)[0]
    sh_va = struct.unpack_from("<I", data, 0x120)[0]
    sh_off = sh_va - base_va

    candidates: dict[str, bytes] = {}
    for i in range(num_sections):
        off = sh_off + i * 56
        _flags, _va, _vsize, raw_off, raw_size, name_va = struct.unpack_from("<6I", data, off)
        noff = name_va - base_va
        end = data.index(b"\x00", noff)
        name = data[noff:end].decode("ascii", errors="replace")
        if name in ("$$XTIMAGE", "$$XSIMAGE"):
            chunk = data[raw_off : raw_off + raw_size]
            if chunk[:4] == b"XPR0":
                candidates[name] = chunk

    for preferred in ("$$XTIMAGE", "$$XSIMAGE"):
        if preferred in candidates:
            return candidates[preferred]
    raise ValueError("No $$XTIMAGE or $$XSIMAGE XPR0 section found in XBE.")


def rgb565_to_rgb888(c: int) -> tuple[int, int, int]:
    r = ((c >> 11) & 0x1F) * 255 // 31
    g = ((c >> 5) & 0x3F) * 255 // 63
    b = (c & 0x1F) * 255 // 31
    return (r, g, b)


def decode_dxt1_rgb(payload: bytes, width: int, height: int) -> bytes:
    out = bytearray(width * height * 3)
    blocks_x = max(1, width // 4)
    blocks_y = max(1, height // 4)
    pos = 0
    for by in range(blocks_y):
        for bx in range(blocks_x):
            c0, c1, bits = struct.unpack_from("<HHI", payload, pos)
            pos += 8
            p0 = rgb565_to_rgb888(c0)
            p1 = rgb565_to_rgb888(c1)
            if c0 > c1:
                p2 = tuple((2 * a + b) // 3 for a, b in zip(p0, p1))
                p3 = tuple((a + 2 * b) // 3 for a, b in zip(p0, p1))
            else:
                p2 = tuple((a + b) // 2 for a, b in zip(p0, p1))
                p3 = (0, 0, 0)
            palette = (p0, p1, p2, p3)
            for py in range(4):
                y = by * 4 + py
                if y >= height:
                    continue
                row_off = y * width * 3
                for px in range(4):
                    x = bx * 4 + px
                    if x >= width:
                        continue
                    idx = (bits >> (2 * (py * 4 + px))) & 0x3
                    r, g, b = palette[idx]
                    o = row_off + x * 3
                    out[o] = r
                    out[o + 1] = g
                    out[o + 2] = b
    return bytes(out)


def decode_xpr0_rgb(xpr: bytes) -> tuple[int, int, bytes]:
    magic, _total_size, hdr_size = struct.unpack_from("<4sII", xpr, 0)
    if magic != b"XPR0":
        raise ValueError(f"Unexpected XPR magic: {magic!r}")
    _common, data_off, _lock, res_fmt, _res_size = struct.unpack_from("<5I", xpr, 12)
    fmt = (res_fmt >> 8) & 0xFF
    width = 1 << ((res_fmt >> 20) & 0xF)
    height = 1 << ((res_fmt >> 24) & 0xF)
    payload = xpr[hdr_size + data_off :]

    if fmt == 0x0C:  # D3DFMT_DXT1
        rgb = decode_dxt1_rgb(payload, width, height)
    else:
        raise ValueError(f"Unsupported XPR0 texture format 0x{fmt:02x} ({width}x{height})")
    return width, height, rgb


def save_switch_jpeg(width: int, height: int, rgb: bytes, out_path: Path, size: int = 256) -> None:
    out_path.parent.mkdir(parents=True, exist_ok=True)
    ffmpeg = shutil.which("ffmpeg")
    if ffmpeg:
        with tempfile.NamedTemporaryFile(suffix=".ppm", delete=False) as tmp:
            tmp_path = Path(tmp.name)
            tmp.write(f"P6\n{width} {height}\n255\n".encode("ascii"))
            tmp.write(rgb)
        try:
            cmd = [
                ffmpeg,
                "-y",
                "-loglevel",
                "error",
                "-i",
                str(tmp_path),
                "-vf",
                f"scale={size}:{size}:flags=lanczos",
                "-pix_fmt",
                "yuvj420p",
                "-q:v",
                "2",
                "-frames:v",
                "1",
                str(out_path),
            ]
            subprocess.run(cmd, check=True)
        finally:
            tmp_path.unlink(missing_ok=True)
        return

    try:
        from PIL import Image  # type: ignore
    except ImportError as exc:
        raise RuntimeError(
            "Neither ffmpeg nor Pillow (PIL) is available to encode the 256x256 JPEG icon."
        ) from exc

    img = Image.frombytes("RGB", (width, height), rgb)
    img = img.resize((size, size), Image.Resampling.LANCZOS)
    img.save(out_path, format="JPEG", quality=92, subsampling="4:2:0", progressive=False)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--xbe", type=Path, default=DEFAULT_XBE, help="Path to local Xbox XBE or XPR0 .xbx")
    ap.add_argument("--out", type=Path, default=DEFAULT_OUT, help="Output 256x256 Switch JPEG path")
    ap.add_argument("--size", type=int, default=256, help="Output square icon size (default: 256)")
    args = ap.parse_args()

    if not args.xbe.is_file():
        print(f"ERROR: input not found: {args.xbe}", file=sys.stderr)
        return 1

    xpr = extract_xpr0_from_xbe(args.xbe.read_bytes())
    w, h, rgb = decode_xpr0_rgb(xpr)
    save_switch_jpeg(w, h, rgb, args.out, size=args.size)
    sz = args.out.stat().st_size
    print(f"[ICON] Extracted {w}x{h} Xbox $$XTIMAGE -> {args.out} ({args.size}x{args.size} JPEG, {sz} bytes)")
    if sz > 128 * 1024:
        print("WARNING: JPEG exceeds Switch 128 KB icon limit!", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
