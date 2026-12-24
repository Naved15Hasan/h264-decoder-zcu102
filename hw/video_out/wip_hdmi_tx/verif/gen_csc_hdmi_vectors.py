#!/usr/bin/env python3
"""
Generate 1080p (1920x1080) binary stimulus & golden RGB888 expectation vectors
from real decoded H.264 Stream 1 YUV420p output (`stream1_jm.yuv`) using the
exact Q10 BT.709 integer arithmetic implemented in `csc_ycbcr444_to_rgb888.v`.
"""
import argparse
import numpy as np
import os
from pathlib import Path


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument(
        "--yuv",
        default=str(Path(__file__).resolve().parents[4] / "verif/jm_verif/golden_traces/stream1_jm.yuv"),
    )
    ap.add_argument(
        "--out-dir",
        default=str(Path(__file__).resolve().parent / "vectors"),
    )
    ap.add_argument("--width", type=int, default=1920)
    ap.add_argument("--height", type=int, default=1080)
    args = ap.parse_args()

    os.makedirs(args.out_dir, exist_ok=True)
    w, h = args.width, args.height
    y_sz = w * h
    uv_sz = (w // 2) * (h // 2)

    with open(args.yuv, "rb") as f:
        raw = f.read(y_sz + 2 * uv_sz)
    assert len(raw) == y_sz + 2 * uv_sz, f"Unexpected YUV size: {len(raw)}"

    y = np.frombuffer(raw[:y_sz], dtype=np.uint8).reshape((h, w))
    u_sub = np.frombuffer(raw[y_sz : y_sz + uv_sz], dtype=np.uint8).reshape((h // 2, w // 2))
    v_sub = np.frombuffer(raw[y_sz + uv_sz :], dtype=np.uint8).reshape((h // 2, w // 2))

    # Nearest-neighbor / 2x2 replication 4:2:0 -> 4:4:4
    u = np.repeat(np.repeat(u_sub, 2, axis=0), 2, axis=1)
    v = np.repeat(np.repeat(v_sub, 2, axis=0), 2, axis=1)

    # Exact Q10 BT.709 fixed-point equations matching csc_ycbcr444_to_rgb888.v
    dy = y.astype(np.int32) - 16
    du = u.astype(np.int32) - 128
    dv = v.astype(np.int32) - 128

    r = np.clip((1192 * dy + 1836 * dv + 512) >> 10, 0, 255).astype(np.uint8)
    g = np.clip((1192 * dy - 218 * du - 546 * dv + 512) >> 10, 0, 255).astype(np.uint8)
    b = np.clip((1192 * dy + 2163 * du + 512) >> 10, 0, 255).astype(np.uint8)

    # Pack 3 bytes per pixel for fast SV $fread:
    # - yuv444: [0]=Y, [1]=U, [2]=V  -> {V, U, Y} in s_axis_tdata[23:0]
    # - rgb888: [0]=R, [1]=G, [2]=B  -> {R, G, B} in m_axis_tdata[23:0]
    yuv444 = np.stack([y, u, v], axis=-1).reshape(-1, 3)
    rgb888 = np.stack([r, g, b], axis=-1).reshape(-1, 3)

    yuv_out_path = os.path.join(args.out_dir, "stream1_ycbcr444_1080p.bin")
    rgb_out_path = os.path.join(args.out_dir, "stream1_exp_rgb888_1080p.bin")
    yuv444.tofile(yuv_out_path)
    rgb888.tofile(rgb_out_path)

    print(f"Generated {yuv_out_path} ({os.path.getsize(yuv_out_path)} bytes)")
    print(f"Generated {rgb_out_path} ({os.path.getsize(rgb_out_path)} bytes)")
    print(f"Sample pixel (0,0): YUV=({y[0,0]},{u[0,0]},{v[0,0]}) -> RGB=({r[0,0]},{g[0,0]},{b[0,0]})")
    print(f"Sample pixel (960,540): YUV=({y[540,960]},{u[540,960]},{v[540,960]}) -> RGB=({r[540,960]},{g[540,960]},{b[540,960]})")


if __name__ == "__main__":
    main()
