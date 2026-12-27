#!/usr/bin/env python3
"""Deterministic regeneration pipeline for rct1-sw.

Runs xboxrecomp's static recompilation pipeline:
    disasm -> func_id -> abi_analysis -> recomp

Outputs go strictly to gen/ (gitignored, never committed, never hand-edited).
Writes gen/.regen_manifest.json with SHA-256 hashes of every generated C/H
file so Gate G5 can verify zero hand-edits in gen/.

Usage:
    python tools/regen.py
    python tools/regen.py --xbe "work/Rollercoaster Tycoon/rct_american.xbe"
    python tools/regen.py --skip-disasm   # re-lift from cached pipeline JSONs
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import subprocess
import sys
import time
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[1]
TOOLKIT_DIR = REPO_ROOT / "third_party" / "xboxrecomp"
DEFAULT_XBE = REPO_ROOT / "work" / "Rollercoaster Tycoon" / "rct_american.xbe"
GEN_DIR = REPO_ROOT / "gen"
PIPELINE_DIR = GEN_DIR / ".pipeline"
SEEDS_CONFIG = REPO_ROOT / "config" / "seed_functions.json"
PROJECT_CONFIG = REPO_ROOT / "config" / "project.json"
OVERRIDES_CONFIG = REPO_ROOT / "config" / "overrides.json"


def select_python() -> str:
    """Prefer the repo-local .venv Python if present (has capstone)."""
    for candidate in (
        REPO_ROOT / ".venv" / "Scripts" / "python.exe",
        REPO_ROOT / ".venv" / "bin" / "python",
    ):
        if candidate.is_file():
            return str(candidate)
    return sys.executable


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as fh:
        for chunk in iter(lambda: fh.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


def verify_xbe_hash(xbe_path: Path) -> str:
    proj = json.loads(PROJECT_CONFIG.read_text(encoding="utf-8"))
    expected = proj["primary_target"]["sha256"].lower()
    actual = sha256_file(xbe_path).lower()
    if actual != expected:
        raise SystemExit(
            f"ERROR: XBE SHA-256 mismatch for {xbe_path}:\n"
            f"  expected: {expected}\n"
            f"  actual:   {actual}"
        )
    return actual


def prepare_seed_array(out_path: Path) -> Path:
    """Unwrap config/seed_functions.json into the array format tools.disasm expects."""
    data = json.loads(SEEDS_CONFIG.read_text(encoding="utf-8"))
    # Explicit byte ranges may share a tail with a discovered function.
    # Lift these separately with the same pipeline on clean and incremental builds.
    seeds = [row for row in data["seeds"] if "end" not in row]
    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_text(json.dumps(seeds, indent=2) + "\n", encoding="utf-8")
    return out_path


def run_step(label: str, cmd: list[str], env: dict[str, str]) -> None:
    print(f"[regen] {label} ...")
    t0 = time.monotonic()
    res = subprocess.run(cmd, cwd=TOOLKIT_DIR, env=env)
    dt = time.monotonic() - t0
    if res.returncode != 0:
        raise SystemExit(f"ERROR: step '{label}' failed with exit code {res.returncode} ({dt:.1f}s)")
    print(f"[regen] {label} done ({dt:.1f}s)")


def apply_native_overrides() -> int:
    """Deterministically rename lifted definitions for registered native overrides.

    For every entry in config/overrides.json with kind == "native", renames
    `void <sym>(void)` -> `void <sym>_lifted(void)` in gen/recomp_*.c and
    declares `void <sym>_lifted(void);` in gen/recomp_funcs.h so src/overrides/
    can provide `<sym>` with RECOMP_NATIVE=0 fallback and RECOMP_NATIVE_CHECK=1
    differential verification. Idempotent.
    """
    if not OVERRIDES_CONFIG.is_file():
        return 0
    ov_data = json.loads(OVERRIDES_CONFIG.read_text(encoding="utf-8"))
    native_syms = [
        str(e["symbol"])
        for e in ov_data.get("overrides", [])
        if e.get("kind") == "native" and e.get("symbol")
    ]
    if not native_syms:
        return 0

    renamed = 0
    funcs_h = GEN_DIR / "recomp_funcs.h"
    h_text = funcs_h.read_text(encoding="utf-8") if funcs_h.is_file() else ""
    h_added: list[str] = []

    for sym in native_syms:
        decl = f"void {sym}_lifted(void);"
        if decl not in h_text:
            h_added.append(decl)
        def_orig = f"void {sym}(void)"
        def_new = f"void {sym}_lifted(void)"
        found = False
        for cpath in sorted(GEN_DIR.glob("recomp_*.c")):
            text = cpath.read_text(encoding="utf-8")
            if def_new in text:
                found = True
                break
            if def_orig in text:
                new_text = text.replace(def_orig, def_new, 1)
                cpath.write_text(new_text, encoding="utf-8")
                renamed += 1
                found = True
                break
        if not found:
            raise SystemExit(f"ERROR: native override symbol '{sym}' not found in gen/recomp_*.c")

    if h_added and funcs_h.is_file():
        h_text = h_text.rstrip() + "\n/* Native override lifted fallbacks */\n" + "\n".join(h_added) + "\n"
        funcs_h.write_text(h_text, encoding="utf-8")

    print(f"[regen] Native overrides wired: {len(native_syms)} registered ({renamed} newly renamed)")
    return len(native_syms)


def write_regen_manifest(xbe_sha256: str) -> Path:
    """Record SHA-256 of every generated C/H file in gen/ for G5 verification."""
    entries: dict[str, str] = {}
    for p in sorted(GEN_DIR.rglob("*")):
        if not p.is_file():
            continue
        rel = p.relative_to(GEN_DIR).as_posix()
        if rel.startswith(".pipeline/") or rel == ".regen_manifest.json":
            continue
        if p.suffix.lower() in {".c", ".h"}:
            entries[rel] = sha256_file(p)
    manifest = {
        "schema_version": 1,
        "xbe_sha256": xbe_sha256,
        "file_count": len(entries),
        "files": entries,
    }
    mpath = GEN_DIR / ".regen_manifest.json"
    mpath.write_text(json.dumps(manifest, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    return mpath


def main() -> int:
    parser = argparse.ArgumentParser(description="Deterministic xboxrecomp regeneration for rct1-sw")
    parser.add_argument("--xbe", type=Path, default=DEFAULT_XBE, help="Path to rct_american.xbe")
    parser.add_argument("--split", type=int, default=200, help="Functions per generated C file (default: 200)")
    parser.add_argument("--skip-disasm", action="store_true", help="Skip disasm/func_id/abi_analysis if cached")
    parser.add_argument("--relift-chunk", action="append", type=int, default=[],
                        help="With --add-seeds, retranslate a complete numbered base chunk")
    parser.add_argument("--add-seeds", action="store_true", help="Lift bounded indirect entries against a verified build")
    parser.add_argument("--apply-overrides-only", action="store_true",
                        help="Apply config/overrides.json native renames to existing gen/ and refresh manifest")
    parser.add_argument("-v", "--verbose", action="store_true", help="Verbose pipeline output")
    args = parser.parse_args()

    if args.relift_chunk and not args.add_seeds:
        parser.error("--relift-chunk requires --add-seeds")
    xbe_path = args.xbe.resolve()
    if not xbe_path.is_file():
        print(f"ERROR: XBE not found at {xbe_path}", file=sys.stderr)
        return 1

    if not TOOLKIT_DIR.is_dir():
        print(f"ERROR: xboxrecomp toolkit not found at {TOOLKIT_DIR}", file=sys.stderr)
        return 1

    xbe_sha = verify_xbe_hash(xbe_path)
    py = select_python()

    disasm_dir = PIPELINE_DIR / "disasm"
    func_id_dir = PIPELINE_DIR / "func_id"
    abi_dir = PIPELINE_DIR / "abi"
    recomp_out = PIPELINE_DIR / "recomp"
    for d in (GEN_DIR, disasm_dir, func_id_dir, abi_dir, recomp_out):
        d.mkdir(parents=True, exist_ok=True)

    if args.apply_overrides_only:
        apply_native_overrides()
        mpath = write_regen_manifest(xbe_sha)
        manifest = json.loads(mpath.read_text(encoding="utf-8"))
        print(f"[regen] Updated manifest ({manifest['file_count']} files) at {mpath.relative_to(REPO_ROOT)}")
        return 0

    if args.add_seeds:
        if Path(py).resolve() != Path(sys.executable).resolve():
            return subprocess.call([py, str(Path(__file__).resolve()), *sys.argv[1:]])
        from lift_seeds import add_seeds
        add_seeds(TOOLKIT_DIR, GEN_DIR, xbe_path, xbe_sha, SEEDS_CONFIG, args.relift_chunk)
        apply_native_overrides()
        write_regen_manifest(xbe_sha)
        return 0

    seeds_arr = prepare_seed_array(PIPELINE_DIR / "seeds.json")

    env = os.environ.copy()
    env["PYTHONHASHSEED"] = "0"
    env["PYTHONPATH"] = str(TOOLKIT_DIR) + (os.pathsep + env["PYTHONPATH"] if env.get("PYTHONPATH") else "")

    vflag = ["-v"] if args.verbose else []

    if not args.skip_disasm or not (disasm_dir / "functions.json").is_file():
        analysis_json = PIPELINE_DIR / "xbe_analysis.json"
        run_step(
            "xbe_parser",
            [
                py, "-m", "tools.xbe_parser",
                str(xbe_path),
                "--json", str(analysis_json),
            ],
            env,
        )
        run_step(
            "disasm",
            [
                py, "-m", "tools.disasm",
                str(xbe_path),
                "--analysis-json", str(analysis_json),
                "-o", str(disasm_dir),
                "--seed-functions", str(seeds_arr),
                "--force",
                *vflag,
            ],
            env,
        )
        run_step(
            "func_id",
            [
                py, "-m", "tools.func_id",
                str(xbe_path),
                "--functions", str(disasm_dir / "functions.json"),
                "--strings", str(disasm_dir / "strings.json"),
                "--xrefs", str(disasm_dir / "xrefs.json"),
                "-o", str(func_id_dir),
                *vflag,
            ],
            env,
        )
        run_step(
            "abi_analysis",
            [
                py, "-m", "tools.abi_analysis",
                str(xbe_path),
                "--disasm-dir", str(disasm_dir),
                "--func-id-dir", str(func_id_dir),
                "--output-dir", str(abi_dir),
                *vflag,
            ],
            env,
        )

    # Clean stale generated C/H files before lifting so removed chunks never linger
    for old in GEN_DIR.glob("recomp_*.c"):
        old.unlink()
    for old in GEN_DIR.glob("recomp_*.h"):
        old.unlink()

    common_recomp_args = [
        py, "-m", "tools.recomp",
        str(xbe_path),
        "--game-name", "RollerCoaster Tycoon (Xbox)",
        "--disasm-dir", str(disasm_dir),
        "--func-id-dir", str(func_id_dir),
        "--abi-dir", str(abi_dir),
        *vflag,
    ]

    run_step(
        "recomp (header)",
        [
            *common_recomp_args,
            "--header",
            "-o", str(GEN_DIR),
        ],
        env,
    )

    run_step(
        "recomp (split C)",
        [
            *common_recomp_args,
            "--all",
            "--split", str(args.split),
            "--gen-dir", str(GEN_DIR),
            "-o", str(recomp_out),
        ],
        env,
    )

    # Avoid shadowing third_party/xboxrecomp/templates/runtime/recomp_types.h
    # via local `#include "recomp_types.h"` lookup in gen/*.c.
    dup_types = GEN_DIR / "recomp_types.h"
    if dup_types.is_file():
        dup_types.unlink()

    apply_native_overrides()
    mpath = write_regen_manifest(xbe_sha)
    if any("end" in row for row in json.loads(SEEDS_CONFIG.read_text(encoding="utf-8"))["seeds"]):
        run_step("bounded seeds", [py, str(Path(__file__).resolve()), "--xbe",
                                   str(xbe_path), "--add-seeds"], env)
    manifest = json.loads(mpath.read_text(encoding="utf-8"))
    print(f"[regen] Wrote {manifest['file_count']} generated C/H files; manifest at {mpath.relative_to(REPO_ROOT)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
