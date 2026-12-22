#!/usr/bin/env python3
"""Gate G5: Clean Build & Compiler Discipline checker.

Verifies:
  1. gen/.regen_manifest.json exists, matches primary XBE SHA-256, and every
     generated C/H file in gen/ matches its manifest hash (zero hand-edits).
  2. CMakeLists.txt enforces -fno-strict-aliasing, -ffp-contract=off,
     -fno-fast-math (GCC/Clang) and /fp:strict (MSVC) on lifted code.
  3. PC host build (build/rct1sw.exe or build/Release/rct1sw.exe) compiles
     cleanly and passes --dry-run (dispatch init succeeds).
"""

from __future__ import annotations

import hashlib
import json
import subprocess
import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
GEN_DIR = REPO_ROOT / "gen"
MANIFEST_PATH = GEN_DIR / ".regen_manifest.json"
PROJECT_CONFIG = REPO_ROOT / "config" / "project.json"
CMAKE_LISTS = REPO_ROOT / "CMakeLists.txt"
BUILD_DIR = REPO_ROOT / "build"

REQUIRED_CMAKE_FLAGS = (
    "-fno-strict-aliasing",
    "-ffp-contract=off",
    "-fno-fast-math",
    "/fp:strict",
)


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as fh:
        for chunk in iter(lambda: fh.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


def find_exe() -> Path | None:
    for cand in (
        BUILD_DIR / "rct1sw.exe",
        BUILD_DIR / "Release" / "rct1sw.exe",
        BUILD_DIR / "Debug" / "rct1sw.exe",
        BUILD_DIR / "rct1sw",
    ):
        if cand.is_file():
            return cand
    return None


def main() -> int:
    errors: list[str] = []

    # 1. Verify gen/ manifest and zero hand-edits
    if not MANIFEST_PATH.is_file():
        print("[G5 FAIL] Missing gen/.regen_manifest.json — run 'python tools/regen.py' first.", file=sys.stderr)
        return 1

    proj = json.loads(PROJECT_CONFIG.read_text(encoding="utf-8"))
    manifest = json.loads(MANIFEST_PATH.read_text(encoding="utf-8"))
    expected_xbe = proj["primary_target"]["sha256"].lower()
    if manifest.get("xbe_sha256", "").lower() != expected_xbe:
        errors.append("gen/.regen_manifest.json xbe_sha256 does not match config/project.json")

    expected_files: dict[str, str] = manifest.get("files", {})
    if not expected_files:
        errors.append("gen/.regen_manifest.json lists 0 generated C/H files")

    actual_files: dict[str, Path] = {}
    for p in sorted(GEN_DIR.rglob("*")):
        if not p.is_file():
            continue
        rel = p.relative_to(GEN_DIR).as_posix()
        if rel.startswith(".pipeline/") or rel == ".regen_manifest.json":
            continue
        if p.suffix.lower() in {".c", ".h"}:
            actual_files[rel] = p

    for rel, exp_hash in expected_files.items():
        if rel not in actual_files:
            errors.append(f"gen/{rel} missing (deleted since last regen)")
        else:
            got = sha256_file(actual_files[rel])
            if got != exp_hash:
                errors.append(f"gen/{rel} modified by hand (hash mismatch vs .regen_manifest.json)")

    for rel in actual_files:
        if rel not in expected_files:
            errors.append(f"gen/{rel} not in .regen_manifest.json (stale or hand-added file)")

    # 2. Verify CMakeLists.txt compiler discipline flags
    if not CMAKE_LISTS.is_file():
        errors.append("Missing CMakeLists.txt at repository root")
    else:
        cmake_text = CMAKE_LISTS.read_text(encoding="utf-8")
        for flag in REQUIRED_CMAKE_FLAGS:
            if flag not in cmake_text:
                errors.append(f"CMakeLists.txt missing required compiler discipline flag: {flag}")

    if errors:
        print(f"[G5 FAIL] {len(errors)} build/discipline violation(s):", file=sys.stderr)
        for e in errors:
            print(f"  - {e}", file=sys.stderr)
        return 1

    # 3. Verify built binary exists (build if build/ is already configured)
    if (BUILD_DIR / "CMakeCache.txt").is_file():
        res = subprocess.run(
            ["cmake", "--build", str(BUILD_DIR), "--config", "Release", "--parallel"],
            cwd=REPO_ROOT,
            capture_output=True,
            text=True,
        )
        if res.returncode != 0:
            print(f"[G5 FAIL] CMake build failed:\n{res.stdout}\n{res.stderr}", file=sys.stderr)
            return 1

    exe = find_exe()
    if exe is None:
        print("[G5 FAIL] Built rct1sw executable not found in build/. Configure & build with CMake first.", file=sys.stderr)
        return 1

    # 4. Smoke-test --dry-run (verifies link + dispatch table init)
    dry = subprocess.run([str(exe), "--dry-run"], cwd=REPO_ROOT, capture_output=True, text=True, timeout=30)
    if dry.returncode != 0 or "dry-run OK" not in dry.stdout:
        print(f"[G5 FAIL] {exe.name} --dry-run failed (rc={dry.returncode}):\n{dry.stdout}\n{dry.stderr}", file=sys.stderr)
        return 1

    print(
        f"[G5 PASS] Clean build & compiler discipline verified "
        f"({len(expected_files)} gen/ files hash-verified, {exe.relative_to(REPO_ROOT).as_posix()} --dry-run OK)."
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
