#!/usr/bin/env bash
# Host-side packager for the board benchmark bundle.
#   bench/board/pack_bench.sh [--quick-corpus]
# Builds tools (h264_bench, rca_probe; static aarch64), stages a copy of the deploy
# kit (player, HDMI bring-up, bitstream, overlays, loader) and the validated corpus,
# and writes bench/build/zcu102_h264_bench.tar.gz (+ .sha256).
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO="$(cd "${HERE}/../.." && pwd)"
STAGE="${REPO}/bench/build/zcu102_h264_bench"
CORPUS="${REPO}/bench/corpus/streams"

echo "[1/6] tools: h264_bench + rca_probe (static aarch64)"
make -C "${HERE}/tools" -s all
make -C "${REPO}/verif/board_rca_suite/tools" -s

echo "[2/6] corpus"
if [ ! -s "${CORPUS}/manifest.csv" ]; then
    "${REPO}/bench/corpus/gen_corpus.sh" ${1:+--quick}
fi
# every stream except the opt-in probe set must (still) pass the decoder-envelope gate
mapfile -t GATED < <(awk -F, 'NR>1 && $2 != "probe" {print $1}' "${CORPUS}/manifest.csv" | sed "s|^|${CORPUS}/|")
python3 "${REPO}/bench/corpus/validate_stream.py" "${GATED[@]}" > /dev/null || {
    echo "corpus contains a stream outside the decoder envelope; rerun validate_stream.py for details"; exit 1; }

echo "[3/6] staging -> ${STAGE}"
rm -rf "${STAGE}" && mkdir -p "${STAGE}"/{lib,tools/bin,kit/bin,kit/firmware,streams}
cp "${HERE}/run_bench.sh" "${STAGE}/"
cp "${HERE}"/lib/*.sh "${STAGE}/lib/"
cp "${HERE}/tools/bin/h264_bench" "${REPO}/verif/board_rca_suite/tools/bin/rca_probe" "${STAGE}/tools/bin/"
cp -L "${REPO}/sw/board_deploy_kit/bin/h264_player_hw" "${REPO}/sw/board_deploy_kit/bin/zcu102_hdmi_bringup" "${STAGE}/kit/bin/"
cp -L "${REPO}"/sw/board_deploy_kit/firmware/* "${STAGE}/kit/firmware/"
cp -L "${REPO}/sw/board_deploy_kit/01_load_overlay.sh" "${STAGE}/kit/"
(cd "${STAGE}/kit" && sha256sum bin/* firmware/* > SHA256SUMS)    # 01_load_overlay.sh checks this
cp "${CORPUS}"/*.264 "${CORPUS}/manifest.csv" "${STAGE}/streams/"

echo "[4/6] version stamp"
{
  echo "suite=zcu102_h264_bench v1.0"
  echo "repo_head=$(git -C "${REPO}" rev-parse --short HEAD 2>/dev/null)$(git -C "${REPO}" diff --quiet HEAD -- bench sw hw 2>/dev/null || echo -dirty)"
  echo "packed_utc=$(date -u +%Y-%m-%dT%H:%M:%SZ)"
  echo "bitstream_sha256=$(sha256sum "${STAGE}/kit/firmware/h264_system_top.bit.bin" | cut -d' ' -f1)"
  echo "h264_bench_sha256=$(sha256sum "${STAGE}/tools/bin/h264_bench" | cut -d' ' -f1)"
  echo "corpus_streams=$(ls "${STAGE}"/streams/*.264 | wc -l)"
} > "${STAGE}/VERSION"

echo "[5/6] checksums"
(cd "${STAGE}" && find . -type f ! -name SHA256SUMS -print0 | sort -z | xargs -0 sha256sum > SHA256SUMS)

echo "[6/6] tarball"
OUTT="${REPO}/bench/build/zcu102_h264_bench.tar.gz"
tar -czf "${OUTT}" -C "${REPO}/bench/build" zcu102_h264_bench
(cd "$(dirname "${OUTT}")" && sha256sum "$(basename "${OUTT}")" > "$(basename "${OUTT}").sha256")
echo "bundle: ${OUTT} ($(du -h "${OUTT}" | cut -f1))"
