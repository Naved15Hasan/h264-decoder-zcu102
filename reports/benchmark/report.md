# ZCU102 H.264 decoder - benchmark report

- Board run: `20261205_040303Z` (zynqmp), options `quick:0 reps:5 soak_min:5 only:all skip_sw:0 probes:1`
- Bitstream sha256 `6d47dedeea9c5b55`, bench bundle `zcu102_h264_bench v1.0` @ `fa47e46-dirty`
- Board checks: 31 PASS / 3 FAIL

Methodology, definitions and how to reproduce every number: [bench/README.md](../../bench/README.md).

## 1. Headline

| Metric | Value |
|---|---|
| System throughput, film content (min / median over clips) | 35.6 / 44.7 fps |
| System throughput, all streams (min / max) | 9.4 / 59.8 fps |
| Worst stream | qp12_hard_gop30: 9.4 fps at 152 Mbit/s@30 |
| First-frame latency (DMA start -> frame 1 committed), median | 17.8 ms |
| Streams whose steady rate sits on the 60 Hz vsync (display-bound) | 13 of 24 |
| Highest H.264 level sustained in real time on the corpus (Table A-1 MaxMBPS) | Level 4.1 (1080p, Baseline) |
| Dynamic PL power while decoding (decode - idle, PL rails) | 231 mW |
| Energy per frame, PL dynamic / PL total | 4.66 / 76.43 mJ |
| Energy per macroblock, PL dynamic | 571.2 nJ/MB |
| Decoder core clock / post-route WNS / Fmax estimate | 200 MHz / +0.062 ns / 202.5 MHz |
| Decoder area (post-route) | 117742 LUT, 148754 FF, 335 BRAM tiles, 196 DSP |
| Bit-exact frames vs ffmpeg reference (Verilator, current RTL) | 29 / 29 |

## 2. Throughput, latency and jitter (board, B03)

Per stream: 5 timed repetitions after a warm-up. fps = frames / (last commit - DMA start); steady = (N-1)/(t_N - t_1). Interval percentiles pool all frames of all repetitions. **DB** = steady period on the 60 Hz vsync, so the engine is at least that fast (see section 4).

