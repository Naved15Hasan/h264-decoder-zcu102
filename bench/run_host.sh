#!/usr/bin/env bash
# One-shot host-side benchmark: corpus -> implementation metrics -> software baseline
# -> cycle model -> report. Each step skips itself when its output already exists
# unless --force is given.
#   bench/run_host.sh [--force] [--sim-frames N] [--sim-jobs J] [--board <bench_report.tar.gz>]
set -euo pipefail
B="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
R="${B}/results/host"
FORCE=0 NF=4 J=4 BOARD=""
while [ $# -gt 0 ]; do
    case "$1" in --force) FORCE=1;; --sim-frames) NF="$2"; shift;; --sim-jobs) J="$2"; shift;;
                 --board) BOARD="$2"; shift;; *) echo "unknown $1"; exit 2;; esac; shift
done
step() { echo; echo "=== $* ==="; }
step "1/5 corpus";      { [ "${FORCE}" = 0 ] && [ -s "${B}/corpus/streams/manifest.csv" ]; } || "${B}/corpus/gen_corpus.sh"
step "2/5 implementation metrics"; { [ "${FORCE}" = 0 ] && [ -s "${R}/impl_v5_2/util_cells.csv" ]; } || "${B}/host/run_impl_metrics.sh"
step "3/5 host software baseline"; { [ "${FORCE}" = 0 ] && [ -s "${R}/sw_host/host_sw.csv" ]; } || "${B}/host/sw_baseline_host.sh"
step "4/5 cycle model (Verilator)"; { [ "${FORCE}" = 0 ] && [ -s "${R}/sim/sim_cycles.csv" ]; } || "${B}/host/sim_cycles.sh" -n "${NF}" -j "${J}"
step "5/5 report";      python3 "${B}/analysis/analyze.py" ${BOARD:+"${BOARD}"}
