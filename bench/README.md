# Benchmark suite: ZCU102 H.264 decoder

This suite measures what the accelerator delivers on the board (throughput, latency, jitter, real-time behaviour, power and energy) and what it costs in silicon (timing, area, estimated power). It also measures the decode engine on its own with the cycle-accurate model. Every number in the generated report traces back to a script in this directory and to a raw file in a result bundle.

```
bench/
├── run_host.sh                 one-shot host pipeline (corpus → impl → SW baseline → cycle model → report)
├── corpus/
│   ├── gen_corpus.sh           builds the stream corpus (x264, Baseline envelope) + manifest + ffmpeg framemd5
│   ├── validate_stream.py      decoder-envelope gate (own SPS/PPS/slice parse); every stream must pass
│   └── fetch_derf.sh           optional Xiph derf 1080p sources
├── board/                      ── runs ON THE ZCU102 ──
│   ├── run_bench.sh            runner, cases B00–B08
│   ├── lib/{common,tests}.sh
│   ├── tools/h264_bench.c      static aarch64 probe: timed decode + INA226 power sampler
│   └── pack_bench.sh           host: builds tools, stages kit + corpus → bench/build/zcu102_h264_bench.tar.gz
├── host/
│   ├── impl_metrics.tcl        Vivado: timing / Fmax / area per block / power estimate from post_route.dcp
│   ├── run_impl_metrics.sh
│   ├── sim_cycles.sh           Verilator cycles per frame + bit-exact check vs ffmpeg
│   └── sw_baseline_host.sh     ffmpeg/libavcodec on the host CPU
├── analysis/analyze.py         board tarball + host results → report.md, summary.json, tables/, fig/
└── results/                    host results and generated reports (board tarballs are kept out of git)
```

## Quick start

**Host:**
```bash
bench/run_host.sh                       # corpus, Vivado metrics, SW baseline, cycle model, report
bench/board/pack_bench.sh               # → bench/build/zcu102_h264_bench.tar.gz (~220 MB)
scp bench/build/zcu102_h264_bench.tar.gz root@<zcu102>:/root/
```

**ZCU102 (as root, HDMI monitor on J34):**
```bash
cd /root && tar xzf zcu102_h264_bench.tar.gz && cd zcu102_h264_bench
sudo ./run_bench.sh            # full run: ~30–40 min (REPS=5, 5 min soak)
sudo ./run_bench.sh --quick    # ~6 min subset
```
If the PL isn't loaded, the runner calls the deploy kit's `01_load_overlay.sh`. It retries HDMI bring-up up to 3 times, because the first bring-up after a PL reprogram is known to fail. The run ends with `bench_report_<UTC>.tar.gz`.

**Back on the host:**
```bash
scp root@<zcu102>:/root/zcu102_h264_bench/bench_report_*.tar.gz bench/results/
python3 bench/analysis/analyze.py bench/results/bench_report_<UTC>.tar.gz
# → bench/results/report/report.md (+ summary.json, tables/*.csv, fig/*.png)
```

Board-side safety (a lesson from the RCA work): the probe never writes unbounded logs to the SD card. Frame CSVs hold one row per frame, and power CSVs are capped (`--power-max-samples`). The vid_out GPIO sampler writes events to `/dev/null` and keeps only summary counters. All statistics are computed on the host.

## What is measured, and how

### Board cases (`run_bench.sh`)