| stream | set | frames | Mbit/s@30 | fps (95% CI) | steady fps | CV % | first frame ms | interval p50/p95/p99/max ms | MB/s | DB | engine fps (sim) |
|---|---|---:|---:|---:|---:|---:|---:|---|---:|:-:|---:|
| film_allI_crf23 | gop | 60 | 18.8 | 35.56 ± 0.00 | 35.46 | 0.00 | 23.5 | 19.9 / 45.7 / 49.7 / 49.8 | 290130 |  | 53.2 |
| film_gop300_crf23 | gop | 240 | 9.2 | 45.07 ± 0.00 | 45.03 | 0.00 | 17.5 | 16.8 / 32.7 / 60.2 / 60.2 | 367771 | ✓ | – |
| film_gop30_crf23 | gop | 60 | 9.4 | 44.70 ± 0.00 | 44.54 | 0.01 | 17.6 | 16.9 / 32.7 / 60.2 / 60.2 | 364770 | ✓ | 59.8 |
| power_film_long | power | 1200 | 6.2 | 49.65 ± 0.00 | 49.64 | 0.00 | 16.7 | 16.8 / 27.1 / 48.8 / 48.9 | 405115 | ✓ | – |
| qp12_hard_gop30 | qp | 47 | 151.7 | 9.42 ± 0.00 | 9.46 | 0.02 | 125.5 | 105.4 / 106.1 / 126.8 / 126.8 | 76900 |  | 9.7 |
| qp16_hard_gop30 | qp | 60 | 72.3 | 15.22 ± 0.00 | 15.35 | 0.01 | 99.1 | 64.7 / 66.6 / 100.7 / 100.7 | 124205 |  | 16.8 |
| qp20_hard_gop30 | qp | 60 | 25.9 | 42.70 ± 0.00 | 43.98 | 0.01 | 63.7 | 22.1 / 23.2 / 66.2 / 66.3 | 348463 |  | 59.7 |
| qp24_hard_gop30 | qp | 60 | 16.6 | 51.50 ± 0.01 | 51.83 | 0.01 | 26.8 | 19.2 / 19.9 / 30.6 / 30.7 | 420232 |  | 59.8 |
| qp28_hard_gop30 | qp | 60 | 11.9 | 55.54 ± 0.00 | 55.69 | 0.00 | 20.9 | 17.9 / 19.1 / 23.0 / 23.0 | 453229 |  | 59.8 |
| qp32_hard_gop30 | qp | 60 | 8.2 | 57.33 ± 0.01 | 57.42 | 0.01 | 19.1 | 17.2 / 18.9 / 20.5 / 20.5 | 467852 |  | – |
| qp36_hard_gop30 | qp | 60 | 5.0 | 59.14 ± 0.00 | 59.18 | 0.00 | 17.6 | 16.8 / 17.4 / 18.7 / 18.7 | 482582 | ✓ | – |
| qp40_hard_gop30 | qp | 60 | 2.5 | 59.70 ± 0.01 | 59.70 | 0.01 | 16.7 | 16.7 / 16.9 / 17.1 / 17.1 | 487136 | ✓ | – |
| qp44_hard_gop30 | qp | 60 | 1.3 | 59.79 ± 0.00 | 59.80 | 0.00 | 16.7 | 16.7 / 16.8 / 16.8 / 16.8 | 487921 | ✓ | 59.8 |
| real_odyssey_15f | real | 15 | 11.6 | 42.29 ± 0.01 | 42.09 | 0.02 | 22.1 | 16.9 / 62.1 / 62.1 / 62.1 | 345090 | ✓ | – |
| real_odyssey_60f | real | 60 | 11.4 | 41.47 ± 0.00 | 41.32 | 0.01 | 19.1 | 17.3 / 37.0 / 73.9 / 74.0 | 338379 |  | 59.8 |
| real_rw1_motion_default_x264 | real | 10 | 6.4 | 57.81 ± 0.02 | 58.10 | 0.03 | 18.1 | 17.2 / 17.3 / 17.4 / 17.4 | 471734 |  | – |
| real_rw2_heavy_detail_qp16 | real | 8 | 16.5 | 49.46 ± 0.05 | 55.12 | 0.09 | 34.8 | 18.2 / 19.2 / 19.2 / 19.2 | 403558 |  | – |
| real_rw3_idr_scenecut_qp38 | real | 12 | 0.4 | 59.77 ± 0.02 | 59.77 | 0.02 | 16.8 | 16.7 / 16.8 / 16.8 / 16.8 | 487694 | ✓ | – |
| real_rw4_smooth_gradients_vbr | real | 10 | 1.1 | 59.71 ± 0.01 | 59.71 | 0.02 | 16.7 | 16.7 / 16.8 / 16.8 / 16.8 | 487255 | ✓ | – |
| rt_film_24fps | rt | 600 | 9.4 | 44.61 ± 0.00 | 44.60 | 0.00 | 17.5 | 16.9 / 32.7 / 60.2 / 60.3 | 364050 | ✓ | – |
| rt_film_30fps | rt | 600 | 8.7 | 45.66 ± 0.00 | 45.65 | 0.00 | 17.1 | 16.8 / 31.4 / 57.4 / 57.5 | 372623 | ✓ | – |
| rt_film_60fps | rt | 600 | 6.6 | 48.84 ± 0.00 | 48.83 | 0.00 | 16.8 | 16.8 / 27.9 / 50.3 / 50.4 | 398547 | ✓ | 59.8 |
| stress_p8x8_qpel_qp20 | stress | 120 | 17.2 | 44.85 ± 0.00 | 44.83 | 0.00 | 20.9 | 22.5 / 23.2 / 23.3 / 23.4 | 365974 |  | – |
| stress_static_skip | stress | 300 | 0.0 | 59.79 ± 0.01 | 59.79 | 0.01 | 16.7 | 16.7 / 16.8 / 16.8 / 16.8 | 487850 | ✓ | 59.8 |

