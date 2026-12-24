#!/usr/bin/env bash
# =============================================================================
# bench/corpus/gen_corpus.sh -- build the benchmark stream corpus (host side)
#
# Every stream is 1920x1080 4:2:0, H.264 Baseline / CAVLC, 1 reference frame,
# one slice per picture, I+P only -- the decoder's supported envelope -- and is
# gated by validate_stream.py. Streams are capped so the staged size fits the
# 32 MiB u-dma-buf (the encoder re-runs with fewer frames when needed).
#
#   bench/corpus/gen_corpus.sh [--quick] [--only <set>] [--sources DIR]
#
# Sets (manifest column `set`):
#   qp     constant-QP ladder on hard synthetic content -> throughput vs bitrate
#   gop    GOP structure on film content (all-I / GOP 30 / GOP 300)
#   stress engine heavy/best cases inside the envelope (MC-heavy P_8x8 qpel random
#          motion, P_Skip-only static)
#   probe  legal Baseline streams the decoder rejects (sub-8x8 partitions, extreme
#          coefficient density): board-run only with --include-probes
#   real   JM-verified clips already in the repo (copied, not re-encoded)
#   rt     same film content tagged 24/30/60 fps in the VUI for paced real-time runs
#   power  one long (~600-1200 frame) clip for steady-state power
#   derf   Xiph derf 1080p sequences, only if their .y4m files are in --sources
#          (fetch with bench/corpus/fetch_derf.sh)
#
# Output: bench/corpus/streams/*.264, *.framemd5 (ffmpeg reference decode),
#         bench/corpus/streams/manifest.csv
# =============================================================================
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO="$(cd "${HERE}/../.." && pwd)"
OUT="${HERE}/streams"
SRC="${HERE}/sources"
QUICK=0 ONLY=""
while [ $# -gt 0 ]; do
    case "$1" in
        --quick) QUICK=1 ;;
        --only) ONLY="$2"; shift ;;
        --sources) SRC="$2"; shift ;;
        -h|--help) sed -n 2,26p "$0"; exit 0 ;;
        *) echo "unknown option $1"; exit 2 ;;
    esac
    shift
done
mkdir -p "${OUT}" "${OUT}/.tmp"
TMP="${OUT}/.tmp"
LIMIT=$(( 32 * 1024 * 1024 - 64 * 1024 ))   # leave headroom under the 32 MiB DMA buffer
MANI="${OUT}/manifest.csv"
[ -f "${MANI}" ] && [ -z "${ONLY}" ] && rm -f "${MANI}"
[ -f "${MANI}" ] || echo "file,set,frames,idr,bytes,vui_fps,mbps_at_fps,qp,gop,content,purpose,sha256" > "${MANI}"

command -v ffmpeg >/dev/null || { echo "ffmpeg not found"; exit 1; }
ffmpeg -hide_banner -h encoder=libx264 >/dev/null 2>&1 || { echo "ffmpeg lacks libx264"; exit 1; }

want() { [ -z "${ONLY}" ] || [ "${ONLY}" = "$1" ]; }

# Baseline envelope of the PL decoder. keyint/qp/fps/partitions are per stream.
X264_BASE="ref=1:bframes=0:cabac=0:8x8dct=0:weightp=0:slices=1:aud=0:scenecut=0:open-gop=0:repeat-headers=1"

# encode <name> <set> <qp|crf:N> <keyint> <fps> <frames> <content> <purpose> <x264 extra> -- <ffmpeg input args...>
encode() {
    local name="$1" set="$2" rc="$3" gop="$4" fps="$5" frames="$6" content="$7" purpose="$8" extra="$9"
    shift 9; [ "${1:-}" = "--" ] && shift
    local f="${OUT}/${name}.264" rcargs qpcol
    case "${rc}" in
        crf:*) rcargs=(-crf "${rc#crf:}"); qpcol="crf${rc#crf:}" ;;
        *)     rcargs=(-qp "${rc}");       qpcol="${rc}" ;;
    esac
    local n="${frames}" try=0
    while :; do
        ffmpeg -hide_banner -loglevel error -y "$@" -frames:v "${n}" \
            -vf "scale=1920:1080:flags=lanczos,format=yuv420p" -r "${fps}" \
            -c:v libx264 -profile:v baseline -level:v 4.2 -preset slow -threads 8 \
            "${rcargs[@]}" -g "${gop}" -keyint_min "${gop}" \
            -x264-params "${X264_BASE}:keyint=${gop}:min-keyint=${gop}${extra:+:${extra}}" \
            -bsf:v h264_metadata=aud=remove -f h264 "${f}"
        local sz; sz=$(stat -c %s "${f}")
        if [ "${sz}" -le "${LIMIT}" ] || [ "${try}" -ge 4 ]; then break; fi
        n=$(( n * LIMIT * 9 / (sz * 10) )); [ "${n}" -lt 2 ] && n=2
        try=$(( try + 1 ))
        echo "  ${name}: ${sz} B > limit, re-encoding with ${n} frames"
    done
    finish "${name}" "${set}" "${qpcol}" "${gop}" "${content}" "${purpose}"
}

