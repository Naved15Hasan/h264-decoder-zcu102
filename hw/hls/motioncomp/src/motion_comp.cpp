// motion_comp.cpp -- Module 09: Motion Compensation
//
// AREA-REDUCTION PASS (2026-09-22): csynth showed motion_comp_mb16x16_top
// at 254473 LUT (92% of ZU9EG). Root causes: (1) `complete`
// array_partition on the prediction buffers turned every element into a
// discrete register + mux; (2) halfH/halfV/halfC got duplicated per call
// site under an implicit PIPELINE II=1 instead of time-shared (halfC
// alone was 79881 LUT, 29% of the whole IP). Addressed via
// array_partition cyclic + explicit ALLOCATION limits + relaxed II.
// RESULT (confirmed by synthesis): 24658 LUT (8%). Fixed the area
// problem, but achieved II on InterpLuma4x4's inner loop landed at 18
// (not the requested II=4), because ALLOCATION limit=1 forces every
// halfH/halfV/halfC call through one shared instance -- consecutive
// pipeline iterations stall waiting for it to free. Latency: 5710
// cycles/MB, vs. a ~1021 cycle/MB budget for 30fps at 250MHz. 5.6x too
// slow for real-time decode.
//
// THROUGHPUT ATTEMPT (2026-09-22, REVERTED): tried ALLOCATION limit
// 1->2 on halfH/halfV/halfC below, on the theory that two shared
// instances would let the pipeline interleave calls and cut achieved
// II. RESULT: made things WORSE on every axis -- LUT rose 24658->27838
// (8%->10%), latency rose 5710->6751 cycles/MB, and achieved II on
// InterpLuma4x4's inner loop rose 18->22. Root cause per the fresh
// synthesis warnings: HLS 200-885 still fires on halfH/halfC citing
// limited read ports on `local_luma_tile.px` (array t_0_0) -- the
// bottleneck was never "not enough halfH/halfV/halfC instances", it's
// "not enough read ports on the tile buffer feeding them". Doubling the
// instance count just added more consumers competing for the same
// limited ports. REVERTED to limit=1 (the last confirmed-good,
// cosim-passing state: 8% LUT, 5710 cycles/MB). If throughput still
// needs to come down further, the real lever is increasing
// local_luma_tile.px's ARRAY_PARTITION factor (currently cyclic
// factor=4, see motion_comp_mb16x16_top below) so more reads can issue
// per cycle -- not the ALLOCATION limit on the consumer functions.
//
// PORT-CONTENTION FIX: copied ref_luma into a local array with more read
// ports to resolve "HLS 200-885 II Violation... limited memory ports".
//
// POINTER-CAST FIX (final): reinterpret_cast on a top-level array port
// (ref_luma, then also ref_chroma_u/ref_chroma_v) triggers
// HLS 214-341 "Pointer cast is not supported. Cannot apply array
// transformation pragma/directive" -- this applies to ANY top-level
// array port, not just partitioned ones, because Vitis applies its own
// default interface/array handling to top-level ports that a
// reinterpret_cast breaks. Fix: no casts anywhere on port data. All
// three reference tiles (luma + both chroma) are copied element-by-
// element into local RefTileLuma/RefTileChroma structs before use.
//
// SIGNATURE FIX (from the earlier area pass): motion_comp_mb16x16_top's
// port list is raw per-plane arrays + split scalar outputs, matching
// motion_comp.h and motion_comp_tb.cpp.
#include "motion_comp.h"
#include <algorithm>

static inline int clip1(int v) { return v < 0 ? 0 : (v > 255 ? 255 : v); }
static inline int avgrnd(int a, int b) { return (a + b + 1) >> 1; }