![Throughput vs bitrate](fig/throughput_vs_bitrate.png)

![Interval distribution](fig/interval_cdf.png)

![Interval trace](fig/interval_trace.png)

## 3. Capacity against H.264 Annex A levels (Table A-1)

A level is sustained when, on every corpus stream whose bitrate (played at 30 fps) is within the level's MaxBR, the measured steady-state macroblock rate reaches the level's MaxMBPS. 1080p = 8160 MB/frame.

| Level | MaxMBPS (MB/s) | = 1080p fps | MaxBR (Mbit/s) | worst eligible stream | measured MB/s | verdict |
|---|---:|---:|---:|---|---:|---|
| 4 | 245760 | 30.1 | 20 | film_allI_crf23 | 289326 | sustained |
| 4.1 | 245760 | 30.1 | 50 | film_allI_crf23 | 289326 | sustained |
| 4.2 | 522240 | 64.0 | 50 | film_allI_crf23 | 289326 | not sustained (55%) |
| 5 | 589824 | 72.3 | 135 | qp16_hard_gop30 | 125282 | not sustained (21%) |
| 5.1 | 983040 | 120.5 | 240 | qp12_hard_gop30 | 77207 | not sustained (8%) |

## 4. Decode engine capacity (cycle-accurate model) vs system throughput

The Verilator model runs the current RTL with an ideal AXI memory and a vsync every 50 us, so it measures the decode engine alone at 200 MHz. On the board, DPB slot reuse waits for the 60 Hz scan-out, which caps system throughput at 60 fps, and real DDR4 (shared with display reads) adds latency the model doesn't have.

**Display-scan floor.** The smallest steady period across streams is 3344293 cycles (16.72 ms, 59.80 fps at 200 MHz). Streams that sit on it (marked ≥) are limited by the slot hand-off to the display path, not by decoding, so their engine capacity is only bounded from below. Only streams above the floor measure the engine itself.

**Coverage.** The model decodes only the first frames of each stream (column *sim frames*); the board decodes the whole clip. *board fps, same frames* is the board's steady rate over exactly the simulated frames (2..N), so it is the like-for-like comparison; *board fps, whole clip* also includes later, possibly denser content.

| stream | sim frames | frame-1 cycles | steady cycles/frame | engine fps @200 MHz (mean / worst) | bit-exact | board fps, same frames | board fps, whole clip |
|---|---:|---:|---:|---:|---:|---:|---:|
| film_allI_crf23 | 3 | 4700345 | 3756992 | 53.2 / 53.0 | 3/3 | 53.2 | 35.6 |
| film_gop30_crf23 | 3 | 3504367 | 3344320 | ≥ 59.8 / ≥ 59.8 | 3/3 | 59.8 | 44.7 |
| qp12_hard_gop30 | 2 | 25131658 | 20588317 | 9.7 / 9.7 | 2/2 | 9.7 | 9.4 |
| qp16_hard_gop30 | 2 | 19821871 | 11916959 | 16.8 / 16.8 | 2/2 | 16.8 | 15.2 |
| qp20_hard_gop30 | 2 | 12735008 | 3347331 | ≥ 59.7 / ≥ 59.7 | 2/2 | 49.7 | 42.7 |
| qp24_hard_gop30 | 2 | 5365086 | 3344293 | ≥ 59.8 / ≥ 59.8 | 2/2 | 59.1 | 51.5 |
| qp28_hard_gop30 | 3 | 4175989 | 3344306 | ≥ 59.8 / ≥ 59.8 | 3/3 | 59.9 | 55.5 |
| qp44_hard_gop30 | 3 | 3344858 | 3344306 | ≥ 59.8 / ≥ 59.8 | 3/3 | 59.8 | 59.8 |
| real_odyssey_60f | 3 | 3820816 | 3344320 | ≥ 59.8 / ≥ 59.8 | 3/3 | 59.9 | 41.5 |
| rt_film_60fps | 3 | 3344865 | 3344320 | ≥ 59.8 / ≥ 59.8 | 3/3 | 59.9 | 48.8 |
| stress_static_skip | 3 | 3344858 | 3344306 | ≥ 59.8 / ≥ 59.8 | 3/3 | 59.8 | 59.8 |

