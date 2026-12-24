#!/usr/bin/env bash
# =============================================================================
# bench/host/sim_cycles.sh -- decode-engine capacity from the cycle-accurate
# Verilator model of the current RTL, plus a bit-exact check per frame.
#
#   [CPU_BASE=k] [SIM_OUT=dir] bench/host/sim_cycles.sh [-n frames] [-j parallel] [-t threads] [stream.264 ...]
#   (default: every stream in bench/corpus/streams/manifest.csv, 4 frames each)
#
# What it measures: core-clock cycles between successive frame commits. The
# testbench pulses vtc_vsync every 10,000 cycles and keeps the video sink always
# ready, but in v5.2 a DPB slot is reused only after the display path has scanned
# it, so light content commits at a fixed floor (~3.34 M cycles = ~59.8 fps at
# 200 MHz) whatever its complexity. Streams above that floor measure the decode
# engine; streams on it only give a lower bound (the analysis marks them).
#
# Memory model: the testbench's AXI DDR model is ideal (no refresh/bank
# conflicts), so these numbers are an upper bound for the board engine rate.
#
# Bit-exactness: every simulated frame's MD5 is compared with ffmpeg's
# reference decode (bench/corpus/streams/<s>.framemd5).
#
# Output: bench/results/host/sim/<stream>/{sim.log,frames.csv} and
#         bench/results/host/sim/sim_cycles.csv
#   (stream,frame,commit_cyc,frame_cyc,fps_at_200mhz,md5_match)
# Runtime: ~1-2.5 min per 1080p frame per job (6 threads each).
# =============================================================================
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO="$(cd "${HERE}/../.." && pwd)"
VDIR="${REPO}/verif/tests/realworld_verilator"
MDIR="${SIM_MODEL_DIR:-${REPO}/bench/build/obj_dir_bench}"
BIN="${MDIR}/Vh264_decoder_top"
CORPUS="${REPO}/bench/corpus/streams"
OUT="${SIM_OUT:-${REPO}/bench/results/host/sim}"
NF=4 PAR=4 THREADS=6
CPU_BASE="${CPU_BASE:-0}"
SEC_PER_FRAME="${SIM_SEC_PER_FRAME:-900}"      # wall-clock budget per frame (raise on a loaded host)
CYC_PER_FRAME="${SIM_CYC_PER_FRAME:-15000000}" # cycle budget per frame (dense intra pictures need ~34 M)   # first core to pin jobs to (run several invocations side by side)
while getopts "n:j:t:" o; do
    case "$o" in n) NF="$OPTARG";; j) PAR="$OPTARG";; t) THREADS="$OPTARG";; *) exit 2;; esac
done
shift $((OPTIND - 1))
mkdir -p "${OUT}"

# ---- build (or reuse) the model from the current RTL -----------------------------
newest_src="$(find "${REPO}/hw/rtl" "${REPO}/hw/vivado/ip_repo" -name '*.v' -newer "${BIN}" 2>/dev/null | head -n1 || true)"
if [ ! -x "${BIN}" ] || [ -n "${newest_src}" ] || [ "${VDIR}/tb_verilator_pub.cpp" -nt "${BIN}" ]; then
    echo "[sim] building Verilator model from current RTL -> ${MDIR}"
    INC=()
    for ip in nal cavlc iqit intrapred motioncomp recon deblock dpb_memsys outfmt_display; do
        INC+=("-I${REPO}/hw/vivado/ip_repo/${ip}/verilog")
    done
    mkdir -p "${MDIR}"
    (cd "${VDIR}" && verilator --cc -O3 --threads "${THREADS}" \
        -Wno-WIDTH -Wno-UNUSED -Wno-UNOPTFLAT -Wno-BLKANDNBLK -Wno-CASEINCOMPLETE -Wno-UNSIGNED -Wno-DECLFILENAME \
        -Wno-BLKLOOPINIT -Wno-STMTDLY -Wno-COMBDLY -Wno-INITIALDLY -Wno-CASEX -Wno-LITENDIAN \
        -I"${VDIR}/vstub" "${INC[@]}" -I"${REPO}/hw/rtl" \
        -CFLAGS "-O3 -march=native" -LDFLAGS "-pthread" \
        -f "${VDIR}/verilator_files.f" --top-module h264_decoder_top \
        --exe "${VDIR}/tb_verilator_pub.cpp" --Mdir "${MDIR}") > "${OUT}/build.log" 2>&1
    make -C "${MDIR}" -j "$(nproc)" -f Vh264_decoder_top.mk Vh264_decoder_top >> "${OUT}/build.log" 2>&1