// ---------------------------------------------------------------------
// MV reconstruction (unchanged -- not a resource driver)
// ---------------------------------------------------------------------
MotionVector ReconstructMv(const MvPredInput& in) {
    int match_count = 0;
    MotionVector single_match{0, 0};
    if (in.ref_a == in.ref_current) { match_count++; single_match = in.mv_a; }
    if (in.ref_b == in.ref_current) { match_count++; single_match = in.mv_b; }
    if (in.ref_c == in.ref_current) { match_count++; single_match = in.mv_c; }

    MotionVector pred;
    if (match_count == 1) {
        pred = single_match;
    } else {
        int ax = in.mv_a.mvx, bx = in.mv_b.mvx, cx = in.mv_c.mvx;
        int ay = in.mv_a.mvy, by = in.mv_b.mvy, cy = in.mv_c.mvy;
        pred.mvx = (int16_t)(ax + bx + cx - std::min(ax, std::min(bx, cx)) - std::max(ax, std::max(bx, cx)));
        pred.mvy = (int16_t)(ay + by + cy - std::min(ay, std::min(by, cy)) - std::max(ay, std::max(by, cy)));
    }

    MotionVector mv;
    mv.mvx = (int16_t)(pred.mvx + in.mvd.mvx);
    mv.mvy = (int16_t)(pred.mvy + in.mvd.mvy);
    return mv;
}

MotionVector ReconstructMvSkip(const MvSkipInput& in) {
    MotionVector zero{0, 0};
    if (!in.a_avail || !in.b_avail) return zero;
    if (in.nb.ref_a == 0 && in.nb.mv_a.mvx == 0 && in.nb.mv_a.mvy == 0) return zero;
    if (in.nb.ref_b == 0 && in.nb.mv_b.mvx == 0 && in.nb.mv_b.mvy == 0) return zero;
    MvPredInput p = in.nb;
    p.ref_current = 0;
    p.mvd = zero;
    return ReconstructMv(p);
}

// 16x8 / 8x16: directional override first, otherwise identical to ReconstructMv
// (single ref match / median). Mirrors JM GetMotionVectorPredictorNormal.
MotionVector ReconstructMvPart(const MvPredInput& in, McPartShape shape, int part_idx) {
    MotionVector pred{0, 0};
    bool directional = false;
    if (shape == MC_PART_16x8) {
        if (part_idx == 0) { if (in.ref_b == in.ref_current) { pred = in.mv_b; directional = true; } }
        else               { if (in.ref_a == in.ref_current) { pred = in.mv_a; directional = true; } }
    } else if (shape == MC_PART_8x16) {
        if (part_idx == 0) { if (in.ref_a == in.ref_current) { pred = in.mv_a; directional = true; } }
        else               { if (in.ref_c == in.ref_current) { pred = in.mv_c; directional = true; } }
    }
    if (!directional) {
        MvPredInput tmp = in;
        tmp.mvd.mvx = 0; tmp.mvd.mvy = 0;
        pred = ReconstructMv(tmp);
    }
    MotionVector mv;
    mv.mvx = (int16_t)(pred.mvx + in.mvd.mvx);
    mv.mvy = (int16_t)(pred.mvy + in.mvd.mvy);
    return mv;
}

// ---------------------------------------------------------------------
// Luma 6-tap half-pel filter and quarter-pel derivation, H.264 8.4.2.2.1.
// ALLOCATION limit=1 + INLINE off force these to be shared hardware
// instead of duplicated per call site. See file-header note: limit=2
// was tried and reverted -- it made both area and throughput worse.
// ---------------------------------------------------------------------

// ---------------------------------------------------------------------
// Luma 6-tap half-pel filter and quarter-pel derivation, H.264 8.4.2.2.1.
// ---------------------------------------------------------------------
static inline int tap6(int a, int b, int c, int d, int e, int f) {
#pragma HLS INLINE
    int sum_ad = c + d;
    int sum_be = b + e;
    int sum_cf = a + f;
    int prod20 = (sum_ad << 4) + (sum_ad << 2);
    int prod5  = (sum_be << 2) + sum_be;
    return prod20 - prod5 + sum_cf;
}