## 5. Paced real-time playback (B05)

Stock `h264_player_hw` pacing from the SPS VUI; `rca_probe` counts v_axi4s_vid_out underflows and lock losses.

| stream | target fps | achieved fps | frames | late frames | max late ms | vid_out underflows | lock losses | rc |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| rt_film_24fps.264 | 24.000 | 23.980 | 600 | 10 | 16.0 | 1 | 1 | 0 |
| rt_film_30fps.264 | 30.000 | 29.973 | 600 | 66 | 21.1 | 1 | 1 | 0 |
| rt_film_60fps.264 | 60.000 | 48.794 | 600 | 561 | 2276.0 | 1 | 1 | 0 |

## 6. Power and energy (measured, INA226)

Rails are identified by PMBus mux channel and I2C address (UG1182), cross-checked against the reported bus voltage. PL = VCCINT+VCCBRAM+VCCAUX, PL-DDR = VCC1V2 (PL DDR4), PL-GT = MGTAVCC+MGTAVTT (HDMI transceivers). Dynamic decode power = decode window average minus the idle-live baseline (same bitstream, HDMI running, no stream).

![power](fig/power_by_state.png)

| state / stream | total mW | PL mW | PL-DDR mW | PL-GT mW | PS mW | dyn PL mW | fps | mJ/frame (PL dyn) | nJ/MB (PL dyn) |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| idle_live | 5160 | 2838 | 262 | 462 | 1547 | | | | |
| tpg | 5158 | 2838 | 263 | 462 | 1545 | | | | |
| film_allI_crf23 | 5321 | 2921 | 287 | 462 | 1600 | 108 | 35.6 | 3.05 | 373.6 |
| film_gop300_crf23 | 5436 | 2986 | 336 | 462 | 1601 | 222 | 45.1 | 4.93 | 604.1 |
| film_gop30_crf23 | 5430 | 2982 | 335 | 462 | 1601 | 217 | 44.7 | 4.86 | 595.8 |
| power_film_long | 5450 | 2991 | 340 | 462 | 1605 | 232 | 49.6 | 4.66 | 571.7 |
| qp12_hard_gop30 | 5301 | 2899 | 287 | 462 | 1602 | 86 | 9.4 | 9.17 | 1123.5 |
| qp16_hard_gop30 | 5365 | 2938 | 311 | 462 | 1602 | 150 | 15.2 | 9.85 | 1206.6 |
| qp20_hard_gop30 | 5462 | 3003 | 343 | 462 | 1603 | 246 | 42.7 | 5.76 | 705.6 |
| qp24_hard_gop30 | 5467 | 3002 | 348 | 462 | 1604 | 250 | 51.5 | 4.85 | 594.3 |
| qp28_hard_gop30 | 5464 | 3001 | 347 | 462 | 1604 | 248 | 55.5 | 4.46 | 547.1 |
| qp32_hard_gop30 | 5463 | 3001 | 347 | 462 | 1602 | 249 | 57.3 | 4.34 | 531.3 |
| qp36_hard_gop30 | 5455 | 2996 | 346 | 462 | 1600 | 242 | 59.1 | 4.10 | 501.9 |
| qp40_hard_gop30 | 5451 | 2989 | 346 | 462 | 1604 | 235 | 59.7 | 3.94 | 483.0 |
| qp44_hard_gop30 | 5439 | 2982 | 345 | 462 | 1600 | 227 | 59.8 | 3.80 | 465.1 |
| real_odyssey_15f | 5401 | 2962 | 323 | 462 | 1603 | 185 | 42.3 | 4.38 | 536.5 |
| real_odyssey_60f | 5427 | 2980 | 332 | 462 | 1603 | 212 | 41.5 | 5.11 | 625.8 |
| real_rw1_motion_default_x264 | 5416 | 2965 | 336 | 462 | 1602 | 201 | 57.8 | 3.47 | 425.1 |
| real_rw2_heavy_detail_qp16 | 5446 | 2984 | 343 | 462 | 1606 | 227 | 49.5 | 4.59 | 562.2 |
| real_rw3_idr_scenecut_qp38 | 5393 | 2952 | 332 | 462 | 1596 | 184 | 59.8 | 3.08 | 377.9 |
| real_rw4_smooth_gradients_vbr | 5418 | 2963 | 338 | 462 | 1604 | 201 | 59.7 | 3.37 | 413.3 |
| rt_film_24fps | 5437 | 2986 | 335 | 462 | 1604 | 220 | 44.6 | 4.94 | 605.5 |
| rt_film_30fps | 5440 | 2987 | 336 | 462 | 1604 | 223 | 45.7 | 4.89 | 598.9 |
| rt_film_60fps | 5446 | 2990 | 339 | 462 | 1604 | 229 | 48.8 | 4.69 | 574.8 |
| stress_p8x8_qpel_qp20 | 5444 | 2980 | 344 | 462 | 1607 | 224 | 44.8 | 5.00 | 612.8 |
| stress_static_skip | 5413 | 2955 | 349 | 462 | 1597 | 204 | 59.8 | 3.41 | 418.2 |
| power_film_long (B04) | 5450 | 2991 | 340 | 462 | 1607 | 231 | 49.6 | 4.66 | 571.2 |

