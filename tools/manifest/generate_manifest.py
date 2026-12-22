#!/usr/bin/env python3
"""Generate docs/binary-manifest.json from local retail disc/XBE files in work/.

Hashes and structural headers are non-copyrightable metadata; no game bytes
are ever written to the manifest.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import sys
from datetime import datetime, timezone
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "xbe"))
from inspect_xbe import inspect_xbe  # noqa: E402


def hash_file(path: Path) -> dict:
    h256 = hashlib.sha256()
    h1 = hashlib.sha1()
    size = 0
    with path.open("rb") as f:
        while chunk := f.read(1024 * 1024):
            h256.update(chunk)
            h1.update(chunk)
            size += len(chunk)
    return {
        "size": size,
        "sha256": h256.hexdigest(),
        "sha1": h1.hexdigest(),
    }


def main() -> int:
    parser = argparse.ArgumentParser(description="Generate docs/binary-manifest.json")
    parser.add_argument(
        "--game-dir",
        type=Path,
        default=REPO_ROOT / "work" / "Rollercoaster Tycoon",
        help="Extracted Xbox disc directory",
    )
    parser.add_argument(
        "--iso",
        type=Path,
        default=REPO_ROOT / "work" / "dump" / "Rollercoaster Tycoon.iso",
        help="Path to retail XISO image",
    )
    parser.add_argument(
        "--out",
        type=Path,
        default=REPO_ROOT / "docs" / "binary-manifest.json",
        help="Output manifest path",
    )
    args = parser.parse_args()

    if not args.game_dir.is_dir():
        print(f"ERROR: game directory not found: {args.game_dir}", file=sys.stderr)
        return 1

    xbe_names = [
        "default.xbe",
        "rct_american.xbe",
        "rct_english.xbe",
        "rct_french.xbe",
        "rct_german.xbe",
        "rct_italian.xbe",
        "rct_spanish.xbe",
    ]

    executables = []
    for name in xbe_names:
        p = args.game_dir / name
        if not p.is_file():
            print(f"ERROR: missing expected XBE: {p}", file=sys.stderr)
            return 1
        info = inspect_xbe(p)
        info["role"] = (
            "launcher_not_ported"
            if name == "default.xbe"
            else ("primary_target" if name == "rct_american.xbe" else "deferred_locale")
        )
        info["local_relpath"] = str(p.relative_to(REPO_ROOT)).replace("\\", "/")
        executables.append(info)

    disc_entry = None
    if args.iso.is_file():
        disc_entry = {
            "file": args.iso.name,
            "local_relpath": str(args.iso.relative_to(REPO_ROOT)).replace("\\", "/"),
            **hash_file(args.iso),
        }

    file_count = sum(1 for _ in args.game_dir.rglob("*") if _.is_file())
    total_bytes = sum(p.stat().st_size for p in args.game_dir.rglob("*") if p.is_file())

    manifest = {
        "schema_version": 1,
        "generated_utc": datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
        "game": "RollerCoaster Tycoon (Original Xbox)",
        "title_id": "4947002E",
        "extracted_inventory": {
            "file_count": file_count,
            "total_bytes": total_bytes,
        },
        "disc_image": disc_entry,
        "executables": executables,
    }

    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    print(f"Wrote {args.out} ({len(executables)} XBEs pinned)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