fi
echo "[sim] model: ${BIN} ($(date -r "${BIN}" +%F\ %T))"

if [ $# -eq 0 ]; then
    mapfile -t STREAMS < <(awk -F, 'NR>1 {print $1}' "${CORPUS}/manifest.csv" | sed "s|^|${CORPUS}/|")
else
    STREAMS=("$@")
fi

run_one() {
    local st; st="$(readlink -f "$1")"
    local name; name="$(basename "${st}" .264)"
    local w="${OUT}/${name}"
    mkdir -p "${w}"
    # mirror the board: SEI / AUD / filler NALs are stripped before the DMA
    python3 - "${REPO}/bench/corpus" "${st}" "${w}/stripped.264" <<'EOF'
import sys
sys.path.insert(0, sys.argv[1])
from validate_stream import nal_units
d = open(sys.argv[2], "rb").read()
with open(sys.argv[3], "wb") as f:
    for _, nal in nal_units(d):
        if nal and (nal[0] & 0x1F) not in (6, 9, 12):
            f.write(b"\x00\x00\x00\x01" + nal)
EOF
    local total; total=$(awk -F, -v f="${name}.264" 'NR>1 && $1==f {print $3}' "${CORPUS}/manifest.csv")
    local nf="${NF}"; [ -n "${total}" ] && [ "${total}" -lt "${nf}" ] && nf="${total}"
    (cd "${VDIR}" && timeout $(( nf * SEC_PER_FRAME + 600 )) taskset -c "$2" "${BIN}" "${w}/stripped.264" "${nf}" "${w}/dut.yuv" \
        $(( nf * CYC_PER_FRAME + 20000000 )) --tail-framing) > "${w}/sim.log" 2>&1 || true
    local ref="${st%.264}.framemd5"; [ -f "${ref}" ] || ref="${CORPUS}/${name}.framemd5"
    python3 - "${w}" "${name}" "${ref}" <<'EOF'
import hashlib, os, re, sys
w, name, ref = sys.argv[1:4]
fs = 1920 * 1080 * 3 // 2
cyc = [int(m.group(1)) for m in re.finditer(r"Frame \d+ committed @ cyc=(\d+)", open(os.path.join(w, "sim.log")).read())]
refmd5 = []
if os.path.exists(ref):
    for line in open(ref):
        if line.startswith("#") or not line.strip():
            continue
        refmd5.append(line.strip().split(",")[-1].strip())
dut = open(os.path.join(w, "dut.yuv"), "rb").read() if os.path.exists(os.path.join(w, "dut.yuv")) else b""
rows = []
for k, c in enumerate(cyc):
    fc = c - (cyc[k - 1] if k else 0)
    frame = dut[k * fs:(k + 1) * fs]
    m = hashlib.md5(frame).hexdigest() if len(frame) == fs else ""
    ok = (m == refmd5[k]) if k < len(refmd5) and m else None
    rows.append((name, k + 1, c, fc, 200e6 / fc if fc else 0, ok))
with open(os.path.join(w, "frames.csv"), "w") as f:
    f.write("stream,frame,commit_cyc,frame_cyc,fps_at_200mhz,md5_match\n")
    for r in rows:
        f.write("%s,%d,%d,%d,%.3f,%s\n" % r)
okn = sum(1 for r in rows if r[5])
print("[sim] %-32s frames=%d bit-exact=%d/%d steady-cyc/frame=%s" % (
    name, len(rows), okn, len(rows),
    ("%.0f" % (sum(r[3] for r in rows[1:]) / (len(rows) - 1))) if len(rows) > 1 else "n/a"))
EOF
    rm -f "${w}/dut.yuv" "${w}/stripped.264"
}

# ---- run, PAR jobs at a time, each pinned to its own THREADS cores -----------------
i=0
for s in "${STREAMS[@]}"; do
    lo=$(( CPU_BASE + (i % PAR) * THREADS )); hi=$(( lo + THREADS - 1 ))
    run_one "$s" "${lo}-${hi}" &
    i=$(( i + 1 ))
    if [ $(( i % PAR )) -eq 0 ]; then wait; fi
done
wait
{ echo "stream,frame,commit_cyc,frame_cyc,fps_at_200mhz,md5_match"
  for f in "${OUT}"/*/frames.csv; do tail -n +2 "$f"; done; } > "${OUT}/sim_cycles.csv"
echo "[sim] wrote ${OUT}/sim_cycles.csv"
