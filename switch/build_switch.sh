#!/usr/bin/env bash
# Build rct1sw.nro for Nintendo Switch using devkitA64 + libnx + switch-sdl2.
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${1:-${REPO_ROOT}/build-switch}"
BUILD_TYPE="${BUILD_TYPE:-Release}"

if [[ -z "${DEVKITPRO:-}" && -d "/opt/devkitpro" ]]; then
    export DEVKITPRO="/opt/devkitpro"
fi
if [[ -z "${DEVKITPRO:-}" ]]; then
    echo "ERROR: DEVKITPRO is not set and /opt/devkitpro does not exist." >&2
    echo "Install devkitA64 + libnx + switch-sdl2, or run inside devkitpro/devkita64 Docker." >&2
    exit 1
fi

if [[ ! -f "${REPO_ROOT}/gen/recomp_dispatch.c" ]]; then
    echo "ERROR: gen/recomp_dispatch.c not found. Run 'python tools/regen.py' first." >&2
    exit 1
fi

GEN_ARGS=()
if command -v ninja >/dev/null 2>&1; then
    GEN_ARGS=(-G Ninja)
fi

cmake -S "${REPO_ROOT}" -B "${BUILD_DIR}" \
    -DCMAKE_TOOLCHAIN_FILE="${REPO_ROOT}/switch/toolchain-switch.cmake" \
    -DCMAKE_BUILD_TYPE="${BUILD_TYPE}" \
    "${GEN_ARGS[@]}"

cmake --build "${BUILD_DIR}" --parallel

if [[ -f "${BUILD_DIR}/rct1sw.nro" ]]; then
    echo "[SWITCH] Built NRO: ${BUILD_DIR}/rct1sw.nro ($(stat -c%s "${BUILD_DIR}/rct1sw.nro") bytes)"
fi
