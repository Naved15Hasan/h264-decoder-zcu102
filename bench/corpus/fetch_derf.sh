#!/usr/bin/env bash
# Fetch Xiph "derf" 1080p test sequences (the classic SVT/EBU set) into
# bench/corpus/sources/ for gen_corpus.sh --only derf. Each file is 1-3 GB of raw
# YUV; nothing here is committed. Pass names to fetch a subset.
#   bench/corpus/fetch_derf.sh [crowd_run_1080p50 park_joy_1080p50 ...]
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
DST="${HERE}/sources"
BASE="https://media.xiph.org/video/derf/y4m"
mkdir -p "${DST}"
[ $# -gt 0 ] || set -- crowd_run_1080p50 park_joy_1080p50 ducks_take_off_1080p50 in_to_tree_1080p50 \
                      old_town_cross_1080p50 riverbed_1080p25 pedestrian_area_1080p25 rush_hour_1080p25
for n in "$@"; do
    f="${DST}/${n}.y4m"
    if [ -s "${f}" ]; then echo "have ${n}"; continue; fi
    echo "fetching ${n}"
    curl -fL --retry 3 -o "${f}.part" "${BASE}/${n}.y4m" && mv "${f}.part" "${f}"
done
ls -lh "${DST}"