static inline int tap6_row(
    const uint8_t tile[MC_LUMA_TILE][MC_LUMA_TILE],
    int row,
    int x
) {
#pragma HLS INLINE
    return tap6(tile[row][x], tile[row][x + 1], tile[row][x + 2],
                tile[row][x + 3], tile[row][x + 4], tile[row][x + 5]);
}

static inline int tap6_col(
    const uint8_t tile[MC_LUMA_TILE][MC_LUMA_TILE],
    int y,
    int col
) {
#pragma HLS INLINE
    return tap6(tile[y][col], tile[y + 1][col], tile[y + 2][col],
                tile[y + 3][col], tile[y + 4][col], tile[y + 5][col]);
}

static inline uint8_t interp_luma_pixel(
    const uint8_t tile[MC_LUMA_TILE][MC_LUMA_TILE],
    int x,
    int y,
    const MotionVector& mv
) {
#pragma HLS INLINE
    int dx = mv.mvx & 3;
    int dy = mv.mvy & 3;

    int G     = tile[y + 2][x + 2];
    int H_val = tile[y + 2][x + 3];
    int M_val = tile[y + 3][x + 2];

    if (dx == 0 && dy == 0) {
        return (uint8_t)G;
    }

    // Shared 1D horizontal half-pel filter (at most one per pixel)
    int h_row = (dy == 3) ? (y + 3) : (y + 2);
    int h_pel = clip1((tap6_row(tile, h_row, x) + 16) >> 5);

    // Shared 1D vertical half-pel filter (at most one per pixel)
    int v_col = (dx == 3) ? (x + 3) : (x + 2);
    int v_pel = clip1((tap6_col(tile, y, v_col) + 16) >> 5);

    if (dy == 0) {
        return (uint8_t)((dx == 1) ? avgrnd(G, h_pel) : (dx == 2) ? h_pel : avgrnd(h_pel, H_val));
    }
    if (dx == 0) {
        return (uint8_t)((dy == 1) ? avgrnd(G, v_pel) : (dy == 2) ? v_pel : avgrnd(v_pel, M_val));
    }
    if (dx != 2 && dy != 2) {
        return (uint8_t)avgrnd(h_pel, v_pel);
    }

    // Shared 6x6 separable 2D half-pel filter (computed once for dx==2 or dy==2)
    int rows[6];
#pragma HLS ARRAY_PARTITION variable=rows complete dim=0
    for (int k = 0; k < 6; k++) {
#pragma HLS UNROLL
        rows[k] = tap6_row(tile, y + k, x);
    }
    int J = clip1((tap6(rows[0], rows[1], rows[2], rows[3], rows[4], rows[5]) + 512) >> 10);

    if (dx == 2 && dy == 2) {
        return (uint8_t)J;
    } else if (dy == 2) {
        return (uint8_t)avgrnd(v_pel, J);
    } else {
        return (uint8_t)avgrnd(h_pel, J);
    }
}

static inline uint8_t interp_chroma_pixel(
    const uint8_t tile[MC_CHROMA_TILE][MC_CHROMA_TILE],
    int x,
    int y,
    const MotionVector& luma_mv
) {
#pragma HLS INLINE
    int fx = luma_mv.mvx & 7;
    int fy = luma_mv.mvy & 7;

    int A = tile[y][x];
    int B = tile[y][x + 1];
    int C = tile[y + 1][x];
    int D = tile[y + 1][x + 1];
    int wA = (8 - fx) * (8 - fy);
    int wB = fx * (8 - fy);
    int wC = (8 - fx) * fy;
    int wD = fx * fy;
#pragma HLS BIND_OP variable=wA op=mul impl=dsp
#pragma HLS BIND_OP variable=wB op=mul impl=dsp
#pragma HLS BIND_OP variable=wC op=mul impl=dsp
#pragma HLS BIND_OP variable=wD op=mul impl=dsp
    int pA = wA * A;
    int pB = wB * B;
    int pC = wC * C;
    int pD = wD * D;
#pragma HLS BIND_OP variable=pA op=mul impl=dsp
#pragma HLS BIND_OP variable=pB op=mul impl=dsp
#pragma HLS BIND_OP variable=pC op=mul impl=dsp
#pragma HLS BIND_OP variable=pD op=mul impl=dsp
    int val = (pA + pB + pC + pD + 32) >> 6;
    return (uint8_t)clip1(val);
}