<details><summary>Rail map used</summary>

| iio device | rail | group | voltage check |
|---|---|---|---|
| iio:device1 | VCCPSINTFP(ina226-u76) | PS | ok |
| iio:device2 | VCCINTLP(ina226-u77) | PS | ok |
| iio:device3 | VCCPSAUX(ina226-u78) | PS | ok |
| iio:device4 | VCCPSPLL(ina226-u87) | PS | ok |
| iio:device5 | MGTRAVCC(ina226-u85) | PS | ok |
| iio:device6 | MGTRAVTT(ina226-u86) | PS | ok |
| iio:device7 | VCCO_PSDDR_504(ina226-u93) | PS-DDR | ok |
| iio:device8 | VCCOPS(ina226-u88) | PS | ok |
| iio:device9 | VCCOPS3(ina226-u15) | PS | ok |
| iio:device10 | VCCPSDDRPLL(ina226-u92) | PS | ok |
| iio:device11 | VCCINT(ina226-u79) | PL | ok |
| iio:device12 | VCCBRAM(ina226-u81) | PL | ok |
| iio:device13 | VCCAUX(ina226-u80) | PL | ok |
| iio:device14 | VCC1V2(ina226-u84) | PL-DDR | ok |
| iio:device15 | VCC3V3(ina226-u16) | BOARD | ok |
| iio:device16 | VADJ_FMC(ina226-u65) | BOARD | ok |
| iio:device17 | MGTAVCC(ina226-u74) | PL-GT | ok |
| iio:device18 | MGTAVTT(ina226-u75) | PL-GT | ok |

</details>

## 7. Comparison with software decoding

Same streams, libavcodec (ffmpeg) to a null sink. The hardware number is the board system throughput (B03).