| case | what | how |
|---|---|---|
| B00 | environment & provenance | kernel, cmdline, cpufreq, bitstream and binary sha256, overlays, INA226/AMS sensor inventory, register dump |
| B01 | sanity gate | HDMI live + VTC ≈ 60 Hz, then `real_odyssey_15f` must decode 15/15 with zero faults; otherwise the run stops (reprogram the PL) |
| B02 | power baselines | 10 s at 20 Hz: (a) live source, decoder idle; (b) internal TPG, decoder bypassed |
| B03 | throughput / latency / jitter | every corpus stream: 1 warm-up + `REPS` timed repetitions; per-frame commit times; INA226 at 50 Hz during each run |
| B04 | steady-state decode power | `power_film_long` (1200 frames, ~25 s of decode) × 3 at 50 Hz |
| B05 | paced real-time | stock `h264_player_hw` with SPS-VUI pacing at 24 / 30 / 60 fps: late frames, achieved fps, vid_out underflows, lock losses |
| B06 | soak | back-to-back decodes for `--soak-min` minutes: drift, temperature, fault-free operation |
| B07 | software baseline on the same SoC | ffmpeg (libavcodec) on the Cortex-A53, 1 and 4 threads, with power (skipped if ffmpeg is not installed) |
| B08 | closing checks | kernel log scan, final registers and sensors |

### The timed window (`h264_bench decode`)

1. The stream is staged into the u-dma-buf **before** the window starts. SEI, AUD and filler NALs are stripped exactly as in `h264_player_hw`, and the 10-byte tail framing is appended. The uncached copy takes seconds for large files, and a decoder benchmark must not include it.
2. Decoder soft reset, counter clear and DMA reset (the same HAL calls as the player).
3. **t = 0 is the write of `MM2S_LENGTH`.** The whole stream goes in one DMA transfer.
4. The probe polls `FRAME_COUNTER` (diag reg 0x30) every 20 µs and timestamps each increment with `CLOCK_MONOTONIC`. The run is PASS only if the expected frame count is reached with `global_status` fault bits = 0 and no DMA error.
   It stops with `why=` one of: `complete`; `stalled` (DMA finished, no new frame for `--idle-s`); `fault` (no new frame for `--idle-s` while `global_status` shows a fault domain or the frame-barrier watchdog. The DMA is then back-pressured and would never finish); `dma_error`; or `timeout` (`--timeout-s`, default 120 s).
5. A sampler thread reads all INA226 `in_power2_raw` channels during the run. Only samples between the first and the last frame commit form the "decode window" average.

Definitions used in the report:

- **fps (system throughput)** = N / t_N, where t_N is the commit time of the last frame relative to DMA start. It includes first-frame latency, so it is the end-to-end number a user sees.
- **steady fps** = (N−1) / (t_N − t_1). It excludes the first frame and is used for the level-capacity verdict.
- **first-frame latency** = t_1: from DMA start until frame 1 is committed to the DPB, covering SPS/PPS parse and one full frame of decode.
- **interval percentiles** p50/p95/p99/max of t_k − t_(k−1), pooled over all repetitions. The worst interval gives the minimum instantaneous fps.
- **95 % CI**: Student-t over the per-repetition fps values (n = REPS); **CV** = stdev / mean of those values.
- **MB/s** = fps × 8160 (1080p is 120 × 68 MBs, coded as 1088 lines).
- **Mbit/s@30** = stream bits per frame × 30. It is the bitrate the same stream would have played at 30 fps, and it puts every stream on one axis against the Level MaxBR.

### Display coupling: system throughput vs engine capacity

The decoder is coupled to the HDMI display path. The VTC vsync generates tokens for the DPB, and in v5.2 a DPB slot is reused only after the display path has finished with it. Two consequences follow:

- On the board, **system throughput never exceeds the 60 Hz refresh**. A stream whose steady interval sits on 16.67 ms is display-bound (marked **DB**). Its engine capacity is at least 60 fps, but the board cannot show how much more. Earlier RCA runs already showed this: syn02/03/05/07 decoded at 59–60 fps.
- The same holds in the cycle model. `tb_verilator_pub.cpp` pulses vsync every 10,000 cycles, but the slot hand-off still waits for the display scan, so light streams commit at a fixed ~3.34 M-cycle floor (~59.8 fps at 200 MHz). The report marks these with ≥. Only streams above the floor (heavy CAVLC or MC load) measure the engine itself.

