#!/usr/bin/env bash
# Package build-switch/rct1sw.elf into a standalone Nintendo Switch NSP
# (build-switch/rct1sw.nsp) with the original Xbox $$XTIMAGE icon using
# hacBrewPack, and refresh build-switch/rct1sw.nro with the same icon.
#
# Output is strictly local (gitignored per Gate G0). Never distribute NSPs
# or NROs linked with lifted game code.
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${1:-${REPO_ROOT}/build-switch}"
XBE_PATH="${XBE_PATH:-${REPO_ROOT}/work/Rollercoaster Tycoon/rct_american.xbe}"
PROD_KEYS="${PROD_KEYS:-${REPO_ROOT}/work/ryujinx_smoke/system/prod.keys}"
HACBREWPACK_BIN="${HACBREWPACK_BIN:-${REPO_ROOT}/work/tools/hacbrewpack/hacbrewpack}"
TITLE_ID="01004947002e0000"
APP_TITLE="RollerCoaster Tycoon"
APP_AUTHOR="rct1-sw"
APP_VERSION="0.7.0"

if [[ -z "${DEVKITPRO:-}" && -d "/opt/devkitpro" ]]; then
    export DEVKITPRO="/opt/devkitpro"
fi
TOOLS_BIN="${DEVKITPRO}/tools/bin"

for tool in elf2nso npdmtool nacptool elf2nro; do
    if [[ ! -x "${TOOLS_BIN}/${tool}" ]]; then
        echo "ERROR: ${TOOLS_BIN}/${tool} not found. Install devkitPro switch-dev." >&2
        exit 1
    fi
done

ELF_PATH="${BUILD_DIR}/rct1sw.elf"
if [[ ! -f "${ELF_PATH}" ]]; then
    echo "ERROR: ${ELF_PATH} not found. Run switch/build_switch.sh first." >&2
    exit 1
fi

ICON_PATH="${BUILD_DIR}/icon.jpg"
if [[ ! -f "${ICON_PATH}" ]]; then
    if [[ ! -f "${XBE_PATH}" ]]; then
        echo "ERROR: Neither ${ICON_PATH} nor ${XBE_PATH} exists." >&2
        exit 1
    fi
    python3 "${REPO_ROOT}/tools/extract_xbox_icon.py" --xbe "${XBE_PATH}" --out "${ICON_PATH}"
fi

# Refresh NRO with the Xbox OG icon embedded
NACP_PATH="${BUILD_DIR}/rct1sw.nacp"
NRO_PATH="${BUILD_DIR}/rct1sw.nro"
"${TOOLS_BIN}/nacptool" --create "${APP_TITLE}" "${APP_AUTHOR}" "${APP_VERSION}" "${NACP_PATH}"
"${TOOLS_BIN}/elf2nro" "${ELF_PATH}" "${NRO_PATH}" "--nacp=${NACP_PATH}" "--icon=${ICON_PATH}"
echo "[NRO] Packaged with icon: ${NRO_PATH} ($(stat -c%s "${NRO_PATH}") bytes)"

# Check prod.keys
if [[ ! -f "${PROD_KEYS}" ]]; then
    echo "ERROR: prod.keys not found at ${PROD_KEYS}." >&2
    echo "Set PROD_KEYS=/path/to/prod.keys and re-run." >&2
    exit 1
fi

# Locate or build hacBrewPack locally in work/tools/hacbrewpack (gitignored)
if [[ ! -x "${HACBREWPACK_BIN}" ]]; then
    if command -v hacbrewpack >/dev/null 2>&1; then
        HACBREWPACK_BIN="$(command -v hacbrewpack)"
    else
        echo "[NSP] Building hacBrewPack locally into ${REPO_ROOT}/work/tools/hacbrewpack ..."
        mkdir -p "${REPO_ROOT}/work/tools"
        if [[ ! -d "${REPO_ROOT}/work/tools/hacbrewpack/.git" ]]; then
            git clone --depth 1 https://github.com/rlaphoenix/hacBrewPack.git "${REPO_ROOT}/work/tools/hacbrewpack"
        fi
        if [[ ! -f "${REPO_ROOT}/work/tools/hacbrewpack/config.mk" && -f "${REPO_ROOT}/work/tools/hacbrewpack/config.mk.template" ]]; then
            cp "${REPO_ROOT}/work/tools/hacbrewpack/config.mk.template" "${REPO_ROOT}/work/tools/hacbrewpack/config.mk"
        fi
        make -C "${REPO_ROOT}/work/tools/hacbrewpack" -j"$(nproc)"
        HACBREWPACK_BIN="${REPO_ROOT}/work/tools/hacbrewpack/hacbrewpack"
    fi
fi

# Stage ExeFS + ControlFS
STAGE_DIR="${BUILD_DIR}/nsp_stage"
rm -rf "${STAGE_DIR}"
mkdir -p "${STAGE_DIR}/exefs" "${STAGE_DIR}/control" "${STAGE_DIR}/nca" "${STAGE_DIR}/nsp" "${STAGE_DIR}/temp" "${STAGE_DIR}/backup"

"${TOOLS_BIN}/elf2nso" "${ELF_PATH}" "${STAGE_DIR}/exefs/main"
"${TOOLS_BIN}/npdmtool" "${REPO_ROOT}/switch/rct1sw.npdm.json" "${STAGE_DIR}/exefs/main.npdm"

"${TOOLS_BIN}/nacptool" --create "${APP_TITLE}" "${APP_AUTHOR}" "${APP_VERSION}" "${STAGE_DIR}/control/control.nacp" "--titleid=${TITLE_ID}"
cp "${ICON_PATH}" "${STAGE_DIR}/control/icon_AmericanEnglish.dat"

# Pack properly encrypted Program, Control, and Meta NCAs into a standalone NSP
(
cd "${STAGE_DIR}"
"${HACBREWPACK_BIN}" -k "${PROD_KEYS}" \
    --exefsdir "${STAGE_DIR}/exefs" \
    --controldir "${STAGE_DIR}/control" \
    --ncadir "${STAGE_DIR}/nca" \
    --nspdir "${STAGE_DIR}/nsp" \
    --tempdir "${STAGE_DIR}/temp" \
    --backupdir "${STAGE_DIR}/backup" \
    --noromfs \
    --nologo
)

OUT_NSP="${BUILD_DIR}/rct1sw.nsp"
cp "${STAGE_DIR}/nsp/${TITLE_ID}.nsp" "${OUT_NSP}"
echo "[NSP] Built standalone NSP: ${OUT_NSP} ($(stat -c%s "${OUT_NSP}") bytes)"
