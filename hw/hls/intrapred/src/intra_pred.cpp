// intra_pred.cpp -- Module 08: Intra Prediction (fully unrolled & pipelined variant)
#include "intra_pred.h"

ModeLineBuffer g_mode_line_buffer;

int clip1(int v) {
#pragma HLS INLINE
    if (v < 0) return 0;
    if (v > 255) return 255;
    return v;
}

// -------- 4x4 helpers -------------------------------------------------
static inline uint8_t topx(const Neighbor4x4Ctx& c, int idx) {
#pragma HLS INLINE
    if (idx == -1) return c.top_left;
    if (idx >= 0 && idx <= 3) return c.top[idx];
    if (c.top_right_avail && idx >= 4) return c.top_right[idx - 4];
    return c.top[3];
}

static inline uint8_t leftx(const Neighbor4x4Ctx& c, int idx) {
#pragma HLS INLINE
    if (idx == -1) return c.top_left;
    if (idx < 0) idx = 0;
    if (idx > 3) idx = 3;
    return c.left[idx];
}

void Predict4x4(const Neighbor4x4Ctx& ctx, Intra4x4Mode mode, uint8_t out[4][4]) {
#pragma HLS INLINE
#pragma HLS ARRAY_PARTITION variable=out complete dim=0

    switch (mode) {
    case I4_VERTICAL: {
        for (int y = 0; y < 4; y++) {
#pragma HLS UNROLL
            for (int x = 0; x < 4; x++) {
#pragma HLS UNROLL
                out[y][x] = ctx.top[x];
            }
        }
        break;
    }

    case I4_HORIZONTAL: {
        for (int y = 0; y < 4; y++) {
#pragma HLS UNROLL
            for (int x = 0; x < 4; x++) {
#pragma HLS UNROLL
                out[y][x] = ctx.left[y];
            }
        }
        break;
    }

    case I4_DC: {
        int sum = 0;
        if (ctx.top_avail) {
            for (int i = 0; i < 4; i++) {
#pragma HLS UNROLL
                sum += ctx.top[i];
            }
        }
        if (ctx.left_avail) {
            for (int i = 0; i < 4; i++) {
#pragma HLS UNROLL
                sum += ctx.left[i];
            }
        }
        uint8_t dc;
        if (ctx.top_avail && ctx.left_avail) {
            dc = (uint8_t)((sum + 4) >> 3);
        } else if (ctx.top_avail || ctx.left_avail) {
            dc = (uint8_t)((sum + 2) >> 2);
        } else {
            dc = 128;
        }

        for (int y = 0; y < 4; y++) {
#pragma HLS UNROLL
            for (int x = 0; x < 4; x++) {
#pragma HLS UNROLL
                out[y][x] = dc;
            }
        }
        break;
    }

    case I4_DIAGONAL_DOWN_LEFT: {
        for (int y = 0; y < 4; y++) {
#pragma HLS UNROLL
            for (int x = 0; x < 4; x++) {
#pragma HLS UNROLL
                if (x == 3 && y == 3) {
                    out[y][x] = (uint8_t)((topx(ctx, 6) + 3 * topx(ctx, 7) + 2) >> 2);
                } else {
                    int i = x + y;
                    out[y][x] = (uint8_t)((topx(ctx, i) + 2 * topx(ctx, i + 1) + topx(ctx, i + 2) + 2) >> 2);
                }
            }
        }
        break;
    }

    case I4_DIAGONAL_DOWN_RIGHT: {
        for (int y = 0; y < 4; y++) {
#pragma HLS UNROLL
            for (int x = 0; x < 4; x++) {
#pragma HLS UNROLL
                if (x > y) {
                    int i = x - y;
                    out[y][x] = (uint8_t)((topx(ctx, i - 2) + 2 * topx(ctx, i - 1) + topx(ctx, i) + 2) >> 2);
                } else if (x < y) {
                    int i = y - x;
                    out[y][x] = (uint8_t)((leftx(ctx, i - 2) + 2 * leftx(ctx, i - 1) + leftx(ctx, i) + 2) >> 2);
                } else {
                    out[y][x] = (uint8_t)((topx(ctx, 0) + 2 * topx(ctx, -1) + leftx(ctx, 0) + 2) >> 2);
                }
            }
        }
        break;
    }

    case I4_VERTICAL_RIGHT: {
        for (int y = 0; y < 4; y++) {
#pragma HLS UNROLL
            for (int x = 0; x < 4; x++) {
#pragma HLS UNROLL
                int zVR = 2 * x - y;
                if (zVR >= 0) {
                    int base = x - (y >> 1);
                    if ((zVR & 1) == 0)
                        out[y][x] = (uint8_t)((topx(ctx, base - 1) + topx(ctx, base) + 1) >> 1);
                    else
                        out[y][x] = (uint8_t)((topx(ctx, base - 2) + 2 * topx(ctx, base - 1) + topx(ctx, base) + 2) >> 2);
                } else if (zVR == -1) {
                    out[y][x] = (uint8_t)((leftx(ctx, 0) + 2 * topx(ctx, -1) + topx(ctx, 0) + 2) >> 2);
                } else {
                    out[y][x] = (uint8_t)((leftx(ctx, y - 1) + 2 * leftx(ctx, y - 2) + leftx(ctx, y - 3) + 2) >> 2);
                }
            }
        }
        break;
    }

    case I4_HORIZONTAL_DOWN: {
        for (int y = 0; y < 4; y++) {
#pragma HLS UNROLL
            for (int x = 0; x < 4; x++) {
#pragma HLS UNROLL
                int zHD = 2 * y - x;
                if (zHD >= 0) {
                    int base = y - (x >> 1);
                    if ((zHD & 1) == 0)
                        out[y][x] = (uint8_t)((leftx(ctx, base - 1) + leftx(ctx, base) + 1) >> 1);
                    else
                        out[y][x] = (uint8_t)((leftx(ctx, base - 2) + 2 * leftx(ctx, base - 1) + leftx(ctx, base) + 2) >> 2);
                } else if (zHD == -1) {
                    out[y][x] = (uint8_t)((leftx(ctx, 0) + 2 * topx(ctx, -1) + topx(ctx, 0) + 2) >> 2);
                } else {
                    out[y][x] = (uint8_t)((topx(ctx, x - 1) + 2 * topx(ctx, x - 2) + topx(ctx, x - 3) + 2) >> 2);
                }
            }
        }
        break;
    }

    case I4_VERTICAL_LEFT: {
        for (int y = 0; y < 4; y++) {
#pragma HLS UNROLL
            for (int x = 0; x < 4; x++) {
#pragma HLS UNROLL
                int base = x + (y >> 1);
                if ((y & 1) == 0)
                    out[y][x] = (uint8_t)((topx(ctx, base) + topx(ctx, base + 1) + 1) >> 1);
                else
                    out[y][x] = (uint8_t)((topx(ctx, base) + 2 * topx(ctx, base + 1) + topx(ctx, base + 2) + 2) >> 2);
            }
        }
        break;
    }

    case I4_HORIZONTAL_UP: {
        for (int y = 0; y < 4; y++) {
#pragma HLS UNROLL
            for (int x = 0; x < 4; x++) {
#pragma HLS UNROLL
                int zHU = x + 2 * y;
                if (zHU <= 4 && (zHU & 1) == 0) {
                    int base = y + (x >> 1);
                    out[y][x] = (uint8_t)((leftx(ctx, base) + leftx(ctx, base + 1) + 1) >> 1);
                } else if (zHU <= 4 && (zHU & 1) == 1) {
                    int base = y + (x >> 1);
                    out[y][x] = (uint8_t)((leftx(ctx, base) + 2 * leftx(ctx, base + 1) + leftx(ctx, base + 2) + 2) >> 2);
                } else if (zHU == 5) {
                    out[y][x] = (uint8_t)((leftx(ctx, 2) + 3 * leftx(ctx, 3) + 2) >> 2);
                } else {
                    out[y][x] = leftx(ctx, 3);
                }
            }
        }
        break;
    }
    }
}