# validate, reference-decode, add to the manifest
finish() {
    local name="$1" set="$2" qp="$3" gop="$4" content="$5" purpose="$6"
    local f="${OUT}/${name}.264"
    local j; j=$(python3 "${HERE}/validate_stream.py" --json "${f}")
    local pass; pass=$(python3 -c 'import json,sys; print(json.load(sys.stdin)[0]["pass"])' <<<"${j}")
    if [ "${pass}" != "True" ] && [ "${set}" = probe ]; then
        echo "  probe ${name} is outside the envelope as intended: $(python3 -c 'import json,sys; print(json.load(sys.stdin)[0]["errors"])' <<<"${j}")"
    elif [ "${pass}" != "True" ]; then
        echo "  REJECT ${name}: $(python3 -c 'import json,sys; print(json.load(sys.stdin)[0]["errors"])' <<<"${j}")"
        mv "${f}" "${TMP}/${name}.rejected.264"
        return 0
    fi
    ffmpeg -hide_banner -loglevel error -y -i "${f}" -f framemd5 -pix_fmt yuv420p "${OUT}/${name}.framemd5"
    # replace (not duplicate) the row when a set is regenerated with --only
    awk -F, -v f="${name}.264" '$1 != f' "${MANI}" > "${MANI}.tmp" && mv "${MANI}.tmp" "${MANI}"
    python3 - "${j}" "${set}" "${qp}" "${gop}" "${content}" "${purpose}" "$(sha256sum "${f}" | cut -d' ' -f1)" >> "${MANI}" <<'EOF'
import json, sys
r = json.loads(sys.argv[1])[0]
fps = r["vui_fps"] or ""
mb = "%.3f" % r["mbps_at_vui_fps"] if r["mbps_at_vui_fps"] else ""
print(",".join(str(x) for x in [r["file"], sys.argv[2], r["frames"], r["idr"], r["bytes"],
      ("%.3f" % fps) if fps else "", mb, sys.argv[3], sys.argv[4], sys.argv[5], sys.argv[6], sys.argv[7]]))
EOF
    printf '  %-34s %4s frames %9s B  %s\n' "${name}.264" "$(python3 -c 'import json,sys; print(json.load(sys.stdin)[0]["frames"])' <<<"${j}")" "$(stat -c %s "${f}")" "${purpose}"
}

copy_existing() { # copy_existing <src.264> <name> <set> <content> <purpose>
    [ -f "$1" ] || { echo "  skip $2 (missing $1)"; return 0; }
    cp "$1" "${OUT}/$2.264"
    finish "$2" "$3" "-" "-" "$4" "$5"
}

# ---------------------------------------------------------------- sources ----
# "film": the JM-verified Odyssey clip decoded once to raw video (24 fps, 60 f)
FILM="${TMP}/film_60f.yuv"
if [ ! -s "${FILM}" ]; then
    ffmpeg -hide_banner -loglevel error -y -i "${REPO}/verif/tests/realworld_clips/odyssey_real_60f_1080p.264" \
        -f rawvideo -pix_fmt yuv420p "${FILM}"
fi
FILM_IN=(-f rawvideo -pix_fmt yuv420p -s 1920x1080 -r 24 -i "${FILM}")
# looped film, re-timed (not resampled) to the target rate so no frames are duplicated
film_loop() { FILM_LOOP=(-stream_loop -1 -f rawvideo -pix_fmt yuv420p -s 1920x1080 -r "$1" -i "${FILM}"); }
film_loop 24
# "hard": zooming fractal (detail everywhere, global motion) + temporal grain
HARD_IN=(-f lavfi -i "mandelbrot=s=1920x1080:r=30:maxiter=1024,noise=alls=10:allf=t+u")
# "motion": random-direction moving test card + grain, for MC-bound P frames
MOTION_IN=(-f lavfi -i "testsrc2=s=1920x1080:r=30,rotate=a='0.15*sin(2*PI*t/3)':ow=1920:oh=1080,noise=alls=2:allf=t")
# "noise": spatial+temporal noise, worst case for CAVLC (coefficients everywhere)
NOISE_IN=(-f lavfi -i "color=c=gray:s=1920x1080:r=30,noise=alls=60:allf=t+u")
# "static": SMPTE bars, every P MB is P_Skip after the IDR
STATIC_IN=(-f lavfi -i "smptehdbars=s=1920x1080:r=30")

N_QP=$(( QUICK ? 20 : 60 ))
N_LONG=$(( QUICK ? 240 : 1200 ))

# -------------------------------------------------------------------- sets ----
if want qp; then
    echo "[qp] constant-QP ladder, hard content, GOP 30"
    for qp in 12 16 20 24 28 32 36 40 44; do
        encode "qp${qp}_hard_gop30" qp "${qp}" 30 30 "${N_QP}" hard "QP ladder: throughput vs bitrate" "" -- "${HARD_IN[@]}"
    done
