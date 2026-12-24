#include "module07_iq_it.h"
#include <cstring>

// Dequantization matrix mechanically extracted from JM 19.1 quant.h:84-118
// Identical to ITU-T H.264 Table 8-15 (v[6][4][4])
const int32_t InverseQuantTransform::dequant_coef[6][4][4] = {
    {
        { 10, 13, 10, 13},
        { 13, 16, 13, 16},
        { 10, 13, 10, 13},
        { 13, 16, 13, 16}
    },
    {
        { 11, 14, 11, 14},
        { 14, 18, 14, 18},
        { 11, 14, 11, 14},
        { 14, 18, 14, 18}
    },
    {
        { 13, 16, 13, 16},
        { 16, 20, 16, 20},
        { 13, 16, 13, 16},
        { 16, 20, 16, 20}
    },
    {
        { 14, 18, 14, 18},
        { 18, 23, 18, 23},
        { 14, 18, 14, 18},
        { 18, 23, 18, 23}
    },
    {
        { 16, 20, 16, 20},
        { 20, 25, 20, 25},
        { 16, 20, 16, 20},
        { 20, 25, 20, 25}
    },
    {
        { 18, 23, 18, 23},
        { 23, 29, 23, 29},
        { 18, 23, 18, 23},
        { 23, 29, 23, 29}
    }
};

// Single frame scan pattern (SNGL_SCAN) per JM 19.1 macroblock.h:22-28 / H.264 Table 8-13
// SNGL_SCAN[pos][0] = col (x), SNGL_SCAN[pos][1] = row (y)
const uint8_t InverseQuantTransform::SNGL_SCAN[16][2] = {
    {0,0},{1,0},{0,1},{0,2},
    {1,1},{2,0},{3,0},{2,1},
    {1,2},{0,3},{1,3},{2,2},
    {3,1},{3,2},{2,3},{3,3}
};

// Chroma QP scaling table per JM 19.1 block.h:24-31 / H.264 Table 8-15
const uint8_t InverseQuantTransform::QP_SCALE_CR[52] = {
    0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11,
    12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27,
    28, 29, 29, 30, 31, 32, 32, 33, 34, 34, 35, 35, 36, 36, 37, 37,
    37, 38, 38, 38, 39, 39, 39, 39
};

InverseQuantTransform::InverseQuantTransform() : m_clamp_fired(false) {
}

static inline int16_t clamp_to_16bit(int32_t val, bool &clamp_fired) {
    if (val > 32767) {
        clamp_fired = true;
        return 32767;
    } else if (val < -32768) {
        clamp_fired = true;
        return -32768;
    }
    return (int16_t)val;
}

// 4x4 Inverse Transform core per JM 19.1 transform.c (inverse4x4)
// Intermediate variables: 32-bit signed precision throughout horizontal & vertical passes
// Final output narrowed to 16-bit signed with (val + 32) >> 6 with saturating clamp
void InverseQuantTransform::idct4x4(const int32_t W[4][4], int16_t res[4][4], bool &clamp_fired) {
#pragma HLS INLINE
    int32_t tmp[4][4];
#pragma HLS ARRAY_PARTITION variable=tmp complete dim=0

    // 1D Horizontal Pass
    for (int i = 0; i < 4; i++) {
#pragma HLS UNROLL
        int32_t t0 = W[i][0];
        int32_t t1 = W[i][1];
        int32_t t2 = W[i][2];
        int32_t t3 = W[i][3];

        int32_t p0 = t0 + t2;
        int32_t p1 = t0 - t2;
        int32_t p2 = (t1 >> 1) - t3;
        int32_t p3 = t1 + (t3 >> 1);

        tmp[i][0] = p0 + p3;
        tmp[i][1] = p1 + p2;
        tmp[i][2] = p1 - p2;
        tmp[i][3] = p0 - p3;
    }

    // 1D Vertical Pass
    for (int j = 0; j < 4; j++) {
#pragma HLS UNROLL
        int32_t t0 = tmp[0][j];
        int32_t t1 = tmp[1][j];
        int32_t t2 = tmp[2][j];
        int32_t t3 = tmp[3][j];

        int32_t p0 = t0 + t2;
        int32_t p1 = t0 - t2;
        int32_t p2 = (t1 >> 1) - t3;
        int32_t p3 = t1 + (t3 >> 1);

        int32_t r0 = (p0 + p3 + 32) >> 6;
        int32_t r1 = (p1 + p2 + 32) >> 6;
        int32_t r2 = (p1 - p2 + 32) >> 6;
        int32_t r3 = (p0 - p3 + 32) >> 6;

        res[0][j] = clamp_to_16bit(r0, clamp_fired);
        res[1][j] = clamp_to_16bit(r1, clamp_fired);
        res[2][j] = clamp_to_16bit(r2, clamp_fired);
        res[3][j] = clamp_to_16bit(r3, clamp_fired);
    }
}