// -------- 16x16 luma ---------------------------------------------------
void Predict16x16(const Neighbor16Ctx& ctx, Intra16x16Mode mode, uint8_t out[16][16]) {
#pragma HLS INLINE
#pragma HLS ARRAY_PARTITION variable=out complete dim=2

    switch (mode) {
    case I16_VERTICAL: {
        for (int y = 0; y < 16; y++) {
#pragma HLS PIPELINE II=1
            for (int x = 0; x < 16; x++) {
#pragma HLS UNROLL
                out[y][x] = ctx.top[x];
            }
        }
        break;
    }

    case I16_HORIZONTAL: {
        for (int y = 0; y < 16; y++) {
#pragma HLS PIPELINE II=1
            uint8_t lv = ctx.left[y];
            for (int x = 0; x < 16; x++) {
#pragma HLS UNROLL
                out[y][x] = lv;
            }
        }
        break;
    }

    case I16_DC: {
        int sum = 0;
        if (ctx.top_avail) {
            for (int i = 0; i < 16; i++) {
#pragma HLS UNROLL
                sum += ctx.top[i];
            }
        }
        if (ctx.left_avail) {
            for (int i = 0; i < 16; i++) {
#pragma HLS UNROLL
                sum += ctx.left[i];
            }
        }
        uint8_t dc;
        if (ctx.top_avail && ctx.left_avail) {
            dc = (uint8_t)((sum + 16) >> 5);
        } else if (ctx.top_avail || ctx.left_avail) {
            dc = (uint8_t)((sum + 8) >> 4);
        } else {
            dc = 128;
        }

        for (int y = 0; y < 16; y++) {
#pragma HLS PIPELINE II=1
            for (int x = 0; x < 16; x++) {
#pragma HLS UNROLL
                out[y][x] = dc;
            }
        }
        break;
    }

    case I16_PLANE: {
        int H = 0, V = 0;
        for (int xp = 0; xp < 8; xp++) {
#pragma HLS UNROLL
            int ptop_plus = ctx.top[8 + xp];
            int ptop_minus = (6 - xp == -1) ? ctx.top_left : ctx.top[6 - xp];
            H += (xp + 1) * (ptop_plus - ptop_minus);
        }
        for (int yp = 0; yp < 8; yp++) {
#pragma HLS UNROLL
            int pleft_plus = ctx.left[8 + yp];
            int pleft_minus = (6 - yp == -1) ? ctx.top_left : ctx.left[6 - yp];
            V += (yp + 1) * (pleft_plus - pleft_minus);
        }
        int a = 16 * (ctx.left[15] + ctx.top[15]);
        int b = (5 * H + 32) >> 6;
        int c = (5 * V + 32) >> 6;
        for (int y = 0; y < 16; y++) {
#pragma HLS PIPELINE II=1
            for (int x = 0; x < 16; x++) {
#pragma HLS UNROLL
                out[y][x] = (uint8_t)clip1((a + b * (x - 7) + c * (y - 7) + 16) >> 5);
            }
        }
        break;
    }
    }
}

