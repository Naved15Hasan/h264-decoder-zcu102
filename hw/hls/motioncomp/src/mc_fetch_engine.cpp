#include "mc_fetch_engine.h"
#include <string.h>

void mc_fetch_reference_tiles_part(
    hls::burst_maxi<ap_uint<256>>& ddr4_mem,
    uint64_t       ref_luma_base,
    uint64_t       ref_cb_base,
    uint64_t       ref_cr_base,
    int            mb_x,
    int            mb_y,
    int            part_x,
    int            part_y,
    int            part_w,
    int            part_h,
    int16_t        mvx,
    int16_t        mvy,
    uint8_t        tile_luma[FETCH_LUMA_TILE_DIM][FETCH_LUMA_TILE_DIM],
    uint8_t        tile_chroma_u[FETCH_CHROMA_TILE_DIM][FETCH_CHROMA_TILE_DIM],
    uint8_t        tile_chroma_v[FETCH_CHROMA_TILE_DIM][FETCH_CHROMA_TILE_DIM]
) {
#pragma HLS INLINE off
#pragma HLS ARRAY_PARTITION variable=tile_luma complete dim=2
#pragma HLS ARRAY_PARTITION variable=tile_chroma_u complete dim=2
#pragma HLS ARRAY_PARTITION variable=tile_chroma_v complete dim=2

    // 1. Calculate top-left origin coordinates of the reference window
    int x0 = 0, y0 = 0;
    mc_calculate_luma_origin_part(mb_x, mb_y, part_x, part_y, mvx, mvy, x0, y0);

    int cx0 = 0, cy0 = 0;
    mc_calculate_chroma_origin_part(mb_x, mb_y, part_x, part_y, mvx, mvy, cx0, cy0);

    int dx = mvx & 3;
    int dy = mvy & 3;
    int fx = mvx & 7;
    int fy = mvy & 7;

    int l_r_start = (dy == 0) ? 2 : 0;
    int l_rows    = (dy == 0) ? part_h : (part_h + 5);
    int l_c_start = (dx == 0) ? 2 : 0;
    int l_c_end   = (dx == 0) ? (2 + part_w) : (part_w + 5);

    int fetch_lx_start = ClampLumaX(x0 + l_c_start);
    int fetch_lx_end   = ClampLumaX(x0 + l_c_end - 1);
    int byte_offset_l  = (int)((ref_luma_base + (uint64_t)fetch_lx_start) & 31ULL);
    int l_words        = ((byte_offset_l + (fetch_lx_end - fetch_lx_start)) >> 5) + 1;

    int c_rows = (fy == 0) ? (part_h >> 1) : ((part_h >> 1) + 1);
    int c_cols = (fx == 0) ? (part_w >> 1) : ((part_w >> 1) + 1);

    int fetch_cx_start = ClampChromaX(cx0);
    int fetch_cx_end   = ClampChromaX(cx0 + c_cols - 1);
    int byte_offset_u  = (int)((ref_cb_base + (uint64_t)fetch_cx_start) & 31ULL);
    int byte_offset_v  = (int)((ref_cr_base + (uint64_t)fetch_cx_start) & 31ULL);
    int u_words        = ((byte_offset_u + (fetch_cx_end - fetch_cx_start)) >> 5) + 1;
    int v_words        = ((byte_offset_v + (fetch_cx_end - fetch_cx_start)) >> 5) + 1;

    // Precompute column clamp deltas once per tile (invariant over all rows)
    uint8_t luma_dx[FETCH_LUMA_TILE_DIM];
    uint8_t chroma_dx[FETCH_CHROMA_TILE_DIM];
#pragma HLS ARRAY_PARTITION variable=luma_dx complete dim=0
#pragma HLS ARRAY_PARTITION variable=chroma_dx complete dim=0
    for (int c = 0; c < FETCH_LUMA_TILE_DIM; c++) {
#pragma HLS UNROLL
        int cl = (c < l_c_start) ? l_c_start : ((c >= l_c_end) ? (l_c_end - 1) : c);
        int d = ClampLumaX(x0 + cl) - fetch_lx_start;
        luma_dx[c] = (uint8_t)((d > 20) ? 20 : ((d < 0) ? 0 : d));
    }
    for (int c = 0; c < FETCH_CHROMA_TILE_DIM; c++) {
#pragma HLS UNROLL
        int cc = (c >= c_cols) ? (c_cols - 1) : c;
        int d = ClampChromaX(cx0 + cc) - fetch_cx_start;
        chroma_dx[c] = (uint8_t)((d > 8) ? 8 : ((d < 0) ? 0 : d));
    }

    int total_rows  = l_rows + c_rows + c_rows;
    int total_beats = l_rows * l_words + c_rows * (u_words + v_words);

    // Phase 1: Issue all row AR requests back-to-back with true burst length (1 or 2 beats)
ISSUE_AR:
    for (int i = 0; i < total_rows; i++) {
#pragma HLS PIPELINE II=1
#pragma HLS LOOP_TRIPCOUNT min=16 max=39
        uint64_t word_addr;
        unsigned len;

        if (i < l_rows) {
            int cur_r = l_r_start + i;
            int clamped_y = ClampLumaY(y0 + cur_r);
            uint64_t row_addr = ref_luma_base + (uint64_t)clamped_y * DDR4_LUMA_STRIDE;
            word_addr = (row_addr + (uint64_t)fetch_lx_start) >> 5;
            len = (unsigned)l_words;
        } else if (i < l_rows + c_rows) {
            int cur_r = i - l_rows;
            int clamped_cy = ClampChromaY(cy0 + cur_r);
            uint64_t row_addr_u = ref_cb_base + (uint64_t)clamped_cy * DDR4_CHROMA_STRIDE;
            word_addr = (row_addr_u + (uint64_t)fetch_cx_start) >> 5;
            len = (unsigned)u_words;
        } else {
            int cur_r = i - (l_rows + c_rows);
            int clamped_cy = ClampChromaY(cy0 + cur_r);
            uint64_t row_addr_v = ref_cr_base + (uint64_t)clamped_cy * DDR4_CHROMA_STRIDE;
            word_addr = (row_addr_v + (uint64_t)fetch_cx_start) >> 5;
            len = (unsigned)v_words;
        }
        ddr4_mem.read_request(word_addr, len);
    }

    // Phase 2: Receive R beats at II=1 and unpack into partitioned tile buffers
    ap_uint<256> w0_reg = 0;
    int plane = 0;
    int cur_r = 0;
    int cur_w = 0;

RECV_R:
    for (int b = 0; b < total_beats; b++) {
#pragma HLS PIPELINE II=1
#pragma HLS LOOP_TRIPCOUNT min=16 max=78
        ap_uint<256> w_val = ddr4_mem.read();
        int cur_words = (plane == 0) ? l_words : (plane == 1) ? u_words : v_words;

        if (cur_words == 2 && cur_w == 0) {
            w0_reg = w_val;
            cur_w = 1;
        } else {
            ap_uint<256> w0 = (cur_words == 1) ? w_val : w0_reg;
            ap_uint<256> w1 = (cur_words == 1) ? ap_uint<256>(0) : w_val;
            int cur_byte_offset = (plane == 0) ? byte_offset_l : (plane == 1) ? byte_offset_u : byte_offset_v;

            // Only bytes 0..51 are reachable (max byte_offset=31 + max tile col=20)
            uint8_t w_combined[52];
#pragma HLS ARRAY_PARTITION variable=w_combined complete dim=0
            for (int k = 0; k < 32; k++) {
#pragma HLS UNROLL
                w_combined[k] = (uint8_t)(w0.range(k * 8 + 7, k * 8));
            }
            for (int k = 0; k < 20; k++) {
#pragma HLS UNROLL
                w_combined[32 + k] = (uint8_t)(w1.range(k * 8 + 7, k * 8));
            }

            // Shared 5-stage shrinking byte barrel shifter -> 21-byte window
            uint8_t sh4[36], sh3[28], sh2[24], sh1[22], win[FETCH_LUMA_TILE_DIM];
#pragma HLS ARRAY_PARTITION variable=sh4 complete dim=0
#pragma HLS ARRAY_PARTITION variable=sh3 complete dim=0
#pragma HLS ARRAY_PARTITION variable=sh2 complete dim=0
#pragma HLS ARRAY_PARTITION variable=sh1 complete dim=0
#pragma HLS ARRAY_PARTITION variable=win complete dim=0
            uint8_t off = (uint8_t)(cur_byte_offset & 0x1F);
            for (int k = 0; k < 36; k++) {
#pragma HLS UNROLL
                sh4[k] = (off & 16) ? w_combined[k + 16] : w_combined[k];
            }
            for (int k = 0; k < 28; k++) {
#pragma HLS UNROLL
                sh3[k] = (off & 8) ? sh4[k + 8] : sh4[k];
            }
            for (int k = 0; k < 24; k++) {
#pragma HLS UNROLL
                sh2[k] = (off & 4) ? sh3[k + 4] : sh3[k];
            }
            for (int k = 0; k < 22; k++) {
#pragma HLS UNROLL
                sh1[k] = (off & 2) ? sh2[k + 2] : sh2[k];
            }
            for (int k = 0; k < FETCH_LUMA_TILE_DIM; k++) {
#pragma HLS UNROLL
                win[k] = (off & 1) ? sh1[k + 1] : sh1[k];
            }

            if (plane == 0) {
                int dst_r = l_r_start + cur_r;
                for (int c = 0; c < FETCH_LUMA_TILE_DIM; c++) {
#pragma HLS UNROLL
                    tile_luma[dst_r][c] = win[luma_dx[c]];
                }
            } else {
                uint8_t win_c[FETCH_CHROMA_TILE_DIM];
#pragma HLS ARRAY_PARTITION variable=win_c complete dim=0
                for (int k = 0; k < FETCH_CHROMA_TILE_DIM; k++) {
#pragma HLS UNROLL
                    win_c[k] = win[k];
                }
                if (plane == 1) {
                    for (int c = 0; c < FETCH_CHROMA_TILE_DIM; c++) {
#pragma HLS UNROLL
                        tile_chroma_u[cur_r][c] = win_c[chroma_dx[c]];
                    }
                } else {
                    for (int c = 0; c < FETCH_CHROMA_TILE_DIM; c++) {
#pragma HLS UNROLL
                        tile_chroma_v[cur_r][c] = win_c[chroma_dx[c]];
                    }
                }
            }

            cur_w = 0;
            cur_r++;
            int max_r = (plane == 0) ? l_rows : c_rows;
            if (cur_r == max_r) {
                cur_r = 0;
                plane++;
            }
        }
    }
}

