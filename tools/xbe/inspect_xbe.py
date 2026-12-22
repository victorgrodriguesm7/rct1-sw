#!/usr/bin/env python3
"""Inspect original Xbox XBE headers, sections, and XDK library versions."""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import struct
import sys
from pathlib import Path

RETAIL_EP_KEY = 0xA8FC57AB
DEBUG_EP_KEY = 0x94859D4B
RETAIL_KT_KEY = 0x5B6D40B6
DEBUG_KT_KEY = 0xEFB1F152


def _u32(buf: bytes, off: int) -> int:
    return struct.unpack_from("<I", buf, off)[0]


def _cstr(buf: bytes, off: int) -> str:
    end = buf.index(b"\x00", off)
    return buf[off:end].decode("latin1")


def inspect_xbe(path: Path) -> dict:
    data = path.read_bytes()
    if data[:4] != b"XBEH":
        raise ValueError(f"{path} is not a valid XBE (missing XBEH magic)")

    base = _u32(data, 0x104)
    va_to_off = lambda va: va - base

    ep_enc = _u32(data, 0x128)
    kt_enc = _u32(data, 0x158)
    cert_off = va_to_off(_u32(data, 0x118))

    title_id = f"{_u32(data, cert_off + 8):08X}"
    title_name = (
        data[cert_off + 0x0C : cert_off + 0x5C]
        .decode("utf-16le", errors="replace")
        .split("\x00")[0]
    )

    num_secs = _u32(data, 0x11C)
    sec_hdr = va_to_off(_u32(data, 0x120))
    sections = []
    for i in range(num_secs):
        o = sec_hdr + i * 56
        flags, va, vsize, raw, rsize, name_va = struct.unpack_from("<6I", data, o)
        sections.append(
            {
                "name": _cstr(data, va_to_off(name_va)),
                "va": f"0x{va:08X}",
                "vsize": f"0x{vsize:08X}",
                "raw": f"0x{raw:08X}",
                "rsize": f"0x{rsize:08X}",
                "flags": f"0x{flags:02X}",
            }
        )

    num_libs = _u32(data, 0x160)
    lib_off = va_to_off(_u32(data, 0x164))
    libraries = []
    for i in range(num_libs):
        o = lib_off + i * 16
        name = data[o : o + 8].split(b"\x00")[0].decode("latin1")
        maj, mnr, bld, flags = struct.unpack_from("<4H", data, o + 8)
        libraries.append(f"{name} {maj}.{mnr}.{bld}")

    return {
        "file": path.name,
        "size": len(data),
        "sha256": hashlib.sha256(data).hexdigest(),
        "sha1": hashlib.sha1(data).hexdigest(),
        "title_id": title_id,
        "title_name": title_name,
        "base_va": f"0x{base:08X}",
        "image_size": f"0x{_u32(data, 0x10C):08X}",
        "entry_retail_va": f"0x{ep_enc ^ RETAIL_EP_KEY:08X}",
        "kernel_thunk_retail_va": f"0x{kt_enc ^ RETAIL_KT_KEY:08X}",
        "region": f"0x{_u32(data, cert_off + 0xA0):X}",
        "cert_version": _u32(data, cert_off + 0xAC),
        "libraries": libraries,
        "sections": sections,
    }


def main() -> int:
    parser = argparse.ArgumentParser(description="Inspect Xbox XBE headers.")
    parser.add_argument("xbe", nargs="+", type=Path, help="Path(s) to .xbe files")
    args = parser.parse_args()

    results = [inspect_xbe(p) for p in args.xbe]
    print(json.dumps(results if len(results) > 1 else results[0], indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