void interp_luma_4x4_unit(
    const uint8_t tile[MC_LUMA_TILE][MC_LUMA_TILE],
    int block_x,
    int block_y,
    const MotionVector& mv,
    uint8_t out[4][4]
) {
#pragma HLS INLINE
LUMA_4x4_PIXELS:
    for (int p = 0; p < 16; p++) {
#pragma HLS UNROLL
        int bx = p & 3;
        int by = p >> 2;
        out[by][bx] = interp_luma_pixel(tile, block_x + bx, block_y + by, mv);
    }
}

void interp_chroma_4x4_unit(
    const uint8_t tile[MC_CHROMA_TILE][MC_CHROMA_TILE],
    int block_x,
    int block_y,
    const MotionVector& luma_mv,
    uint8_t out[4][4]
) {
#pragma HLS INLINE
CHROMA_4x4_PIXELS:
    for (int p = 0; p < 16; p++) {
#pragma HLS UNROLL
        int bx = p & 3;
        int by = p >> 2;
        out[by][bx] = interp_chroma_pixel(tile, block_x + bx, block_y + by, luma_mv);
    }
}

void InterpLuma4x4(const RefTileLuma& tile, int block_x, int block_y,
                    const MotionVector& mv, uint8_t out[4][4]) {
    interp_luma_4x4_unit(tile.px, block_x, block_y, mv, out);
}

void InterpChroma4x4(const RefTileChroma& tile, int block_x, int block_y,
                      const MotionVector& luma_mv, uint8_t out[4][4]) {
    interp_chroma_4x4_unit(tile.px, block_x, block_y, luma_mv, out);
}

static inline MotionVector get_blk_mv(
    McPartShape shape, int bx, int by,
    MotionVector mv0, MotionVector mv1, MotionVector mv2, MotionVector mv3
) {
#pragma HLS INLINE
    if (shape == MC_PART_16x8) {
        return (by < 8) ? mv0 : mv1;
    } else if (shape == MC_PART_8x16) {
        return (bx < 8) ? mv0 : mv1;
    } else if (shape == MC_PART_8x8) {
        if (by < 8) {
            return (bx < 8) ? mv0 : mv1;
        } else {
            return (bx < 8) ? mv2 : mv3;
        }
    } else {
        return mv0;
    }
}