| stream | PL decoder fps | A53 1 thread | A53 4 threads | host 1 thread | host all threads | A53 4T power mW |
|---|---:|---:|---:|---:|---:|---:|
| film_allI_crf23 | 35.6 | – | – | 269 | 1091 | – |
| film_gop300_crf23 | 45.1 | – | – | 415 | 2069 | – |
| film_gop30_crf23 | 44.7 | 20.7 | 70.5 | 400 | 1034 | 5468 |
| power_film_long | 49.6 | – | – | 482 | 2878 | – |
| qp12_hard_gop30 | 9.4 | 8.5 | 30.1 | 102 | 610 | 5460 |
| qp16_hard_gop30 | 15.2 | – | – | 143 | 779 | – |
| qp20_hard_gop30 | 42.7 | – | – | 293 | 938 | – |
| qp24_hard_gop30 | 51.5 | – | – | 414 | 1000 | – |
| qp28_hard_gop30 | 55.5 | 24.7 | 80.2 | 488 | 1071 | 5440 |
| qp32_hard_gop30 | 57.3 | – | – | 561 | 1111 | – |
| qp36_hard_gop30 | 59.1 | – | – | 659 | 1111 | – |
| qp40_hard_gop30 | 59.7 | – | – | 769 | 1176 | – |
| qp44_hard_gop30 | 59.8 | – | – | 896 | 1200 | – |
| real_odyssey_15f | 42.3 | – | – | 341 | 429 | – |
| real_odyssey_60f | 41.5 | 19.2 | 66.7 | 368 | 1000 | 5448 |
| real_rw1_motion_default_x264 | 57.8 | – | – | 667 | 400 | – |
| real_rw2_heavy_detail_qp16 | 49.5 | – | – | 400 | 381 | – |
| real_rw3_idr_scenecut_qp38 | 59.8 | – | – | 857 | 414 | – |
| real_rw4_smooth_gradients_vbr | 59.7 | – | – | 714 | 435 | – |
| rt_film_24fps | 44.6 | – | – | 411 | 2344 | – |
| rt_film_30fps | 45.7 | – | – | 421 | 2419 | – |
| rt_film_60fps | 48.8 | – | – | 469 | 2597 | – |
| stress_p8x8_qpel_qp20 | 44.8 | 19.9 | 67.4 | 390 | 1250 | 5554 |
| stress_static_skip | 59.8 | – | – | 1734 | 3704 | – |

Host CPU: AMD Ryzen 9 7950X 16-Core Processor.


## 8. Implementation: timing, area, estimated power (Vivado 2024.1, post-route)

Source: `bench/results/host/impl_v5_2` produced by `bench/host/impl_metrics.tcl` from the routed checkpoint of the deployed bitstream.

| clock | period ns | WNS ns | TNS ns | WHS ns | failing ep | Fmax est. MHz |
|---|---:|---:|---:|---:|---:|---:|
| PS pl_clk0 (AXI-lite) | 10.000 | 4.596 | 0.000 | 0.022 | 0 | 185.05 |
| decoder core (clk_wiz out1) | 5.000 | 0.062 | 0.000 | 0.01 | 0 | 202.51 |
| MIG DDR4 ui | 3.332 | 0.282 | 0.000 | 0.011 | 0 | 327.87 |
| HDMI tx video | 6.734 | 4.684 | 0.000 | 0.039 | 0 | 487.80 |

Fmax estimate = 1 / (period - WNS) of the worst path; it is the clock the current placement would close at, not a re-implementation result.

Logic-level distribution of the 5000 worst core-clock paths: 0 lvl: 2, 1 lvl: 2, 2 lvl: 3408, 4 lvl: 1384, 9 lvl: 3, 12 lvl: 1, 13 lvl: 73, 14 lvl: 1, 18 lvl: 114, 19 lvl: 8

| resource | used | available | util % |
|---|---:|---:|---:|
| CLB LUT | 148200 | 274080 | 54.07 |
| CLB FF | 191311 | 548160 | 34.90 |
| BRAM tile | 380 | 912 | 41.67 |
| DSP48E2 | 206 | 2520 | 8.17 |