void InverseQuantTransform::idct4x4(const int32_t W[4][4], int16_t res[4][4]) {
#pragma HLS INLINE
    bool dummy = false;
    idct4x4(W, res, dummy);
}

// 4x4 Inverse Hadamard transform per JM 19.1 transform.c (ihadamard4x4)
void InverseQuantTransform::ihadamard4x4(const int32_t M4[4][4], int32_t M4_out[4][4]) {
#pragma HLS INLINE
    int32_t tmp[4][4];
#pragma HLS ARRAY_PARTITION variable=tmp complete dim=0

    // Horizontal
    for (int i = 0; i < 4; i++) {
#pragma HLS UNROLL
        int32_t t0 = M4[i][0];
        int32_t t1 = M4[i][1];
        int32_t t2 = M4[i][2];
        int32_t t3 = M4[i][3];

        int32_t p0 = t0 + t2;
        int32_t p1 = t0 - t2;
        int32_t p2 = t1 - t3;
        int32_t p3 = t1 + t3;

        tmp[i][0] = p0 + p3;
        tmp[i][1] = p1 + p2;
        tmp[i][2] = p1 - p2;
        tmp[i][3] = p0 - p3;
    }

    // Vertical
    for (int j = 0; j < 4; j++) {
#pragma HLS UNROLL
        int32_t t0 = tmp[0][j];
        int32_t t1 = tmp[1][j];
        int32_t t2 = tmp[2][j];
        int32_t t3 = tmp[3][j];

        int32_t p0 = t0 + t2;
        int32_t p1 = t0 - t2;
        int32_t p2 = t1 - t3;
        int32_t p3 = t1 + t3;

        M4_out[0][j] = p0 + p3;
        M4_out[1][j] = p1 + p2;
        M4_out[2][j] = p1 - p2;
        M4_out[3][j] = p0 - p3;
    }
}

// 2x2 Inverse Hadamard transform per JM 19.1 transform.c (ihadamard2x2)
void InverseQuantTransform::ihadamard2x2(const int32_t tblock[4], int32_t block[4]) {
#pragma HLS INLINE
    int32_t t0 = tblock[0] + tblock[1];
    int32_t t1 = tblock[0] - tblock[1];
    int32_t t2 = tblock[2] + tblock[3];
    int32_t t3 = tblock[2] - tblock[3];

    block[0] = t0 + t2;
    block[1] = t1 + t3;
    block[2] = t0 - t2;
    block[3] = t1 - t3;
}