// -------- 8x8 chroma ----------------------------------------------------
void PredictChroma8x8(const NeighborChroma8Ctx& ctx, IntraChromaMode mode, uint8_t out[8][8]) {
#pragma HLS INLINE
#pragma HLS ARRAY_PARTITION variable=out complete dim=2

    switch (mode) {
    case IC_HORIZONTAL: {
        for (int y = 0; y < 8; y++) {
#pragma HLS PIPELINE II=1
            uint8_t lv = ctx.left[y];
            for (int x = 0; x < 8; x++) {
#pragma HLS UNROLL
                out[y][x] = lv;
            }
        }
        break;
    }

    case IC_VERTICAL: {
        for (int y = 0; y < 8; y++) {
#pragma HLS PIPELINE II=1
            for (int x = 0; x < 8; x++) {
#pragma HLS UNROLL
                out[y][x] = ctx.top[x];
            }
        }
        break;
    }

    case IC_DC: {
        int top_lo = 0, top_hi = 0, left_lo = 0, left_hi = 0;
        for (int i = 0; i < 4; i++) {
#pragma HLS UNROLL
            top_lo += ctx.top[i];
            left_lo += ctx.left[i];
        }
        for (int i = 4; i < 8; i++) {
#pragma HLS UNROLL
            top_hi += ctx.top[i];
            left_hi += ctx.left[i];
        }

        uint8_t dc00, dc10, dc01, dc11;
        if (ctx.top_avail && ctx.left_avail) dc00 = (uint8_t)((top_lo + left_lo + 4) >> 3);
        else if (ctx.top_avail)              dc00 = (uint8_t)((top_lo + 2) >> 2);
        else if (ctx.left_avail)             dc00 = (uint8_t)((left_lo + 2) >> 2);
        else                                 dc00 = 128;

        if (ctx.top_avail)       dc10 = (uint8_t)((top_hi + 2) >> 2);
        else if (ctx.left_avail) dc10 = (uint8_t)((left_lo + 2) >> 2);
        else                     dc10 = 128;

        if (ctx.left_avail)      dc01 = (uint8_t)((left_hi + 2) >> 2);
        else if (ctx.top_avail)  dc01 = (uint8_t)((top_lo + 2) >> 2);
        else                     dc01 = 128;

        if (ctx.top_avail && ctx.left_avail) dc11 = (uint8_t)((top_hi + left_hi + 4) >> 3);
        else if (ctx.top_avail)              dc11 = (uint8_t)((top_hi + 2) >> 2);
        else if (ctx.left_avail)             dc11 = (uint8_t)((left_hi + 2) >> 2);
        else                                 dc11 = 128;

        for (int y = 0; y < 8; y++) {
#pragma HLS PIPELINE II=1
            uint8_t dcl = (y < 4) ? dc00 : dc01;
            uint8_t dcr = (y < 4) ? dc10 : dc11;
            for (int x = 0; x < 8; x++) {
#pragma HLS UNROLL
                out[y][x] = (x < 4) ? dcl : dcr;
            }
        }
        break;
    }

    case IC_PLANE: {
        int H = 0, V = 0;
        for (int xp = 0; xp < 4; xp++) {
#pragma HLS UNROLL
            int ptop_plus = ctx.top[4 + xp];
            int ptop_minus = (2 - xp == -1) ? ctx.top_left : ctx.top[2 - xp];
            H += (xp + 1) * (ptop_plus - ptop_minus);
        }
        for (int yp = 0; yp < 4; yp++) {
#pragma HLS UNROLL
            int pleft_plus = ctx.left[4 + yp];
            int pleft_minus = (2 - yp == -1) ? ctx.top_left : ctx.left[2 - yp];
            V += (yp + 1) * (pleft_plus - pleft_minus);
        }
        int a = 16 * (ctx.left[7] + ctx.top[7]);
        int b = (17 * H + 16) >> 5;
        int c = (17 * V + 16) >> 5;
        for (int y = 0; y < 8; y++) {
#pragma HLS PIPELINE II=1
            for (int x = 0; x < 8; x++) {
#pragma HLS UNROLL
                out[y][x] = (uint8_t)clip1((a + b * (x - 3) + c * (y - 3) + 16) >> 5);
            }
        }
        break;
    }
    }
}