void mc_fetch_reference_tiles(
    hls::burst_maxi<ap_uint<256>>& ddr4_mem,
    uint64_t       ref_luma_base,
    uint64_t       ref_cb_base,
    uint64_t       ref_cr_base,
    int            mb_x,
    int            mb_y,
    int16_t        mvx,
    int16_t        mvy,
    uint8_t        tile_luma[FETCH_LUMA_TILE_DIM][FETCH_LUMA_TILE_DIM],
    uint8_t        tile_chroma_u[FETCH_CHROMA_TILE_DIM][FETCH_CHROMA_TILE_DIM],
    uint8_t        tile_chroma_v[FETCH_CHROMA_TILE_DIM][FETCH_CHROMA_TILE_DIM]
) {
    mc_fetch_reference_tiles_part(
        ddr4_mem, ref_luma_base, ref_cb_base, ref_cr_base,
        mb_x, mb_y, 0, 0, 16, 16, mvx, mvy,
        tile_luma, tile_chroma_u, tile_chroma_v
    );
}

#ifndef __SYNTHESIS__
void mc_fetch_reference_tiles(
    const ap_uint<256>* ddr4_mem,
    uint64_t       ref_luma_base,
    uint64_t       ref_cb_base,
    uint64_t       ref_cr_base,
    int            mb_x,
    int            mb_y,
    int16_t        mvx,
    int16_t        mvy,
    uint8_t        tile_luma[FETCH_LUMA_TILE_DIM][FETCH_LUMA_TILE_DIM],
    uint8_t        tile_chroma_u[FETCH_CHROMA_TILE_DIM][FETCH_CHROMA_TILE_DIM],
    uint8_t        tile_chroma_v[FETCH_CHROMA_TILE_DIM][FETCH_CHROMA_TILE_DIM]
) {
    hls::burst_maxi<ap_uint<256>> bm(const_cast<ap_uint<256>*>(ddr4_mem));
    mc_fetch_reference_tiles_part(
        bm, ref_luma_base, ref_cb_base, ref_cr_base,
        mb_x, mb_y, 0, 0, 16, 16, mvx, mvy,
        tile_luma, tile_chroma_u, tile_chroma_v
    );
}
#endif