| block | CLB LUT | LUT as mem | FF | BRAM tile | DSP | CARRY8 |
|---|---:|---:|---:|---:|---:|---:|
| nal | 18684 | 1 | 17509 | 0 | 0 | 254 |
| cavlc | 19109 | 198 | 20375 | 4 | 0 | 332 |
| cavlc_iqit_fifo | 176 | 0 | 596 | 4.5 | 0 | 1 |
| iqit | 10837 | 763 | 6050 | 0 | 55 | 783 |
| intra_mode | 960 | 13 | 2269 | 0 | 0 | 0 |
| residual_buf | 824 | 0 | 2091 | 24 | 0 | 52 |
| intra_neighbor | 1692 | 0 | 280 | 6 | 0 | 100 |
| intrapred | 7083 | 132 | 6562 | 0 | 6 | 317 |
| motioncomp | 14478 | 949 | 16031 | 4 | 134 | 600 |
| recon | 5702 | 128 | 7346 | 80 | 0 | 96 |
| mv_neighbor | 6055 | 265 | 3088 | 6.5 | 0 | 88 |
| deblock | 19780 | 780 | 28966 | 86.5 | 0 | 472 |
| dpb_memsys | 8055 | 483 | 12900 | 28 | 0 | 101 |
| outfmt_display | 331 | 0 | 370 | 0 | 0 | 13 |
| decoder_total | 117742 | 3712 | 148754 | 335 | 196 | 3247 |
| csc | 130 | 0 | 97 | 0 | 7 | 12 |
| system_bd | 29895 | 3688 | 41718 | 45 | 3 | 270 |
| dbg_hub | 429 | 20 | 741 | 0 | 0 | 7 |

![area](fig/area_by_block.png)

**Estimated on-chip power (vectorless, Vivado defaults):** total 6.572 W, dynamic 5.775 W, device static 0.797 W, confidence Low. 
Sweeping the default toggle rate 5-30 % moves the total only between 6.563 and 6.593 W, i.e. the estimate is dominated by fixed blocks (PS8, GTH, MMCMs, MIG), not decoder activity.
 Use the INA226 measurement in section 6 as the reference; the estimate includes the PS, which the PL rail groups exclude.

## 9. Board checks

55 checks recorded, 3 FAIL.

| test | check | detail |
|---|---|---|
| B05_realtime | rt_24fps | rc=0 target=24.000 fps achieved=23.980 fps over 600 frames (24.979 s) | late frames=10 (max 16.0 ms) unf=1 lock_losses=1 |
| B05_realtime | rt_30fps | rc=0 target=30.000 fps achieved=29.973 fps over 600 frames (19.985 s) | late frames=66 (max 21.1 ms) unf=1 lock_losses=1 |
| B05_realtime | rt_60fps | rc=0 target=60.000 fps achieved=48.794 fps over 600 frames (12.276 s) | late frames=561 (max 2276.0 ms) unf=1 lock_losses=1 |

Soak: 12 runs, 12 passed, fps 49.64 ± 0.00 (first 49.64, last 49.65), temps at end in_temp1_remote_temp=37.7,in_temp2_pl_temp=36.2,in_temp0_ps_temp=37.2.

### Envelope probes (B09, opt-in)

Legal Baseline streams outside the decoder's envelope. The expected outcome is a flagged CAVLC fault (the decoder stops rather than producing wrong pixels) followed by a clean recovery on the sanity clip.

| check | result | detail |
|---|---|---|
| probe_subpart_p4x4_qp20 | INFO | frames=1/30 why=fault gstat=0x81 cavlc=1(39) |
| recovery_after_probe_subpart_p4x4_qp20 | PASS | soft reset recovered the decoder (15/15 frames) |
| probe_intra_noise_qp10 | INFO | frames=0/4 why=stalled gstat=0x81 cavlc=15(8) |
| recovery_after_probe_intra_noise_qp10 | PASS | soft reset recovered the decoder (15/15 frames) |