// -------- I_4x4 self-hosted reconstruction --------------------
void intra_recon_i4x4_mb(
    const Neighbor16Ctx&  mb_ctx_16,
    const IntraModeInfo&  mode_info,
    const int16_t         residual_y[16][16],
    IqitFaultCode         fault_code,
    uint8_t               pred_y_out[16][16],
    uint8_t               recon_y_out[16][16],
    int8_t                derived_mode_out[4][4]
) {
#pragma HLS INLINE off
    (void)fault_code;

    static const bool TR_UNAVAILABLE[16] = {
        false, false, false, true,
        false, false, false, true,
        false, false, false, true,
        false, true,  false, true
    };

    uint8_t bottom_row[4][4][4];
#pragma HLS ARRAY_PARTITION variable=bottom_row complete dim=0
    uint8_t right_col[4][4][4];
#pragma HLS ARRAY_PARTITION variable=right_col complete dim=0

    for (int b = 0; b < 16; b++) {
#pragma HLS LOOP_FLATTEN off
#pragma HLS PIPELINE off
        int row = b >> 2;
        int col = b & 3;
        int bx = col * 4;
        int by = row * 4;
        int b_scan = H264_I4X4_BLOCK_SCAN[row][col];

        // Mode Derivation Fix: Upstream CAVLC already provided final derived mode (0..8)
        int final_mode = mode_info.i4_luma_mode[b_scan];
        if (derived_mode_out != nullptr) {
            derived_mode_out[row][col] = (int8_t)final_mode;
        }

        bool tr_crosses_mb_boundary = (col == 3) && (row == 0);

        Neighbor4x4Ctx nc;
        nc.top_avail = (row > 0) || mb_ctx_16.top_avail;
        nc.left_avail = (col > 0) || mb_ctx_16.left_avail;
        nc.top_left_avail = nc.top_avail && nc.left_avail;
        nc.top_right_avail = tr_crosses_mb_boundary
                            ? mb_ctx_16.top_right_mb_avail
                            : !TR_UNAVAILABLE[b_scan];

        for (int i = 0; i < 4; i++) {
#pragma HLS UNROLL
            nc.top[i]  = (row == 0) ? mb_ctx_16.top[bx + i]  : bottom_row[row - 1][col][i];
            nc.left[i] = (col == 0) ? mb_ctx_16.left[by + i] : right_col[row][col - 1][i];
        }

        for (int i = 0; i < 4; i++) {
#pragma HLS UNROLL
            if (row == 0) {
                int tx = bx + 4 + i;
                if (tx < 16) {
                    nc.top_right[i] = mb_ctx_16.top[tx];
                } else {
                    nc.top_right[i] = mb_ctx_16.top_right_mb_avail
                                     ? mb_ctx_16.top_right_mb[tx - 16]
                                     : mb_ctx_16.top[15];
                }
            } else {
                if (col < 3) {
                    nc.top_right[i] = bottom_row[row - 1][col + 1][i];
                } else {
                    nc.top_right[i] = bottom_row[row - 1][3][3];
                }
            }
        }

        if (row == 0 && col == 0) {
            nc.top_left = mb_ctx_16.top_left;
        } else if (row == 0) {
            nc.top_left = mb_ctx_16.top[bx - 1];
        } else if (col == 0) {
            nc.top_left = mb_ctx_16.left[by - 1];
        } else {
            nc.top_left = bottom_row[row - 1][col - 1][3];
        }

        uint8_t pblk[4][4];
#pragma HLS ARRAY_PARTITION variable=pblk complete dim=0
        Predict4x4(nc, (Intra4x4Mode)final_mode, pblk);

        for (int p = 0; p < 16; p++) {
#pragma HLS PIPELINE II=1
            int yy = p >> 2;
            int xx = p & 3;
            int py = by + yy;
            int px = bx + xx;
            int recon = clip1((int)pblk[yy][xx] + (int)residual_y[py][px]);
            pred_y_out[py][px]  = pblk[yy][xx];
            recon_y_out[py][px] = (uint8_t)recon;
            if (yy == 3) bottom_row[row][col][xx] = (uint8_t)recon;
            if (xx == 3) right_col[row][col][yy] = (uint8_t)recon;
        }
    }
}

