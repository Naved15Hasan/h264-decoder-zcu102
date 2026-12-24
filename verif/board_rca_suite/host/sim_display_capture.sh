#!/usr/bin/env bash
# RCA: simulate a short stream with the current RTL and capture what the DISPLAY path streams out
# (DPB display read -> OutFmt), for the frame held after decode. Design files are not modified.
# usage: sim_display_capture.sh <stream.264> <decode_frames> [capture_frames]
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"; REPO="$(cd "${HERE}/../../.." && pwd)"
VDIR="${REPO}/verif/tests/realworld_verilator"; MDIR="${HERE}/obj_dir_dispcap"; BIN="${MDIR}/Vh264_decoder_top"
STREAM="$(readlink -f "$1")"; NF="$2"; NC="${3:-1}"; NAME="$(basename "${STREAM}" .264)"
WORK="${HERE}/sim_out/dispcap_${NAME}_${NF}f${TB_EXTRA:+_tail}"; mkdir -p "${WORK}"
if [ ! -x "${BIN}" ] || [ "${HERE}/tb_display_capture.cpp" -nt "${BIN}" ]; then
    INC=(); for ip in nal cavlc iqit intrapred motioncomp recon deblock dpb_memsys outfmt_display; do INC+=("-I${REPO}/hw/vivado/ip_repo/${ip}/verilog"); done
    (cd "${VDIR}" && verilator --cc -O3 --threads 6 \
        -Wno-WIDTH -Wno-UNUSED -Wno-UNOPTFLAT -Wno-BLKANDNBLK -Wno-CASEINCOMPLETE -Wno-UNSIGNED -Wno-DECLFILENAME \
        -Wno-BLKLOOPINIT -Wno-STMTDLY -Wno-COMBDLY -Wno-INITIALDLY -Wno-CASEX -Wno-LITENDIAN \
        -I"${VDIR}/vstub" "${INC[@]}" -I"${REPO}/hw/rtl" -CFLAGS "-O3 -march=native" -LDFLAGS "-pthread" \
        -f "${VDIR}/verilator_files.f" --top-module h264_decoder_top \
        --exe "${HERE}/tb_display_capture.cpp" --Mdir "${MDIR}") > "${WORK}/build.log" 2>&1
    make -C "${MDIR}" -j "$(nproc)" -f Vh264_decoder_top.mk Vh264_decoder_top >> "${WORK}/build.log" 2>&1
fi
ffmpeg -v error -y -i "${STREAM}" -vsync 0 -frames:v "${NF}" -f rawvideo -pix_fmt yuv420p "${WORK}/ref.yuv"
(cd "${VDIR}" && CAPTURE_OUT="${WORK}/display.raw24" CAPTURE_FRAMES="${NC}" timeout 3600 taskset -c 0-5 "${BIN}" "${STREAM}" "${NF}" "${WORK}/dut.yuv" $(( NF * 15000000 + NC * 8000000 + 20000000 )) ${TB_EXTRA:-}) > "${WORK}/sim.log" 2>&1 || true
grep -E 'committed|CAPTURE|DIAG' "${WORK}/sim.log"
echo "out: ${WORK}"