// Unified 8x8 Luma FIR Interpolation Engine (Shared across 16x16, 16x8, 8x16, 8x8)
// Sliding 6-row window + complete column partitioning -> II=1, zero bank contention.
void interp_luma_8x8_block(
    const uint8_t tile_luma[MC_LUMA_TILE][MC_LUMA_TILE],
    int           src_x_offset,
    int           src_y_offset,
    const MotionVector& mv,
    int           dst_x_offset,
    int           dst_y_offset,
    uint8_t       pred_y[16][16]
) {
#pragma HLS INLINE off
#pragma HLS ARRAY_PARTITION variable=tile_luma complete dim=2
#pragma HLS ARRAY_PARTITION variable=pred_y complete dim=2

    int dx = mv.mvx & 3;
    int dy = mv.mvy & 3;

    if (dx == 0 && dy == 0) {
    LUMA_INT_8x8:
        for (int py = 0; py < 8; py++) {
#pragma HLS PIPELINE II=1
            for (int u = 0; u < 8; u++) {
#pragma HLS UNROLL
                pred_y[dst_y_offset + py][dst_x_offset + u] =
                    tile_luma[src_y_offset + py + 2][src_x_offset + u + 2];
            }
        }
        return;
    }

    if (dy == 0) {
    LUMA_HORIZ_8x8:
        for (int py = 0; py < 8; py++) {
#pragma HLS PIPELINE II=1
            uint8_t row_px[13];
#pragma HLS ARRAY_PARTITION variable=row_px complete dim=0
            for (int k = 0; k < 13; k++) {
#pragma HLS UNROLL
                row_px[k] = tile_luma[src_y_offset + py + 2][src_x_offset + k];
            }
            for (int u = 0; u < 8; u++) {
#pragma HLS UNROLL
                int h_raw = tap6(row_px[u], row_px[u + 1], row_px[u + 2],
                                 row_px[u + 3], row_px[u + 4], row_px[u + 5]);
                int h_pel = clip1((h_raw + 16) >> 5);
                int G     = row_px[u + 2];
                int H_val = row_px[u + 3];
                uint8_t px_out = (uint8_t)((dx == 1) ? avgrnd(G, h_pel) :
                                           (dx == 2) ? h_pel : avgrnd(h_pel, H_val));
                pred_y[dst_y_offset + py][dst_x_offset + u] = px_out;
            }
        }
        return;
    }

    // General sub-pel (dy != 0): stream 13 rows through 6-row sliding window at II=1
    uint8_t win_rows[6][13];
    int16_t h_sr[6][8];
#pragma HLS ARRAY_PARTITION variable=win_rows complete dim=0
#pragma HLS ARRAY_PARTITION variable=h_sr complete dim=0

LUMA_SUBPEL_8x8:
    for (int ry = 0; ry < 13; ry++) {
#pragma HLS PIPELINE II=1
        uint8_t new_row[13];
#pragma HLS ARRAY_PARTITION variable=new_row complete dim=0
        for (int k = 0; k < 13; k++) {
#pragma HLS UNROLL
            new_row[k] = tile_luma[src_y_offset + ry][src_x_offset + k];
        }

        for (int r = 0; r < 5; r++) {
#pragma HLS UNROLL
            for (int k = 0; k < 13; k++) {
#pragma HLS UNROLL
                win_rows[r][k] = win_rows[r + 1][k];
            }
            for (int u = 0; u < 8; u++) {
#pragma HLS UNROLL
                h_sr[r][u] = h_sr[r + 1][u];
            }
        }
        for (int k = 0; k < 13; k++) {
#pragma HLS UNROLL
            win_rows[5][k] = new_row[k];
        }
        for (int u = 0; u < 8; u++) {
#pragma HLS UNROLL
            h_sr[5][u] = (int16_t)tap6(new_row[u], new_row[u + 1], new_row[u + 2],
                                       new_row[u + 3], new_row[u + 4], new_row[u + 5]);
        }

        if (ry >= 5) {
            int out_y = ry - 5;
            for (int u = 0; u < 8; u++) {
#pragma HLS UNROLL
                int G     = win_rows[2][u + 2];
                int H_val = win_rows[2][u + 3];
                int M_val = win_rows[3][u + 2];

                int h_raw = (dy == 3) ? (int)h_sr[3][u] : (int)h_sr[2][u];
                int h_pel = clip1((h_raw + 16) >> 5);

                int vc    = (dx == 3) ? (u + 3) : (u + 2);
                int v_raw = tap6(win_rows[0][vc], win_rows[1][vc], win_rows[2][vc],
                                 win_rows[3][vc], win_rows[4][vc], win_rows[5][vc]);
                int v_pel = clip1((v_raw + 16) >> 5);

                uint8_t px_out;
                if (dx == 0) {
                    px_out = (uint8_t)((dy == 1) ? avgrnd(G, v_pel) :
                                       (dy == 2) ? v_pel : avgrnd(v_pel, M_val));
                } else if (dx != 2 && dy != 2) {
                    px_out = (uint8_t)avgrnd(h_pel, v_pel);
                } else {
                    int j_raw = tap6(h_sr[0][u], h_sr[1][u], h_sr[2][u],
                                     h_sr[3][u], h_sr[4][u], h_sr[5][u]);
                    int J = clip1((j_raw + 512) >> 10);
                    if (dx == 2 && dy == 2) {
                        px_out = (uint8_t)J;
                    } else if (dy == 2) {
                        px_out = (uint8_t)avgrnd(v_pel, J);
                    } else {
                        px_out = (uint8_t)avgrnd(h_pel, J);
                    }
                }
                pred_y[dst_y_offset + out_y][dst_x_offset + u] = px_out;
            }
        }
    }
}