void InverseQuantTransform::process_macroblock_coeffs(
    uint8_t qp, bool is_i16, bool is_skip,
    uint8_t mb_x, uint8_t mb_y, uint32_t frame_num,
    const bool has_block[27],
    const int16_t coeff_levels[27][16],
    MacroblockResidual &res,
    int8_t chroma_qp_index_offset
) {
#pragma HLS ARRAY_PARTITION variable=dequant_coef complete dim=2
#pragma HLS ARRAY_PARTITION variable=dequant_coef complete dim=3
#pragma HLS ARRAY_PARTITION variable=SNGL_SCAN complete dim=0

    m_clamp_fired = false;
    res.frame_num = frame_num;
    res.mb_addr = (uint16_t)mb_y * PIC_WIDTH_MBS + (uint16_t)mb_x;

    // 4x4 cyclic-banked local residual buffers eliminate 2-port ap_memory store contention
    int16_t local_y[16][16];
    int16_t local_u[8][8];
    int16_t local_v[8][8];
#pragma HLS BIND_STORAGE variable=local_y type=ram_2p impl=lutram
#pragma HLS BIND_STORAGE variable=local_u type=ram_2p impl=lutram
#pragma HLS BIND_STORAGE variable=local_v type=ram_2p impl=lutram
#pragma HLS ARRAY_PARTITION variable=local_y cyclic factor=4 dim=1
#pragma HLS ARRAY_PARTITION variable=local_y cyclic factor=4 dim=2
#pragma HLS ARRAY_PARTITION variable=local_u cyclic factor=4 dim=1
#pragma HLS ARRAY_PARTITION variable=local_u cyclic factor=4 dim=2
#pragma HLS ARRAY_PARTITION variable=local_v cyclic factor=4 dim=1
#pragma HLS ARRAY_PARTITION variable=local_v cyclic factor=4 dim=2

ZERO_LOCAL_BUF:
    for (int blk = 0; blk < 16; blk++) {
#pragma HLS PIPELINE II=1
        int by4 = (blk >> 2) << 2;
        int bx4 = (blk & 3) << 2;
        for (int r = 0; r < 4; r++) {
#pragma HLS UNROLL
            for (int c = 0; c < 4; c++) {
#pragma HLS UNROLL
                local_y[by4 + r][bx4 + c] = 0;
            }
        }
        if (blk < 4) {
            int cy4 = (blk >> 1) << 2;
            int cx4 = (blk & 1) << 2;
            for (int r = 0; r < 4; r++) {
#pragma HLS UNROLL
                for (int c = 0; c < 4; c++) {
#pragma HLS UNROLL
                    local_u[cy4 + r][cx4 + c] = 0;
                    local_v[cy4 + r][cx4 + c] = 0;
                }
            }
        }
    }

    if (!is_skip) {
        uint8_t qp_rem = qp % 6;
        uint8_t qp_per = qp / 6;

        // ================= LUMA PROCESSING =================
        int32_t scaled_dc[4][4];
#pragma HLS ARRAY_PARTITION variable=scaled_dc complete dim=0
        if (is_i16) {
            int32_t M4[4][4];
#pragma HLS ARRAY_PARTITION variable=M4 complete dim=0
            for (int r = 0; r < 4; r++) {
#pragma HLS UNROLL
                for (int c = 0; c < 4; c++) {
#pragma HLS UNROLL
                    M4[r][c] = 0;
                }
            }
            if (has_block[0]) {
                for (int pos = 0; pos < 16; pos++) {
#pragma HLS UNROLL
                    uint8_t col = SNGL_SCAN[pos][0];
                    uint8_t row = SNGL_SCAN[pos][1];
                    M4[row][col] = coeff_levels[0][pos];
                }
            }
            int32_t M4_trans[4][4];
#pragma HLS ARRAY_PARTITION variable=M4_trans complete dim=0
            ihadamard4x4(M4, M4_trans);

            int32_t invLevelScale = dequant_coef[qp_rem][0][0] * 16;
            for (int j = 0; j < 4; j++) {
#pragma HLS UNROLL
                for (int i = 0; i < 4; i++) {
#pragma HLS UNROLL
                    scaled_dc[j][i] = (((M4_trans[j][i] * invLevelScale) << qp_per) + 32) >> 6;
                }
            }
        }

        // Unified 16 Luma 4x4 blocks at II=1 (shares single idct4x4 instance across I16 and non-I16)
    LUMA_4X4_BLOCKS:
        for (uint8_t blkIdx = 0; blkIdx < 16; blkIdx++) {
#pragma HLS PIPELINE II=1
            uint8_t b8 = blkIdx >> 2;
            uint8_t b4 = blkIdx & 3;
            uint8_t bx = (b8 & 1) * 2 + (b4 & 1);
            uint8_t by = (b8 >> 1) * 2 + (b4 >> 1);
            uint8_t b_id = 1 + blkIdx;
            bool run_blk = is_i16 || has_block[b_id];

            if (run_blk) {
                int32_t W[4][4];
#pragma HLS ARRAY_PARTITION variable=W complete dim=0
                for (int r = 0; r < 4; r++) {
#pragma HLS UNROLL
                    for (int c = 0; c < 4; c++) {
#pragma HLS UNROLL
                        W[r][c] = 0;
                    }
                }
                if (has_block[b_id]) {
                    for (int pos = 0; pos < 16; pos++) {
#pragma HLS UNROLL
                        if (!is_i16 || pos > 0) {
                            uint8_t col = SNGL_SCAN[pos][0];
                            uint8_t row = SNGL_SCAN[pos][1];
                            int16_t lev = coeff_levels[b_id][pos];
                            W[row][col] = (lev * dequant_coef[qp_rem][row][col]) << qp_per;
                        }
                    }
                }
                if (is_i16) {
                    W[0][0] = scaled_dc[by][bx];
                }

                int16_t blk_res[4][4];
#pragma HLS ARRAY_PARTITION variable=blk_res complete dim=0
                idct4x4(W, blk_res, m_clamp_fired);

                for (int r = 0; r < 4; r++) {
#pragma HLS UNROLL
                    for (int c = 0; c < 4; c++) {
#pragma HLS UNROLL
                        local_y[by * 4 + r][bx * 4 + c] = blk_res[r][c];
                    }
                }
            }
        }

        // ================= CHROMA PROCESSING =================
        int qpi_c = (int)qp + (int)chroma_qp_index_offset;
        if (qpi_c < 0) qpi_c = 0;
        if (qpi_c > 51) qpi_c = 51;
        uint8_t qp_c = QP_SCALE_CR[qpi_c];
        uint8_t qp_rem_c = qp_c % 6;
        uint8_t qp_per_c = qp_c / 6;

        int32_t dc_uv[2][4];
#pragma HLS ARRAY_PARTITION variable=dc_uv complete dim=0
        for (int uv = 0; uv < 2; uv++) {
#pragma HLS UNROLL
            uint8_t dc_id = (uv == 0) ? 17 : 18;
            if (has_block[dc_id]) {
                int32_t cofu[4];
#pragma HLS ARRAY_PARTITION variable=cofu complete dim=0
                for (int i = 0; i < 4; i++) {
#pragma HLS UNROLL
                    cofu[i] = coeff_levels[dc_id][i];
                }
                int32_t temp[4];
#pragma HLS ARRAY_PARTITION variable=temp complete dim=0
                ihadamard2x2(cofu, temp);
                for (int i = 0; i < 4; i++) {
#pragma HLS UNROLL
                    dc_uv[uv][i] = (((temp[i] * dequant_coef[qp_rem_c][0][0] * 16) << qp_per_c) >> 5);
                }
            } else {
                for (int i = 0; i < 4; i++) {
#pragma HLS UNROLL
                    dc_uv[uv][i] = 0;
                }
            }
        }

    CHROMA_4X4_BLOCKS:
        for (int idx = 0; idx < 8; idx++) {
#pragma HLS PIPELINE II=1
            int uv = idx >> 2;
            uint8_t blkIdx = (uint8_t)(idx & 3);
            uint8_t bx = blkIdx & 1;
            uint8_t by = blkIdx >> 1;
            uint8_t dc_id = (uv == 0) ? 17 : 18;
            uint8_t ac_id = (uint8_t)(((uv == 0) ? 19 : 23) + blkIdx);
            bool has_dc = has_block[dc_id];
            bool has_ac = has_block[ac_id];

            if (has_dc || has_ac) {
                int32_t W[4][4];
#pragma HLS ARRAY_PARTITION variable=W complete dim=0
                for (int r = 0; r < 4; r++) {
#pragma HLS UNROLL
                    for (int c = 0; c < 4; c++) {
#pragma HLS UNROLL
                        W[r][c] = 0;
                    }
                }
                if (has_ac) {
                    for (int pos = 1; pos < 16; pos++) {
#pragma HLS UNROLL
                        uint8_t col = SNGL_SCAN[pos][0];
                        uint8_t row = SNGL_SCAN[pos][1];
                        int16_t lev = coeff_levels[ac_id][pos];
                        W[row][col] = (lev * dequant_coef[qp_rem_c][row][col]) << qp_per_c;
                    }
                }
                if (has_dc) {
                    W[0][0] = dc_uv[uv][blkIdx];
                }

                int16_t blk_res[4][4];
#pragma HLS ARRAY_PARTITION variable=blk_res complete dim=0
                idct4x4(W, blk_res, m_clamp_fired);

                for (int r = 0; r < 4; r++) {
#pragma HLS UNROLL
                    for (int c = 0; c < 4; c++) {
#pragma HLS UNROLL
                        if (uv == 0) {
                            local_u[by * 4 + r][bx * 4 + c] = blk_res[r][c];
                        } else {
                            local_v[by * 4 + r][bx * 4 + c] = blk_res[r][c];
                        }
                    }
                }
            }
        }
    }

    // Fused 2-port-per-plane residual emission at II=1 (128 cycles total for Y+U+V)
EMIT_RESIDUAL:
    for (int k = 0; k < 128; k++) {
#pragma HLS PIPELINE II=1
        int y  = k >> 3;
        int x2 = (k & 7) << 1;
        res.residual_y[y][x2]     = local_y[y][x2];
        res.residual_y[y][x2 + 1] = local_y[y][x2 + 1];
        if (k < 32) {
            int cy  = k >> 2;
            int cx2 = (k & 3) << 1;
            res.residual_u[cy][cx2]     = local_u[cy][cx2];
            res.residual_u[cy][cx2 + 1] = local_u[cy][cx2 + 1];
            res.residual_v[cy][cx2]     = local_v[cy][cx2];
            res.residual_v[cy][cx2 + 1] = local_v[cy][cx2 + 1];
        }
    }
}