// -------- streaming top level -------------------------------------------
void intra_pred_mb_top(
    const MbId&                  mb_id,
    IntraModeInfo&               mode_info,
    const Neighbor16Ctx&         mb_ctx_16,
    const NeighborChroma8Ctx&    mb_ctx_chroma_u,
    const NeighborChroma8Ctx&    mb_ctx_chroma_v,
    const int16_t                residual_y[16][16],
    IqitFaultCode                fault_code,
    MbPrediction&                pred_out,
    uint8_t                      recon_y_out[16][16]
) {
#pragma HLS INLINE off
#pragma HLS INTERFACE ap_memory storage_type=ram_1p latency=2 port=residual_y
#pragma HLS BIND_STORAGE variable=residual_y type=ram_1p impl=bram latency=2

    pred_out.frame_num = mb_id.frame_num;
    pred_out.mb_addr   = mb_id.mb_addr;
    pred_out.is_intra  = true;
    pred_out.fault     = fault_code;

    uint8_t cu[8][8], cv[8][8];
#pragma HLS ARRAY_PARTITION variable=cu complete dim=2
#pragma HLS ARRAY_PARTITION variable=cv complete dim=2

    PredictChroma8x8(mb_ctx_chroma_u, (IntraChromaMode)mode_info.chroma_mode, cu);
    PredictChroma8x8(mb_ctx_chroma_v, (IntraChromaMode)mode_info.chroma_mode, cv);

    uint8_t cu_sr[8][8], cv_sr[8][8];
#pragma HLS ARRAY_PARTITION variable=cu_sr complete dim=0
#pragma HLS ARRAY_PARTITION variable=cv_sr complete dim=0
    for (int y = 0; y < 8; y++) {
#pragma HLS PIPELINE II=1
        for (int r = 0; r < 7; r++) {
#pragma HLS UNROLL
            for (int x = 0; x < 8; x++) {
#pragma HLS UNROLL
                cu_sr[r][x] = cu_sr[r + 1][x];
                cv_sr[r][x] = cv_sr[r + 1][x];
            }
        }
        for (int x = 0; x < 8; x++) {
#pragma HLS UNROLL
            cu_sr[7][x] = cu[y][x];
            cv_sr[7][x] = cv[y][x];
        }
    }
    for (int y = 0; y < 8; y++) {
#pragma HLS UNROLL
        for (int x = 0; x < 8; x++) {
#pragma HLS UNROLL
            pred_out.pred_u[y][x] = cu_sr[y][x];
            pred_out.pred_v[y][x] = cv_sr[y][x];
        }
    }

    uint8_t y_local[16][16];
#pragma HLS ARRAY_PARTITION variable=y_local complete dim=2

    if (mode_info.is_i16) {
        Predict16x16(mb_ctx_16, (Intra16x16Mode)mode_info.i16_luma_mode, y_local);
    } else {
        intra_recon_i4x4_mb(mb_ctx_16, mode_info, residual_y, fault_code,
                            y_local, recon_y_out, nullptr);
    }

    uint8_t y_sr[16][16];
#pragma HLS ARRAY_PARTITION variable=y_sr complete dim=0
    for (int y = 0; y < 16; y++) {
#pragma HLS PIPELINE II=1
        for (int r = 0; r < 15; r++) {
#pragma HLS UNROLL
            for (int x = 0; x < 16; x++) {
#pragma HLS UNROLL
                y_sr[r][x] = y_sr[r + 1][x];
            }
        }
        for (int x = 0; x < 16; x++) {
#pragma HLS UNROLL
            y_sr[15][x] = y_local[y][x];
        }
    }
    for (int y = 0; y < 16; y++) {
#pragma HLS UNROLL
        for (int x = 0; x < 16; x++) {
#pragma HLS UNROLL
            pred_out.pred_y[y][x] = y_sr[y][x];
        }
    }
}