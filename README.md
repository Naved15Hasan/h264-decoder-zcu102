# H.264 decoder for the ZCU102

A 1080p H.264 Constrained Baseline decoder in the programmable logic of an AMD Zynq
UltraScale+ ZCU102 (`xczu9eg-ffvb1156-2-e`). It reads an Annex B stream from PS memory,
decodes into three frame buffers in PL DDR4 and scans out at 1080p60 over the board's
HDMI port (DVI signalling). Linux on the PS loads the stream, starts a DMA and monitors the decoder.

## Results (v5.2)

| | |
|---|---|
| Core clock | 200 MHz, post-route WNS +0.062 ns, TNS 0 |
| Whole design | 148,200 LUT, 191,311 FF, 380 BRAM tiles, 206 DSP |
| Decoder only | 117,742 LUT, 148,754 FF, 335 BRAM tiles, 196 DSP |
| Measured decode rate, film clips | 35.6 fps lowest, 44.7 fps median |
| Measured decode rate, all test streams | 9.4 fps (152 Mbit/s) to 59.8 fps |

Bit-exactness was shown in RTL simulation, not on the board. All 29 v5.2 frames
simulated in Verilator for the benchmark report matched the FFmpeg decode. Streams outside the
supported limits do not decode; see the envelope findings in
[bench/README.md](bench/README.md). On the board, the benchmark checks frame counts and fault flags only.

The 1080p60 figure is the display output. Decoding does not hold 60 fps on every stream,
and paced playback at 24, 30 and 60 fps had late frames on dense scenes. Full numbers are in
[reports/benchmark/report.md](reports/benchmark/report.md), and the method is in
[bench/README.md](bench/README.md). Some paths in the report refer to the development tree.

**Supported:** Baseline CAVLC, I and P slices, one reference frame, one slice per frame,
1920x1080, inter partitions down to 8x8. **Not supported:** CABAC, B slices, multiple slices
or reference frames, partitions below 8x8, other resolutions.

## Layout

```text
hw/hls/<ip>/        nine Vitis HLS blocks: src, tb, scripts/run_hls.tcl
hw/rtl/             decoder top, neighbour storage, scheduling, colour conversion
hw/video_out/       HDMI integration: DVI/HDMI output RTL, testbenches, standalone build
hw/vivado/          constraints, block design and bitstream scripts, IP manifest
sw/board_deploy_kit/src/   Linux player, register/DMA layer, HDMI bring-up tool
sw/linux_overlay/   device-tree overlays
verif/tests/rtl_unit/   unit tests for neighbour storage and intra mode derivation
verif/tests/realworld_verilator/, verif/board_rca_suite/   full decoder in Verilator
verif/tests/p2_tb/, verif/tests/tb_full_h264_to_tmds.sv    full decoder in XSim
verif/tests/gates/  checks called by the build scripts
bench/              board and simulation benchmark scripts
reports/            timing excerpt, utilisation, route status, benchmark
```

## Simulate

### Tests that need nothing extra

HDMI output, with Icarus Verilog:

```bash
make -C hw/video_out/wip_hdmi_tx/sim/vtiming
make -C hw/video_out/wip_hdmi_tx/sim/link
```

RTL unit tests, with Icarus Verilog:

```bash
python3 verif/tests/rtl_unit/run_mv_storage_verification.py
python3 verif/tests/rtl_unit/run_intra_verification.py
```

HLS C simulation, with Vitis HLS 2024.1 on the path. `IP_HLS_MODE` can be `csim`, `syn`,
`cosim`, `export` or `all`:

```bash
IP_HLS_MODE=csim vitis_hls -f hw/hls/recon/scripts/run_hls.tcl
```

The `nal`, `intrapred` and `recon` testbenches run as they are.

### Tests that need external data

Test streams, JM reference traces and the Verilog exported by Vitis HLS are not included.

| Test | Needs |
|---|---|
| HLS C simulation of the other six blocks | streams and JM traces under `verif/`; they stop with a missing-file error without them |
| `verif/board_rca_suite/host/sim_crosscheck.sh <stream.264> [frames]` | exported Verilog, a stream, Verilator, FFmpeg |
| `bench/host/sim_cycles.sh` | exported Verilog, Verilator, FFmpeg, the corpus from `bench/corpus/gen_corpus.sh` (its film and `real_*` streams need source clips in `verif/tests/realworld_clips/`) |
| `verif/tests/p2_tb/run.sh <stream.264> [frames]` | exported Verilog, a stream, Vivado 2024.1 |
| `verif/tests/run_full_h264_to_tmds.sh` | exported Verilog, Vivado 2024.1, `verif/tests/streams/stream1.264` and its JM decode `verif/jm_verif/golden_traces/stream1_jm.yuv` |
| `bench/board/run_bench.sh` | a ZCU102 and the bundle from `bench/board/pack_bench.sh`, which needs the built player, bitstream and overlays |

`p2_tb` feeds the whole stream before it exits, so use a stream cut to the frames you want.

Put the exported Verilog in place as described under Build. The Verilator scripts also read
ROM images from their run folder and stop if two mode tables are missing. The full decoder
does not use the tables' contents, so the ones written by `run_intra_verification.py` will do.
Run that test first, then link the files once:

```bash
cd verif/tests/realworld_verilator
ln -sf ../../../hw/vivado/ip_repo/*/verilog/*.dat ../rtl_unit/parsed_*.hex .
```

## Build

Set `XILINX_VIVADO` by sourcing the Vivado 2024.1 `settings64.sh`. The Verilog exported by
Vitis HLS is generated and not included:

1. Run each HLS script with `IP_HLS_MODE=export`. It writes an IP zip to `hw/vivado/ip_repo/<ip>/`.
2. Put the Verilog and `.dat` files from each export in `hw/vivado/ip_repo/<ip>/verilog/`.
3. The build stops if those files differ from `hw/vivado/ip_repo/ip_manifest_clean.sha256`,
   which describes the v5.2 export. After a fresh export, review the differences and
   regenerate the manifest with `sha256sum`.
4. Run `vivado -mode batch -source hw/vivado/scripts/build_full_system_bd.tcl`, then
   `vivado -mode batch -source hw/vivado/scripts/run_bitstream.tcl`.

This build has not been rerun from this repository. The player also needs the
[u-dma-buf](https://github.com/ikwzm/udmabuf) kernel module.

## Third-party code

See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). Some CAVLC and transform tables come
from the JM reference software, and the HDMI bring-up tool contains code ported from AMD drivers. No licence has been chosen for the rest of this code yet.

## Development

AI tools were used in the development of this project.