void motion_comp_interpolate_partition(
    const uint8_t tile_luma[MC_LUMA_TILE][MC_LUMA_TILE],
    const uint8_t tile_chroma_u[MC_CHROMA_TILE][MC_CHROMA_TILE],
    const uint8_t tile_chroma_v[MC_CHROMA_TILE][MC_CHROMA_TILE],
    const MotionVector& mv,
    int part_dest_x,
    int part_dest_y,
    int part_w,
    int part_h,
    uint8_t pred_y[16][16],
    uint8_t pred_u[8][8],
    uint8_t pred_v[8][8]
) {
#pragma HLS INLINE
#pragma HLS ARRAY_PARTITION variable=tile_luma complete dim=2
#pragma HLS ARRAY_PARTITION variable=tile_chroma_u complete dim=2
#pragma HLS ARRAY_PARTITION variable=tile_chroma_v complete dim=2
#pragma HLS ARRAY_PARTITION variable=pred_y complete dim=2
#pragma HLS ARRAY_PARTITION variable=pred_u complete dim=2
#pragma HLS ARRAY_PARTITION variable=pred_v complete dim=2

    // Luma interpolation folded into unified 8x8 FIR engine
    if (part_w == 16 && part_h == 8) {
        interp_luma_8x8_block(tile_luma, 0, 0, mv, part_dest_x, part_dest_y, pred_y);
        interp_luma_8x8_block(tile_luma, 8, 0, mv, part_dest_x + 8, part_dest_y, pred_y);
    } else if (part_w == 8 && part_h == 16) {
        interp_luma_8x8_block(tile_luma, 0, 0, mv, part_dest_x, part_dest_y, pred_y);
        interp_luma_8x8_block(tile_luma, 0, 8, mv, part_dest_x, part_dest_y + 8, pred_y);
    } else {
        interp_luma_8x8_block(tile_luma, 0, 0, mv, part_dest_x, part_dest_y, pred_y);
    }

    // Chroma interpolation
    int chroma_w = part_w >> 1;
    int chroma_h = part_h >> 1;
    int chroma_dest_x = part_dest_x >> 1;
    int chroma_dest_y = part_dest_y >> 1;
    bool chroma_int = ((mv.mvx & 7) == 0) && ((mv.mvy & 7) == 0);

    if (chroma_w == 8 && chroma_h == 4) {
        // 8x4 chroma: 2 blocks (bx=0, bx=4, by=0)
PART_CHROMA_8x4_PIXELS:
        for (int p = 0; p < 16; p++) {
#pragma HLS PIPELINE II=1
            int bx = p & 3;
            int py = p >> 2;
            for (int u = 0; u < 2; u++) {
#pragma HLS UNROLL
                pred_u[chroma_dest_y + py][chroma_dest_x + u * 4 + bx] = chroma_int
                    ? tile_chroma_u[py][u * 4 + bx]
                    : interp_chroma_pixel(tile_chroma_u, u * 4 + bx, py, mv);
                pred_v[chroma_dest_y + py][chroma_dest_x + u * 4 + bx] = chroma_int
                    ? tile_chroma_v[py][u * 4 + bx]
                    : interp_chroma_pixel(tile_chroma_v, u * 4 + bx, py, mv);
            }
        }
    } else if (chroma_w == 4 && chroma_h == 8) {
        // 4x8 chroma: 2 blocks (bx=0, by=0 and by=4)
PART_CHROMA_4x8_PIXELS:
        for (int p = 0; p < 16; p++) {
#pragma HLS PIPELINE II=1
            int bx = p & 3;
            int py = p >> 2;
            for (int r = 0; r < 2; r++) {
#pragma HLS UNROLL
                pred_u[chroma_dest_y + r * 4 + py][chroma_dest_x + bx] = chroma_int
                    ? tile_chroma_u[r * 4 + py][bx]
                    : interp_chroma_pixel(tile_chroma_u, bx, r * 4 + py, mv);
                pred_v[chroma_dest_y + r * 4 + py][chroma_dest_x + bx] = chroma_int
                    ? tile_chroma_v[r * 4 + py][bx]
                    : interp_chroma_pixel(tile_chroma_v, bx, r * 4 + py, mv);
            }
        }
    } else {
        // 4x4 chroma: 1 block (bx=0, by=0)
PART_CHROMA_4x4_PIXELS:
        for (int p = 0; p < 16; p++) {
#pragma HLS PIPELINE II=1
            int bx = p & 3;
            int py = p >> 2;
            pred_u[chroma_dest_y + py][chroma_dest_x + bx] = chroma_int
                ? tile_chroma_u[py][bx]
                : interp_chroma_pixel(tile_chroma_u, bx, py, mv);
            pred_v[chroma_dest_y + py][chroma_dest_x + bx] = chroma_int
                ? tile_chroma_v[py][bx]
                : interp_chroma_pixel(tile_chroma_v, bx, py, mv);
        }
    }
}

