#!/usr/bin/env python3
"""Frame-by-frame comparison of a decoder YUV dump against a reference decode.

usage: yuv_compare.py <dut.yuv> <ref.yuv> [--w 1920 --h 1080] [--csv out.csv]

Per frame it reports PSNR(Y/U/V), mean chroma, a GREEN flag (chroma collapsed
toward 0 => renders green through the BT.709 CSC), a horizontal CHROMA SHIFT
estimate (DUT chroma best matches reference shifted by N chroma pixels =>
"colour split left/right"), and the first/count of mismatching macroblocks per plane.
"""
import argparse
import sys

import numpy as np


def psnr(a, b):
    mse = np.mean((a.astype(np.int32) - b.astype(np.int32)) ** 2)
    return 99.0 if mse == 0 else 10 * np.log10(255.0 ** 2 / mse)


def mb_mismatch(a, b, blk):
    h, w = a.shape
    d = (a != b).reshape(h // blk, blk, w // blk, blk).any(axis=(1, 3))
    idx = np.flatnonzero(d.ravel())
    return int(idx.size), (int(idx[0]) if idx.size else -1)


def best_shift(dut, ref, rng=24):
    """Horizontal shift s minimising |dut[:, x] - ref[:, x - s]| (chroma pixels)."""
    best, best_err = 0, None
    w = dut.shape[1]
    for s in range(-rng, rng + 1):
        if s >= 0:
            e = np.mean(np.abs(dut[:, s:].astype(np.int32) - ref[:, : w - s]))
        else:
            e = np.mean(np.abs(dut[:, : w + s].astype(np.int32) - ref[:, -s:]))
        if best_err is None or e < best_err:
            best, best_err = s, e
    e0 = np.mean(np.abs(dut.astype(np.int32) - ref))
    return best, float(best_err), float(e0)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("dut")
    ap.add_argument("ref")
    ap.add_argument("--w", type=int, default=1920)
    ap.add_argument("--h", type=int, default=1080)
    ap.add_argument("--csv")
    a = ap.parse_args()
    W, H = a.w, a.h
    fs = W * H * 3 // 2
    dut = np.memmap(a.dut, dtype=np.uint8, mode="r")
    ref = np.memmap(a.ref, dtype=np.uint8, mode="r")
    n = min(dut.size // fs, ref.size // fs)
    print(f"frames: dut={dut.size // fs} ref={ref.size // fs} compared={n}")
    hdr = ("frame,psnr_y,psnr_u,psnr_v,mean_u_dut,mean_u_ref,mean_v_dut,mean_v_ref,green,"
           "chroma_shift_px,shift_err,noshift_err,bad_mb_y,first_bad_mb_y,bad_mb_c,first_bad_mb_c,exact")
    rows = [hdr]
    worst = []
    nexact = ngreen = nshift = 0
    for i in range(n):
        o = i * fs
        Yd = dut[o:o + W * H].reshape(H, W)
        Yr = ref[o:o + W * H].reshape(H, W)
        Ud = dut[o + W * H:o + W * H * 5 // 4].reshape(H // 2, W // 2)
        Ur = ref[o + W * H:o + W * H * 5 // 4].reshape(H // 2, W // 2)
        Vd = dut[o + W * H * 5 // 4:o + fs].reshape(H // 2, W // 2)
        Vr = ref[o + W * H * 5 // 4:o + fs].reshape(H // 2, W // 2)
        py, pu, pv = psnr(Yd, Yr), psnr(Ud, Ur), psnr(Vd, Vr)
        mud, mur, mvd, mvr = Ud.mean(), Ur.mean(), Vd.mean(), Vr.mean()
        green = int((mud < mur - 40 and mvd < mvr - 40) or (mud < 40 and mvd < 40 and mur > 60))
        exact = int(py == 99 and pu == 99 and pv == 99)
        sh, se, s0 = (0, 0.0, 0.0)
        if not exact and pu < 35:
            sh, se, s0 = best_shift(Ud, Ur)
            if sh != 0 and se < 0.5 * s0:
                nshift += 1
            else:
                sh = 0
        hh = (H // 16) * 16
        by, fy = mb_mismatch(Yd[:hh], Yr[:hh], 16)
        bc, fc = mb_mismatch(np.maximum(Ud[:hh // 2] != Ur[:hh // 2], Vd[:hh // 2] != Vr[:hh // 2]).astype(np.uint8),
                             np.zeros_like(Ud[:hh // 2]), 8)
        nexact += exact
        ngreen += green
        rows.append(f"{i},{py:.2f},{pu:.2f},{pv:.2f},{mud:.1f},{mur:.1f},{mvd:.1f},{mvr:.1f},{green},"
                    f"{sh},{se:.2f},{s0:.2f},{by},{fy},{bc},{fc},{exact}")
        if not exact:
            worst.append((min(py, pu, pv), i, py, pu, pv, green, sh, by, fy, bc, fc))
    if a.csv:
        with open(a.csv, "w") as f:
            f.write("\n".join(rows) + "\n")
    print(f"bit-exact frames: {nexact}/{n}   green-flagged: {ngreen}   chroma-shift frames: {nshift}")
    if worst:
        print("first mismatching frame:", min(w[1] for w in worst))
        print("worst frames (frame: psnrY/U/V green shift badMB_Y(first) badMB_C(first)):")
        for w in sorted(worst)[:15]:
            mbw = 120
            fy = f"{w[7]}({w[8]}=x{w[8] % mbw},y{w[8] // mbw})" if w[8] >= 0 else "0"
            fc = f"{w[9]}({w[10]}=x{w[10] % mbw},y{w[10] // mbw})" if w[10] >= 0 else "0"
            print(f"  f{w[1]:4d}: {w[2]:5.1f}/{w[3]:5.1f}/{w[4]:5.1f} green={w[5]} shift={w[6]:+d} Y:{fy} C:{fc}")
    return 0 if nexact == n and n > 0 else 1


if __name__ == "__main__":
    sys.exit(main())