fi

if want gop; then
    echo "[gop] GOP structure, film content, CRF 23"
    encode film_allI_crf23   gop crf:23 1   24 60 film "all-intra (no MC)" "" -- "${FILM_IN[@]}"
    encode film_gop30_crf23  gop crf:23 30  24 60 film "IPPP GOP 30" "" -- "${FILM_IN[@]}"
    film_loop 24
    encode film_gop300_crf23 gop crf:23 300 24 240 film "IPPP GOP 300 (P-dominant)" "" -- "${FILM_LOOP[@]}"
fi

if want stress; then
    echo "[stress] engine worst / best cases"
    encode stress_p8x8_qpel_qp20 stress 20 300 30 "$(( QUICK ? 30 : 120 ))" motion \
        "MC-heavy within the envelope: P_8x8 (8x8 sub-blocks only), quarter-pel, wide search" \
        "partitions=p8x8,i4x4:subme=9:me=umh:merange=48:no-fast-pskip=1:deadzone-inter=0" -- "${MOTION_IN[@]}"
    encode stress_static_skip stress 26 300 30 "$(( QUICK ? 60 : 300 ))" static \
        "best case: P_Skip-only (display-bound ceiling)" "" -- "${STATIC_IN[@]}"
fi

if want probe; then
    # Envelope probes: streams that are legal H.264 Baseline but that the decoder rejects
    # (CAVLC fault, decoder stalls). NOT part of the throughput matrix; the board runs
    # them only with --include-probes, last, with a health check after each.
    echo "[probe] envelope probes (expected to fault)"
    encode probe_subpart_p4x4_qp20 probe 20 300 30 "$(( QUICK ? 10 : 30 ))" motion \
        "sub-8x8 partitions (8x4/4x8/4x4): rejected by design decision D1 -> CAVLC fault 1" \
        "partitions=p8x8,p4x4,i4x4:subme=9:me=umh:merange=48:no-fast-pskip=1:deadzone-inter=0" -- "${MOTION_IN[@]}"
    encode probe_intra_noise_qp10 probe 10 1 30 "$(( QUICK ? 2 : 4 ))" noise \
        "~2.9 MB coded pictures (all I_4x4, QP10, noise): above the 2 MiB slice-size limit (F18) -> CAVLC fault 6" \
        "partitions=i4x4:no-dct-decimate=1:deadzone-intra=0" -- "${NOISE_IN[@]}"
fi

if want real; then
    echo "[real] JM-verified repository clips"
    copy_existing "${REPO}/verif/tests/realworld_clips/odyssey_real_60f_1080p.264" real_odyssey_60f real film "x264 film, JM 19.1 bit-exact in sim"
    copy_existing "${REPO}/verif/tests/realworld_clips/odyssey_real_15f_1080p.264" real_odyssey_15f real film "x264 film, JM golden sha (deploy kit)"
    for c in rw1_motion_default_x264 rw2_heavy_detail_qp16 rw3_idr_scenecut_qp38 rw4_smooth_gradients_vbr; do
        copy_existing "${REPO}/verif/tests/realworld_clips/${c}.264" "real_${c}" real synthetic "realworld robustness clip"
    done
fi

if want rt; then
    echo "[rt] paced real-time streams (same film, VUI fps 24/30/60)"
    for fps in 24 30 60; do
        film_loop "${fps}"
        encode "rt_film_${fps}fps" rt crf:23 30 "${fps}" "$(( QUICK ? 120 : 600 ))" film \
            "paced real-time at ${fps} fps" "fps=${fps}" -- "${FILM_LOOP[@]}"
    done
fi

if want power; then
    echo "[power] long clip for steady-state power"
    film_loop 30
    encode power_film_long power crf:26 30 30 "${N_LONG}" film "steady-state decode power window" "" -- "${FILM_LOOP[@]}"
fi

if want derf; then
    found=0
    for y in "${SRC}"/*.y4m; do
        [ -f "$y" ] || continue
        found=1
        b=$(basename "$y" .y4m)
        echo "[derf] ${b}"
        encode "derf_${b}_crf23" derf crf:23 30 30 "$(( QUICK ? 30 : 120 ))" "derf:${b}" "Xiph derf sequence" "" -- -i "$y"
    done
    [ "${found}" = 1 ] || echo "[derf] no .y4m in ${SRC} (run bench/corpus/fetch_derf.sh); skipped"
fi

{
    echo "# generated $(date -u +%Y-%m-%dT%H:%M:%SZ) by bench/corpus/gen_corpus.sh"
    echo "# $(ffmpeg -hide_banner -version | head -1)"
} > "${OUT}/GENERATOR.txt"
echo "corpus: ${OUT} ($(ls "${OUT}"/*.264 2>/dev/null | wc -l) streams, $(du -sh "${OUT}" | cut -f1))"
