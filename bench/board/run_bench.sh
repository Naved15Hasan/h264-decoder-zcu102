#!/usr/bin/env bash
# =============================================================================
# ZCU102 H.264 decoder -- board benchmark suite (run on the ZCU102 as root)
#
# Observation only: it loads the same bitstream/overlays as the deploy kit and
# drives the decoder through the deploy-kit HAL. Nothing in the design changes.
#
#   sudo ./run_bench.sh                 # full run (~30-40 min with REPS=5, soak 5 min)
#   sudo ./run_bench.sh --quick         # ~6 min subset (REPS=3, soak 1 min)
#   options: --reps N  --soak-min N  --only "B03 B04"  --no-load  --udmabuf NAME
#            --skip-sw  --include-probes  --out DIR
#
# Cases:  B00 environment   B01 sanity (gate)    B02 idle/TPG power
#         B03 throughput+latency matrix (warm-up + N reps per stream, power at 50 Hz)
#         B04 steady-state decode power    B05 paced real-time 24/30/60 fps
#         B06 soak    B07 A53 software baseline (ffmpeg, if installed)    B08 final
#         B09 envelope probes (opt-in: legal streams the decoder rejects; may need a PL reprogram)
#
# Result: bench_report_<UTC>.tar.gz next to this script. Copy it to the host and run
#         bench/analysis/analyze.py on it.
# =============================================================================
set -uo pipefail
SUITE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
KIT="${SUITE}/kit"
STREAMS="${SUITE}/streams"
BENCH="${SUITE}/tools/bin/h264_bench"
PROBE="${SUITE}/tools/bin/rca_probe"
PLAYER="${KIT}/bin/h264_player_hw"
BRINGUP="${KIT}/bin/zcu102_hdmi_bringup"
UDMABUF="h264buf"
QUICK=0 REPS=5 SOAK_MIN=5 ONLY="" SKIP_LOAD=0 SKIP_SW=0 PROBES=0 OUT_BASE="${SUITE}/results"

while [ $# -gt 0 ]; do
    case "$1" in
        --quick|-q)  QUICK=1; REPS=3; SOAK_MIN=1 ;;
        --reps)      REPS="$2"; shift ;;
        --soak-min)  SOAK_MIN="$2"; shift ;;
        --only)      ONLY="$2"; shift ;;
        --no-load)   SKIP_LOAD=1 ;;
        --skip-sw)   SKIP_SW=1 ;;
        --include-probes) PROBES=1 ;;
        --udmabuf)   UDMABUF="$2"; shift ;;
        --out)       OUT_BASE="$2"; shift ;;
        -h|--help)   sed -n 2,22p "$0"; exit 0 ;;
        *) echo "unknown option $1"; exit 2 ;;
    esac
    shift
done
if [ "${BENCH_MOCK:-0}" = 1 ]; then            # host dry-run of the plumbing (tools/mock)
    BENCH="${SUITE}/tools/mock/h264_bench"; PROBE="${SUITE}/tools/mock/rca_probe"
    PLAYER="${SUITE}/tools/mock/h264_player_hw"; BRINGUP="${SUITE}/tools/mock/zcu102_hdmi_bringup"
    SKIP_LOAD=1
elif [ "$(id -u)" -ne 0 ]; then
    echo "ERROR: run as root: sudo $0 $*"; exit 1
fi

TS="$(date -u +%Y%m%d_%H%M%SZ)"
OUT="${OUT_BASE}/bench_${TS}"
mkdir -p "${OUT}"
: > "${OUT}/results.tsv"; : > "${OUT}/bench_lines.txt"
export SUITE KIT STREAMS BENCH PROBE PLAYER BRINGUP UDMABUF QUICK REPS SOAK_MIN OUT
. "${SUITE}/lib/common.sh"
. "${SUITE}/lib/tests.sh"
DMESG_START=$(dmesg_mark)
chmod +x "${BENCH}" "${PROBE}" "${PLAYER}" "${BRINGUP}" 2>/dev/null || true

{
    echo "suite=$(sed -n 's/^suite=//p' "${SUITE}/VERSION" 2>/dev/null)"
    cat "${SUITE}/VERSION" 2>/dev/null
    echo "timestamp_utc=${TS}"
    echo "hostname=$(hostname)"
    echo "options=quick:${QUICK} reps:${REPS} soak_min:${SOAK_MIN} only:${ONLY:-all} skip_sw:${SKIP_SW} probes:${PROBES}"
} > "${OUT}/meta.txt"
hdr "ZCU102 H.264 benchmark -> ${OUT}"
cat "${OUT}/meta.txt"

# integrity of the bundle (streams + binaries)
if (cd "${SUITE}" && sha256sum -c --quiet SHA256SUMS > "${OUT}/sha256_check.txt" 2>&1); then
    log "bundle checksums OK"
else
    log "WARNING: bundle checksum mismatches (see sha256_check.txt)"
fi

# PL present? (same as the deploy kit's 01 step)
if [ "${SKIP_LOAD}" != 1 ]; then
    if [ "$(pl_magic)" != "0xdeadbeef" ] || [ ! -e "/dev/${UDMABUF}" ]; then
        hdr "PL not loaded -> kit/01_load_overlay.sh"
        (cd "${KIT}" && ./01_load_overlay.sh) > "${OUT}/load_overlay.log" 2>&1 || true
        tail -n 5 "${OUT}/load_overlay.log"
    else
        log "PL already loaded (DIAG magic OK, /dev/${UDMABUF} present)"
    fi
fi

if [ "${BENCH_MOCK:-0}" = 1 ]; then set_performance() { :; }; restore_governor() { :; }; fi
set_performance
trap 'restore_governor' EXIT

run_case() {
    local id="$1" fn="$2"
    if [ -n "${ONLY}" ] && ! echo " ${ONLY} " | grep -q " ${id} "; then return 0; fi
    hdr "${fn}"
    local t0; t0=$(date +%s)
    "${fn}"; local rc=$?
    log "${fn} took $(( $(date +%s) - t0 )) s (rc=${rc})"
    return ${rc}
}

run_case B00 B00_environment
if ! run_case B01 B01_sanity; then
    hdr "ABORT: sanity decode failed - the decoder is not healthy."
    echo "Reprogram the PL (echo <bit.bin> > /sys/class/fpga_manager/fpga0/firmware), redo HDMI bring-up, rerun."
else
    run_case B02 B02_power_baseline
    run_case B03 B03_throughput
    run_case B04 B04_power_decode
    run_case B05 B05_realtime
    run_case B06 B06_soak
    [ "${SKIP_SW}" = 1 ] || run_case B07 B07_sw_baseline
    [ "${PROBES}" = 1 ] && run_case B09 B09_envelope_probes
fi
run_case B08 B08_final

np=$(grep -c $'\tPASS\t' "${OUT}/results.tsv"); nf=$(grep -c $'\tFAIL\t' "${OUT}/results.tsv")
echo "PASS=${np} FAIL=${nf}" >> "${OUT}/meta.txt"
TAR="${SUITE}/bench_report_${TS}.tar.gz"
tar -czf "${TAR}" -C "${OUT_BASE}" "bench_${TS}"
hdr "DONE: PASS=${np} FAIL=${nf}"
echo "Report bundle: ${TAR} ($(du -h "${TAR}" | cut -f1))"
echo "Copy it back:  scp root@<zcu102-ip>:${TAR} .   then: python3 bench/analysis/analyze.py <tarball>"