The report therefore gives three numbers per stream: board system fps, cycle-model fps (engine-only where it binds), and the display-bound flag. The v5.0 sign-off's "56 fps" is a cycle-model number. The board numbers here are what the system delivers.

### Capacity vs H.264 levels

Annex A, Table A-1 (Baseline): Level 4 / 4.1 MaxMBPS = 245,760 MB/s (1080p ≈ 30.1 fps), MaxBR 20 / 50 Mbit/s. Level 4.2 = 522,240 MB/s (1080p = 64 fps), MaxBR 50 Mbit/s. A level counts as **sustained** when every corpus stream whose bitrate at 30 fps is within that level's MaxBR reaches the level's MaxMBPS in steady state. Two caveats:

- Because of the 60 Hz display coupling, Level 4.2 (64 fps at 1080p) cannot be reached on this system however fast the engine is. The report shows the margin to it.
- Level conformance also covers syntax this decoder doesn't implement (multiple slices, FMO/ASO). The verdict concerns throughput only.

### Power and energy

- ZCU102 has 18 INA226 monitors behind a PCA9548 mux (UG1182): channel 0 carries the PS rails, channel 1 the PL rails. The probe records each sensor's I²C bus, address, mux channel and bus voltage. The analysis maps (channel, address) to a rail name and cross-checks the nominal voltage. Mismatches are grouped as `UNVERIFIED` instead of being guessed.
- Groups: **PL** = VCCINT + VCCBRAM + VCCAUX; **PL-DDR** = VCC1V2 (PL DDR4, where the DPB lives); **PL-GT** = MGTAVCC + MGTAVTT (HDMI transceivers); **PS**, **PS-DDR**, **BOARD** (3V3, VADJ).
- **Dynamic decode power** = decode-window average − idle-live baseline. Both are measured with the same bitstream and HDMI running, so static, clocking and display power cancel out.
- **Energy per frame** = power / fps (mJ). **Energy per MB** = mJ per frame / 8160 (nJ/MB). The report gives both PL-dynamic and PL-total.
- The probe busy-polls one A53 core at 20 µs, which adds PS power only. That is one reason PL and PS are reported separately.
- INA226 averaging: the kernel driver's default conversion time sets the effective bandwidth (tens of ms). Use ≥ 1 s decode windows for power. B04 runs about 25 s.

### Host-side metrics

