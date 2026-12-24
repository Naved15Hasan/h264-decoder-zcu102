#!/usr/bin/env bash
# Host-side decode cross-check: runs the CURRENT RTL in Verilator on a stream,
# dumps every committed DPB frame exactly as written to DDR (decode + deblock + DPB write-back
# path, NOT the display/HDMI path), and compares it frame-by-frame with ffmpeg's reference decode.
#
#   ./host/sim_crosscheck.sh <stream.264> [frames] [threads]
#
# Interpretation:
#   - mismatches/green/shift here  => bug is in decoded PIXEL DATA (HLS/RTL decode or DPB write-back)
#   - bit-exact here but green/split on the board => display read / OutFmt / vid_out / HDMI / board-level
# Runtime: roughly 1-2.5 min per 1080p frame with 6 threads.
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO="$(cd "${HERE}/../../.." && pwd)"
VDIR="${REPO}/verif/tests/realworld_verilator"
MDIR="${HERE}/obj_dir_rca"
BIN="${MDIR}/Vh264_decoder_top"

STREAM="$(readlink -f "${1:?usage: $0 <stream.264> [frames] [threads]}")"
NF="${2:-10}"
THREADS="${3:-6}"
NAME="$(basename "${STREAM}" .264)"
WORK="${HERE}/sim_out/${NAME}_${NF}f"
mkdir -p "${WORK}"
LOG="${WORK}/sim.log"

# --- stream conformance (the decoder supports Constrained Baseline / CAVLC / 1 ref / no B only) ---
prof="$(ffprobe -v error -select_streams v:0 -show_entries stream=profile,refs,has_b_frames,width,height -of default=nw=1 "${STREAM}" | tr '\n' ' ')"
echo "[xcheck] stream: ${STREAM}  (${prof})" | tee "${LOG}"
case "${prof}" in *"profile=High"*|*"profile=Main"*|*"has_b_frames=1"*|*"has_b_frames=2"*)
    echo "[xcheck] WARNING: stream uses features outside Constrained Baseline - decoder output is undefined." | tee -a "${LOG}";;
esac

# --- (re)build Verilator model from the current RTL if missing or stale ---
newest_src="$(find "${REPO}/hw/rtl" "${REPO}/hw/vivado/ip_repo" -name '*.v' -newer "${BIN}" 2>/dev/null | head -n1 || true)"
if [ ! -x "${BIN}" ] || [ -n "${newest_src}" ] || [ "${VDIR}/tb_verilator_pub.cpp" -nt "${BIN}" ]; then
    echo "[xcheck] building Verilator model from current RTL -> ${MDIR} (several minutes)" | tee -a "${LOG}"
    INC=()
    for ip in nal cavlc iqit intrapred motioncomp recon deblock dpb_memsys outfmt_display; do
        INC+=("-I${REPO}/hw/vivado/ip_repo/${ip}/verilog")
    done
    (cd "${VDIR}" && verilator --cc -O3 --threads "${THREADS}" \
        -Wno-WIDTH -Wno-UNUSED -Wno-UNOPTFLAT -Wno-BLKANDNBLK -Wno-CASEINCOMPLETE -Wno-UNSIGNED -Wno-DECLFILENAME \
        -Wno-BLKLOOPINIT -Wno-STMTDLY -Wno-COMBDLY -Wno-INITIALDLY -Wno-CASEX -Wno-LITENDIAN \
        -I"${VDIR}/vstub" "${INC[@]}" -I"${REPO}/hw/rtl" \
        -CFLAGS "-O3 -march=native" -LDFLAGS "-pthread" \
        -f "${VDIR}/verilator_files.f" --top-module h264_decoder_top \
        --exe "${VDIR}/tb_verilator_pub.cpp" --Mdir "${MDIR}") >> "${WORK}/build.log" 2>&1
    make -C "${MDIR}" -j "$(nproc)" -f Vh264_decoder_top.mk Vh264_decoder_top >> "${WORK}/build.log" 2>&1
    echo "[xcheck] build OK" | tee -a "${LOG}"
fi

# --- reference decode ---
ffmpeg -v error -y -i "${STREAM}" -vsync 0 -frames:v "${NF}" -f rawvideo -pix_fmt yuv420p "${WORK}/ref.yuv"

# --- run DUT (the model reads .dat ROM images / hex tables from its working dir) ---
echo "[xcheck] simulating ${NF} frames (threads=${THREADS})" | tee -a "${LOG}"
T0=$(date +%s)
set +e
(cd "${VDIR}" && timeout $(( NF * 600 + 600 )) taskset -c 0-$(( THREADS - 1 )) "${BIN}" "${STREAM}" "${NF}" "${WORK}/dut.yuv" $(( NF * 15000000 + 20000000 ))) >> "${LOG}" 2>&1
rc=$?
set -e
echo "[xcheck] sim rc=${rc} elapsed=$(( $(date +%s) - T0 ))s committed=$(grep -c 'committed' "${LOG}")" | tee -a "${LOG}"
grep -E "STALL|WATCHDOG|FAULT|ERROR" "${LOG}" | head -n 20 || true

python3 "${HERE}/yuv_compare.py" "${WORK}/dut.yuv" "${WORK}/ref.yuv" --csv "${WORK}/per_frame.csv" | tee "${WORK}/compare.txt"
echo "[xcheck] artefacts: ${WORK}"