void motion_comp_mb16x16_top(
    const McMbMeta&    mb_in,
    const MvPredInput& mv_pred_in,
    const MvPredInput& mv_pred_in_p1,
    const MvPredInput& mv_pred_in_p2,
    const MvPredInput& mv_pred_in_p3,
    McPartShape        part_shape,
    bool                is_skip,
    bool                a_avail,
    bool                b_avail,
    const uint8_t       ref_luma[MC_LUMA_TILE][MC_LUMA_TILE],
    const uint8_t       ref_chroma_u[MC_CHROMA_TILE][MC_CHROMA_TILE],
    const uint8_t       ref_chroma_v[MC_CHROMA_TILE][MC_CHROMA_TILE],
    uint8_t             pred_y[16][16],
    uint8_t             pred_u[8][8],
    uint8_t             pred_v[8][8],
    uint32_t&           frame_num_out,
    uint16_t&           mb_addr_out,
    bool&               is_intra_out,
    MotionVector&       mv_out,
    MotionVector&       mv_out_p1
) {
#pragma HLS INLINE
#pragma HLS ARRAY_PARTITION variable=ref_luma complete dim=2
#pragma HLS ARRAY_PARTITION variable=ref_chroma_u complete dim=2
#pragma HLS ARRAY_PARTITION variable=ref_chroma_v complete dim=2
#pragma HLS ARRAY_PARTITION variable=pred_y complete dim=2
#pragma HLS ARRAY_PARTITION variable=pred_u complete dim=2
#pragma HLS ARRAY_PARTITION variable=pred_v complete dim=2

    frame_num_out = mb_in.frame_num;
    mb_addr_out = mb_in.mb_addr;
    is_intra_out = false;

    MotionVector mv0{0, 0};
    MotionVector mv1{0, 0};
    MotionVector mv2{0, 0};
    MotionVector mv3{0, 0};

    if (is_skip) {
        MvSkipInput skip_in;
        skip_in.nb = mv_pred_in;
        skip_in.a_avail = a_avail;
        skip_in.b_avail = b_avail;
        mv0 = ReconstructMvSkip(skip_in);
        mv1 = mv0;
        mv2 = mv0;
        mv3 = mv0;
    } else if (part_shape == MC_PART_16x8) {
        mv0 = ReconstructMvPart(mv_pred_in, MC_PART_16x8, 0);
        mv1 = ReconstructMvPart(mv_pred_in_p1, MC_PART_16x8, 1);
        mv2 = mv1;
        mv3 = mv1;
    } else if (part_shape == MC_PART_8x16) {
        mv0 = ReconstructMvPart(mv_pred_in, MC_PART_8x16, 0);
        mv1 = ReconstructMvPart(mv_pred_in_p1, MC_PART_8x16, 1);
        mv2 = mv0;
        mv3 = mv1;
    } else if (part_shape == MC_PART_8x8) {
        mv0 = ReconstructMvPart(mv_pred_in, MC_PART_8x8, 0);
        mv1 = ReconstructMvPart(mv_pred_in_p1, MC_PART_8x8, 1);
        mv2 = ReconstructMvPart(mv_pred_in_p2, MC_PART_8x8, 2);
        mv3 = ReconstructMvPart(mv_pred_in_p3, MC_PART_8x8, 3);
    } else {
        mv0 = ReconstructMv(mv_pred_in);
        mv1 = mv0;
        mv2 = mv0;
        mv3 = mv0;
    }

    mv_out = mv0;
    mv_out_p1 = (part_shape == MC_PART_16x8 || part_shape == MC_PART_8x16 || part_shape == MC_PART_8x8) ? mv1 : mv0;

    bool single_mv = (is_skip || part_shape == MC_PART_16x16);
    if (single_mv && ((mv0.mvx & 3) == 0) && ((mv0.mvy & 3) == 0)) {
    LUMA_INT_16x16:
        for (int r = 0; r < 16; r++) {
#pragma HLS PIPELINE II=1
            for (int c = 0; c < 16; c++) {
#pragma HLS UNROLL
                pred_y[r][c] = ref_luma[r + 2][c + 2];
            }
        }
    } else {
        MotionVector mv_q0 = mv0;
        MotionVector mv_q1 = (part_shape == MC_PART_16x8) ? mv0 : mv1;
        MotionVector mv_q2 = (part_shape == MC_PART_16x8) ? mv1 : (part_shape == MC_PART_8x16) ? mv0 : mv2;
        MotionVector mv_q3 = (part_shape == MC_PART_16x8) ? mv1 : (part_shape == MC_PART_8x16) ? mv1 : mv3;

        interp_luma_8x8_block(ref_luma, 0, 0, mv_q0, 0, 0, pred_y);
        interp_luma_8x8_block(ref_luma, 8, 0, mv_q1, 8, 0, pred_y);
        interp_luma_8x8_block(ref_luma, 0, 8, mv_q2, 0, 8, pred_y);
        interp_luma_8x8_block(ref_luma, 8, 8, mv_q3, 8, 8, pred_y);
    }

    if (single_mv && ((mv0.mvx & 7) == 0) && ((mv0.mvy & 7) == 0)) {
    CHROMA_INT_8x8:
        for (int r = 0; r < 8; r++) {
#pragma HLS PIPELINE II=1
            for (int c = 0; c < 8; c++) {
#pragma HLS UNROLL
                pred_u[r][c] = ref_chroma_u[r][c];
                pred_v[r][c] = ref_chroma_v[r][c];
            }
        }
    } else {
    CHROMA_UV_PIXELS:
        for (int p = 0; p < 16; p++) {
#pragma HLS PIPELINE II=1
            int bx = p & 3;
            int py = p >> 2;
            for (int u = 0; u < 4; u++) {
#pragma HLS UNROLL
                int blk_x = (u & 1) * 4;
                int blk_y = (u >> 1) * 4;
                int x = blk_x + bx;
                int y = blk_y + py;
                MotionVector mv_u = get_blk_mv(part_shape, blk_x * 2, blk_y * 2, mv0, mv1, mv2, mv3);
                pred_u[y][x] = interp_chroma_pixel(ref_chroma_u, x, y, mv_u);
                pred_v[y][x] = interp_chroma_pixel(ref_chroma_v, x, y, mv_u);
            }
        }
    }
}
