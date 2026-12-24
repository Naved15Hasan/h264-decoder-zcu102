#!/bin/bash
set -euo pipefail
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
CSC_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"
REPO_ROOT="$(cd "${CSC_ROOT}/../../.." && pwd)"
WORK_DIR="/tmp/xsim_csc_work"
LOG_FILE="${1:-${REPO_ROOT}/verif/artifacts/logs/rtl_unit_csc_ycbcr_to_rgb.log}"

source "${XILINX_VIVADO:?set XILINX_VIVADO to the Vivado 2024.1 install folder}/settings64.sh"
rm -rf "${WORK_DIR}"
mkdir -p "${WORK_DIR}" "$(dirname "${LOG_FILE}")"
cd "${WORK_DIR}"

{
    echo "[CSC-XSIM] Compiling csc_ycbcr444_to_rgb888..."
    xvlog -work work \
        "${CSC_ROOT}/src/csc_ycbcr444_to_rgb888.v" \
        "${CSC_ROOT}/tb/tb_csc_ycbcr444_to_rgb888.v"
    echo "[CSC-XSIM] Elaborating tb_csc_ycbcr444_to_rgb888..."
    xelab -debug typical -top work.tb_csc_ycbcr444_to_rgb888 -snapshot tb_csc_sim
    echo "[CSC-XSIM] Running XSim..."
    xsim tb_csc_sim -runall
} 2>&1 | tee "${LOG_FILE}"
