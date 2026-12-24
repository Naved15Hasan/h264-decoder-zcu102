#!/usr/bin/env bash
# Post-route timing / area / power extraction for a routed checkpoint (read-only).
#   bench/host/run_impl_metrics.sh [<post_route.dcp>] [<label>] [<activity.saif> <strip_path>]
# Default checkpoint: the v5.2 build that produced the deployed RC1_815922d bitstream.
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO="$(cd "${HERE}/../.." && pwd)"
DCP="${1:-${REPO}/hw/vivado/work_v5_2_cr_fix/impl/post_route.dcp}"
LABEL="${2:-impl_v5_2}"
OUT="${REPO}/bench/results/host/${LABEL}"
[ -f "${DCP}" ] || { echo "checkpoint not found: ${DCP} (rebuild with hw/vivado/scripts/run_bitstream.tcl)"; exit 1; }
: "${XILINX_VIVADO:?source the Vivado 2024.1 settings64.sh first}"
command -v vivado >/dev/null || . "${XILINX_VIVADO}/settings64.sh"
mkdir -p "${OUT}"
# The bitstream inside the run directory must match the one deployed on the board.
BIT="$(dirname "${DCP}")/h264_system_top.bit"
[ -f "${BIT}" ] && echo "checkpoint bitstream sha256: $(sha256sum "${BIT}" | cut -c1-16)..." | tee "${OUT}/provenance.txt"
echo "dcp=${DCP}" >> "${OUT}/provenance.txt"
cd "${OUT}"
vivado -mode batch -nojournal -log vivado.log -source "${HERE}/impl_metrics.tcl" \
       -tclargs "${DCP}" "${OUT}" ${3:+"$3"} ${4:+"$4"} > run.out 2>&1
grep -q IMPL_METRICS_DONE run.out && echo "reports in ${OUT}" || { echo "vivado failed; see ${OUT}/run.out"; exit 1; }
