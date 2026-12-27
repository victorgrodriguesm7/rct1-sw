#!/usr/bin/env bash
# Package build-switch/rct1sw.elf into a standalone Nintendo Switch NSP
# (build-switch/rct1sw.nsp) with the original Xbox $$XTIMAGE icon, and also
# refresh build-switch/rct1sw.nro with the same icon.
#
# Output is strictly local (gitignored per Gate G0). Never distribute NSPs
# or NROs linked with lifted game code.
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${1:-${REPO_ROOT}/build-switch}"
XBE_PATH="${XBE_PATH:-${REPO_ROOT}/work/Rollercoaster Tycoon/rct_american.xbe}"
PROD_KEYS="${PROD_KEYS:-${REPO_ROOT}/work/ryujinx_smoke/system/prod.keys}"
HACPACK_BIN="${HACPACK_BIN:-${REPO_ROOT}/work/tools/hacpack/hacpack}"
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

# Locate or build hacpack locally in work/tools/hacpack (gitignored)
if [[ ! -x "${HACPACK_BIN}" ]]; then
    if command -v hacpack >/dev/null 2>&1; then
        HACPACK_BIN="$(command -v hacpack)"
    else
        echo "[NSP] Building hacpack locally into ${REPO_ROOT}/work/tools/hacpack ..."
        mkdir -p "${REPO_ROOT}/work/tools"
        if [[ ! -d "${REPO_ROOT}/work/tools/hacpack/.git" ]]; then
            git clone --depth 1 https://github.com/DarkMatterCore/hacPack.git "${REPO_ROOT}/work/tools/hacpack"
        fi
        if [[ ! -f "${REPO_ROOT}/work/tools/hacpack/config.mk" && -f "${REPO_ROOT}/work/tools/hacpack/config.mk.template" ]]; then
            cp "${REPO_ROOT}/work/tools/hacpack/config.mk.template" "${REPO_ROOT}/work/tools/hacpack/config.mk"
        fi
        make -C "${REPO_ROOT}/work/tools/hacpack" -j"$(nproc)"
        HACPACK_BIN="${REPO_ROOT}/work/tools/hacpack/hacpack"
    fi
fi

# Stage ExeFS + ControlFS
STAGE_DIR="${BUILD_DIR}/nsp_stage"
rm -rf "${STAGE_DIR}"
mkdir -p "${STAGE_DIR}/exefs" "${STAGE_DIR}/control" "${STAGE_DIR}/nca" "${STAGE_DIR}/nsp"

"${TOOLS_BIN}/elf2nso" "${ELF_PATH}" "${STAGE_DIR}/exefs/main"
"${TOOLS_BIN}/npdmtool" "${REPO_ROOT}/switch/rct1sw.npdm.json" "${STAGE_DIR}/exefs/main.npdm"

"${TOOLS_BIN}/nacptool" --create "${APP_TITLE}" "${APP_AUTHOR}" "${APP_VERSION}" "${STAGE_DIR}/control/control.nacp"
cp "${ICON_PATH}" "${STAGE_DIR}/control/icon_AmericanEnglish.dat"

# Build Program NCA, Control NCA, Meta NCA, and final NSP (run inside STAGE_DIR
# so hacpack temp/backup directories never pollute the repository root)
(
cd "${STAGE_DIR}"

"${HACPACK_BIN}" -k "${PROD_KEYS}" --type nca --ncatype program --plaintext \
    --titleid "${TITLE_ID}" --exefsdir "${STAGE_DIR}/exefs" \
    --outdir "${STAGE_DIR}/nca"

"${HACPACK_BIN}" -k "${PROD_KEYS}" --type nca --ncatype control \
    --titleid "${TITLE_ID}" --romfsdir "${STAGE_DIR}/control" \
    --outdir "${STAGE_DIR}/nca"

PROG_NCA="$(ls "${STAGE_DIR}/nca/"*.nca | head -n 1)"
CTRL_NCA="$(ls "${STAGE_DIR}/nca/"*.nca | tail -n 1)"
# Identify Program vs Control NCA cleanly via size (Program NCA > Control NCA)
SIZE1="$(stat -c%s "${PROG_NCA}")"
SIZE2="$(stat -c%s "${CTRL_NCA}")"
if [[ "${SIZE1}" -lt "${SIZE2}" ]]; then
    TMP="${PROG_NCA}"
    PROG_NCA="${CTRL_NCA}"
    CTRL_NCA="${TMP}"
fi

"${HACPACK_BIN}" -k "${PROD_KEYS}" --type nca --ncatype meta --titletype application \
    --titleid "${TITLE_ID}" \
    --programnca "${PROG_NCA}" \
    --controlnca "${CTRL_NCA}" \
    --outdir "${STAGE_DIR}/nca"

"${HACPACK_BIN}" -k "${PROD_KEYS}" --type nsp \
    --titleid "${TITLE_ID}" \
    --ncadir "${STAGE_DIR}/nca" \
    --outdir "${STAGE_DIR}/nsp"
)

OUT_NSP="${BUILD_DIR}/rct1sw.nsp"
cp "${STAGE_DIR}/nsp/${TITLE_ID}.nsp" "${OUT_NSP}"
echo "[NSP] Built standalone NSP: ${OUT_NSP} ($(stat -c%s "${OUT_NSP}") bytes)"
