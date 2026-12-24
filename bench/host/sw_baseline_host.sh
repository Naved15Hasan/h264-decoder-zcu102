#!/usr/bin/env bash
# Software reference: ffmpeg/libavcodec H.264 decode speed on the host CPU for the
# same corpus (1 thread and all threads; frame threading). Output to null, so this is
# pure decode throughput. 3 runs each; the analysis takes the median.
#   bench/host/sw_baseline_host.sh [stream.264 ...]
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO="$(cd "${HERE}/../.." && pwd)"
CORPUS="${REPO}/bench/corpus/streams"
OUT="${REPO}/bench/results/host/sw_host"
mkdir -p "${OUT}"
[ $# -gt 0 ] || set -- "${CORPUS}"/*.264
CPU="$(lscpu | sed -n 's/^Model name: *//p' | head -n1)"
{
  echo "# cpu=${CPU} nproc=$(nproc) $(ffmpeg -hide_banner -version | head -n1)"
  echo "stream,threads,run,frames,rtime_s,fps"
} > "${OUT}/host_sw.csv"
for s in "$@"; do
    for th in 1 0; do
        for r in 1 2 3; do
            log=$(ffmpeg -hide_banner -nostdin -benchmark -threads "${th}" -i "$s" -f null - 2>&1)
            fr=$(grep -o 'frame= *[0-9]*' <<<"${log}" | tail -n1 | tr -dc 0-9)
            rt=$(grep -o 'rtime=[0-9.]*' <<<"${log}" | tail -n1 | cut -d= -f2)
            fps=$(awk -v f="${fr:-0}" -v r="${rt:-0}" 'BEGIN{ if (r>0) printf "%.2f", f/r; else print 0 }')
            echo "$(basename "$s"),$([ "$th" = 0 ] && nproc || echo 1),${r},${fr},${rt},${fps}" >> "${OUT}/host_sw.csv"
        done
    done
done
echo "wrote ${OUT}/host_sw.csv"