- **Timing**: `report_timing_summary` on the routed checkpoint of the deployed bitstream (provenance: sha256 of the run's `.bit` against the deployed one). Per-clock WNS/TNS/WHS and failing endpoints come from `clock_summary.csv`. **Fmax estimate** = 1 / (T − WNS) of the worst path. That is the frequency this placement would close at, not a re-implementation result. Logic-level distribution comes from `report_design_analysis`.
- **Area**: `report_utilization -cells` per decoder block (Vivado's own site accounting: a LUT6_2 counts as 1 LUT, a DSP48E2 as 1 DSP), plus the flat totals.
- **Power estimate**: vectorless `report_power` at Vivado defaults, plus a toggle-rate sensitivity sweep. It is labelled an estimate and placed next to the INA226 measurement. `impl_metrics.tcl` also accepts a SAIF file (`<dcp> <out> <file.saif> <strip_path>`) for activity-annotated estimation. An RTL-level SAIF can be produced from the full-chip XSim bench (`verif/tests/p2_tb`) with `open_saif` / `log_saif` over a window of a few macroblock rows. This step is optional and not automated here.
- **Cycle model**: `sim_cycles.sh` builds Verilator from the current `hw/rtl` + `hw/vivado/ip_repo` and simulates the first N frames of each stream. It reports cycles per frame and checks each frame's MD5 against ffmpeg's decode. The memory model is ideal, so treat its numbers as an upper bound.
- **Software reference**: libavcodec on the host CPU (1 thread and all threads, median of 3) and, from B07, on the A53 cluster with power.

## Corpus

`gen_corpus.sh` builds every stream inside the decoder's envelope, and `validate_stream.py` checks each one: profile_idc 66, CAVLC, max_num_ref_frames ≤ 1, I/P slices only, exactly one slice per picture, 1920×1080, no FMO / weighted prediction / redundant pictures, staged size ≤ 32 MiB u-dma-buf.

| set | streams | purpose |
|---|---|---|
| qp | `qp{12..44}_hard_gop30` | constant-QP ladder on hard content (zooming fractal + grain), ~1–150 Mbit/s@30: throughput vs bitrate, finds where CAVLC binds |
| gop | `film_allI / gop30 / gop300` | GOP structure on film content: intra-only vs P-dominant |
| stress | `stress_p8x8_qpel_qp20`, `stress_static_skip` | MC-heavy inside the envelope (P_8x8 with 8x8 sub-blocks, quarter-pel, wide search), best case (P_Skip only) |
| probe | `probe_subpart_p4x4_qp20`, `probe_intra_noise_qp10` | legal Baseline streams the decoder rejects: sub-8x8 partitions (CAVLC fault 1, by design D1) and extreme coefficient density (CAVLC fault 6 in sim). Board run only with `--include-probes` (case B09, last, with a recovery check after each probe) |
| real | `real_odyssey_60f/15f`, `real_rw1..4` | repository clips already verified bit-exact against JM 19.1 in simulation |
| rt | `rt_film_{24,30,60}fps` | 600-frame film streams with VUI timing for paced playback |
| power | `power_film_long` | 1200 frames for steady-state power |
| derf | `derf_*` | Xiph derf 1080p sequences (crowd_run, park_joy, ...), when fetched |

Streams outside the envelope can hang the decoder, which costs a PL reprogram (multi-slice: F12; see also the envelope findings below). The packager re-validates the whole corpus, and the probe refuses multi-slice input itself.

## First board run (2026-12-05, `bench_report_20261205_040303Z`)

The full suite ran with probes: 31 PASS / 3 FAIL, and both B09 probes faulted and recovered
cleanly. Results are in `../reports/benchmark/report.md`. The raw result bundles under `bench/results/` are not included in this repository.
- **Model validation:** over the simulated frames the board matches the cycle model within ~1 %.
  The slow frames late in the film clips were re-simulated and match within 0–6 %
  (`results/host/sim_segments/`). The exception is the synthetic qp20 P-frames, where the board is
  ~17–20 % slower.
- **The 3 FAILs are B05 paced playback.** The check requires zero late frames and zero vid_out
  underflows.
  - Late frames: 24 fps had 10 (max 16 ms), 30 fps had 66 (max 21 ms), all in the dense scene.
    60 fps cannot be met (48.8 fps).
  - Each run also logged exactly one vid_out underflow and one lock loss: ~27 ms underflow and
    ~94 ms unlocked per run. Their timing within the run isn't recorded. They are most likely
    the decoder reset at stream start, but this is not verified.

## Envelope findings (cycle model, 2026-12-05)

The suite's stress streams found two ways a legal Baseline stream stops the decoder.
The design was not changed; both are reported here.

**F18: a coded slice larger than 2 MiB is truncated.** `hw/rtl/h264_decoder_top.v:552`
latches `slice_size_bytes = 32'd2097152` for every slice. The CAVLC bit reader stops fetching
input after that many bytes and then shifts in zeros, so the next coefficient token decodes
as `level_prefix` overflow: CAVLC fault 6 (`FAULT_LEVEL_PREFIX_OVERFLOW`), or the frame-barrier
watchdog fires (fault 15). Either way the frame never commits. Isolation sweep (`bench/results/host/isolate/`, 1-frame all-I_4x4 noise pictures,
`gen.sh`):

| picture | coded bytes | result |
|---|---:|---|
| `n60_qp28` | 1,283,989 | committed, bit-exact, faults 0 |
| `n60_qp22` | 1,735,140 | committed, bit-exact, faults 0 |
| `n20_qp10` | 1,945,576 | committed, bit-exact, faults 0 |
| — limit — | 2,097,152 | |
| `n60_qp16` | 2,227,876 | no frame; stalled at input byte 2,099,262, fault 15 (frame-barrier watchdog) |
| `n40_qp10` | 2,485,337 | CAVLC fault 6, no frame; stalled at input byte 2,099,275 |
| `n60_qp10` | 2,876,528 | CAVLC fault 6, no frame |
| `stress_intra_noise_qp10` (retired, `isolate/retired_stress/`) | 2,875,810 / picture | CAVLC fault 6, no frame; stalled at input byte 2,099,323 |

All three logged stalls stopped at the same input offset, 2,099,262–2,099,323 bytes, which
is 2,097,152 plus the ~2 KB NAL→CAVLC FIFO. Their write-back positions were very
different (2.88 / 2.59 / 2.23 MB). The deciding comparison uses identical noise
content (`n60_*`): 1.28 MB and 1.73 MB pass, 2.23 MB fails. So the stall follows the input
byte count, not the picture content. Which fault latches depends on where the truncation
falls. Mid-picture, the zero-filled bits decode as a `level_prefix` overflow (fault 6). Near
the end of the picture, the slice runs dry and the frame-barrier watchdog fires (fault 15, F12 hardening).

How much this matters: H.264 Annex A (A.3.1, MinCR = 4 for Levels 4–4.2) limits a
conformant picture to 384 × MaxMBPS × Δt / MinCR bytes. That is 1.67 MB at 30 fps for
Level 4.2 and 0.79 MB for Level 4/4.1, and 0.78 MB for the first access unit. **A
conformant Level 4–4.2 stream therefore stays below the limit at every frame rate ≥ 24 fps
(Level 4.2) or ≥ 11.2 fps (Level 4/4.1).** Only out-of-level streams (e.g. the `qp12` rung's
IDR pictures are close) or Level 5+ streams can exceed it. The `probe_intra_noise_qp10`
stream (~2.9 MB per picture, 690 Mb/s at 30 fps) exceeds it on purpose.

**Sub-8x8 inter partitions are rejected by design (decision D1).** `sub_mb_type` 1–3
(8x4 / 4x8 / 4x4) raises CAVLC fault 1 (`FAULT_UNSUPPORTED_SUBMB`) on the first such MB.
P_8x8 with 8x8 sub-blocks decodes bit-exact (`stress_p8x8_qpel_qp20`). x264 enables sub-8x8
partitions (`analyse` flag 0x20) from `--preset slower` upward, so content encoded with
`slower`/`veryslow`/`placebo` is outside the envelope; `medium` and `slow` are inside it. `probe_subpart_p4x4_qp20` exercises the rejection.

Both probe streams are in the `probe` set. The board runs them only with
`--include-probes` (case B09): last, one rep, each followed by a recovery decode of the
sanity clip, with an abort if the decoder does not recover.

## Known limits of the methodology

- **Engine capacity above 60 fps** is not observable on the board or in the cycle model for light content (display coupling, see above). Measuring it would need a VTC reprogrammed to a faster refresh, or a testbench with the display hand-off decoupled. Neither is done here, because both change the system under test.
- **Bit-exactness on the board** is not checked frame by frame: the DPB lives in PL DDR4, which the PS cannot read in this design. Bit-exactness comes from the cycle model (and the JM 19.1 sign-offs), and the board checks frame count and fault status.
- **Conformance coverage**: the ITU-T H.264.1 Baseline conformance bitstreams are mostly CIF/QCIF or multi-slice, so the decoder (fixed at 1080p, single slice) can decode almost none of them. Run `validate_stream.py` over a local copy for the coverage table. This is a scope limit of the decoder, not of the suite.
