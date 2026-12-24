#include "deblock_filter.h"
#include <cstdlib>

// =====================================================================
// Internal Helper: Extract 4x4 block motion vector
// =====================================================================
static void get_block_mv(const DeblockMbMetadata& meta, int blk_r, int blk_c, int16_t& mv_x, int16_t& mv_y) {
#pragma HLS INLINE
    if (meta.is_intra) {
        mv_x = 0;
        mv_y = 0;
        return;
    }
    if (meta.part_shape == 1) { // 16x8: top half vs bottom half
        if (blk_r < 2) {
            mv_x = meta.mv0_x;
            mv_y = meta.mv0_y;
        } else {
            mv_x = meta.mv1_x;
            mv_y = meta.mv1_y;
        }
    } else if (meta.part_shape == 2) { // 8x16: left half vs right half
        if (blk_c < 2) {
            mv_x = meta.mv0_x;
            mv_y = meta.mv0_y;
        } else {
            mv_x = meta.mv1_x;
            mv_y = meta.mv1_y;
        }
    } else if (meta.part_shape == 3) { // 8x8 / P_8x8ref0: 4 quadrants
        if (blk_r < 2) {
            mv_x = (blk_c < 2) ? meta.mv0_x : meta.mv1_x;
            mv_y = (blk_c < 2) ? meta.mv0_y : meta.mv1_y;
        } else {
            mv_x = (blk_c < 2) ? meta.mv2_x : meta.mv3_x;
            mv_y = (blk_c < 2) ? meta.mv2_y : meta.mv3_y;
        }
    } else { // 16x16
        mv_x = meta.mv0_x;
        mv_y = meta.mv0_y;
    }
}

// =====================================================================
// Internal Helper: Check non-zero coefficients for 4x4 luma block
// =====================================================================
static bool has_nz_coeff_luma(const DeblockMbMetadata& meta, int blk_r, int blk_c) {
#pragma HLS INLINE
    int q = ((blk_r >> 1) << 1) + (blk_c >> 1);
    int s = ((blk_r & 1) << 1) + (blk_c & 1);
    int blk_idx = (q << 2) + s;
    return ((meta.nz_coeff_luma >> blk_idx) & 1) != 0;
}

// =====================================================================
// Internal Helper: Derive Boundary Strength (bS) for Luma Edge
// =====================================================================
static uint8_t compute_bs_luma(
    bool is_edge0,
    const DeblockMbMetadata& meta_p,
    const DeblockMbMetadata& meta_q,
    int blk_p_r, int blk_p_c,
    int blk_q_r, int blk_q_c
) {
#pragma HLS INLINE
    if (is_edge0) {
        if (meta_p.is_intra || meta_q.is_intra) {
            return 4;
        }
    } else {
        if (meta_q.is_intra) {
            return 3;
        }
    }

    bool nz_p = has_nz_coeff_luma(meta_p, blk_p_r, blk_p_c);
    bool nz_q = has_nz_coeff_luma(meta_q, blk_q_r, blk_q_c);
    if (nz_p || nz_q) {
        return 2;
    }

    int16_t mv_p_x, mv_p_y, mv_q_x, mv_q_y;
    get_block_mv(meta_p, blk_p_r, blk_p_c, mv_p_x, mv_p_y);
    get_block_mv(meta_q, blk_q_r, blk_q_c, mv_q_x, mv_q_y);

    int diff_x = static_cast<int>(mv_p_x) - static_cast<int>(mv_q_x);
    int diff_y = static_cast<int>(mv_p_y) - static_cast<int>(mv_q_y);
    if (diff_x < 0) diff_x = -diff_x;
    if (diff_y < 0) diff_y = -diff_y;

    if (diff_x >= 4 || diff_y >= 4) {
        return 1;
    }

    return 0;
}

// =====================================================================
// Luma Edge Filter Core (H.264 §8.7.2.2 - §8.7.2.4)
// Narrow fixed-point widths break 32-bit carry chains while remaining bit-exact.
// =====================================================================
static void filter_luma_edge(
    uint8_t p3, uint8_t p2, uint8_t p1, uint8_t p0,
    uint8_t q0, uint8_t q1, uint8_t q2, uint8_t q3,
    uint8_t bS, uint8_t alpha, uint8_t beta, const uint8_t clip_tab[5],
    uint8_t& p2_n, uint8_t& p1_n, uint8_t& p0_n,
    uint8_t& q0_n, uint8_t& q1_n, uint8_t& q2_n
) {
#pragma HLS INLINE
    p2_n = p2; p1_n = p1; p0_n = p0;
    q0_n = q0; q1_n = q1; q2_n = q2;

    if (bS == 0) return;

    ap_uint<9> diff0  = abs_diff_u8(p0, q0);
    ap_uint<9> diff_p = abs_diff_u8(p1, p0);
    ap_uint<9> diff_q = abs_diff_u8(q1, q0);

    if (diff0 >= alpha || diff_p >= beta || diff_q >= beta) return;

    if (bS == 4) {
        if (diff0 < ((alpha >> 2) + 2)) {
            bool ap = (abs_diff_u8(p2, p0) < beta);
            bool aq = (abs_diff_u8(q2, q0) < beta);
            ap_uint<10> rl0 = static_cast<ap_uint<10> >(p0) + static_cast<ap_uint<10> >(q0);

            if (ap) {
                p0_n = static_cast<uint8_t>((static_cast<ap_uint<12> >(q1) + ((static_cast<ap_uint<12> >(p1) + rl0) << 1) + static_cast<ap_uint<12> >(p2) + 4) >> 3);
                p1_n = static_cast<uint8_t>((static_cast<ap_uint<12> >(p2) + static_cast<ap_uint<12> >(p1) + rl0 + 2) >> 2);
                p2_n = static_cast<uint8_t>((((static_cast<ap_uint<12> >(p3) + static_cast<ap_uint<12> >(p2)) << 1) + static_cast<ap_uint<12> >(p2) + static_cast<ap_uint<12> >(p1) + rl0 + 4) >> 3);
            } else {
                p0_n = static_cast<uint8_t>(((static_cast<ap_uint<11> >(p1) << 1) + static_cast<ap_uint<11> >(p0) + static_cast<ap_uint<11> >(q1) + 2) >> 2);
            }

            if (aq) {
                q0_n = static_cast<uint8_t>((static_cast<ap_uint<12> >(p1) + ((static_cast<ap_uint<12> >(q1) + rl0) << 1) + static_cast<ap_uint<12> >(q2) + 4) >> 3);
                q1_n = static_cast<uint8_t>((static_cast<ap_uint<12> >(q2) + static_cast<ap_uint<12> >(q1) + rl0 + 2) >> 2);
                q2_n = static_cast<uint8_t>((((static_cast<ap_uint<12> >(q3) + static_cast<ap_uint<12> >(q2)) << 1) + static_cast<ap_uint<12> >(q2) + static_cast<ap_uint<12> >(q1) + rl0 + 4) >> 3);
            } else {
                q0_n = static_cast<uint8_t>(((static_cast<ap_uint<11> >(q1) << 1) + static_cast<ap_uint<11> >(q0) + static_cast<ap_uint<11> >(p1) + 2) >> 2);
            }
        } else {
            p0_n = static_cast<uint8_t>(((static_cast<ap_uint<11> >(p1) << 1) + static_cast<ap_uint<11> >(p0) + static_cast<ap_uint<11> >(q1) + 2) >> 2);
            q0_n = static_cast<uint8_t>(((static_cast<ap_uint<11> >(q1) << 1) + static_cast<ap_uint<11> >(q0) + static_cast<ap_uint<11> >(p1) + 2) >> 2);
        }
    } else {
        db_s13_t tc0 = static_cast<db_s13_t>(clip_tab[bS]);
        bool ap = (abs_diff_u8(p2, p0) < beta);
        bool aq = (abs_diff_u8(q2, q0) < beta);
        db_s13_t tc = tc0 + (ap ? db_s13_t(1) : db_s13_t(0)) + (aq ? db_s13_t(1) : db_s13_t(0));

        db_s13_t edge_diff = static_cast<db_s13_t>(q0) - static_cast<db_s13_t>(p0);
        db_s13_t p1_m_q1   = static_cast<db_s13_t>(p1) - static_cast<db_s13_t>(q1);
        db_s13_t dif = clip3_s13(-tc, tc, ((edge_diff << 2) + p1_m_q1 + db_s13_t(4)) >> 3);

        p0_n = clip1_s13(static_cast<db_s13_t>(p0) + dif);
        q0_n = clip1_s13(static_cast<db_s13_t>(q0) - dif);

        db_s13_t rl0 = (static_cast<db_s13_t>(p0) + static_cast<db_s13_t>(q0) + db_s13_t(1)) >> 1;
        if (ap && tc0 > 0) {
            db_s13_t dp1 = clip3_s13(-tc0, tc0, (static_cast<db_s13_t>(p2) + rl0 - (static_cast<db_s13_t>(p1) << 1)) >> 1);
            p1_n = clip1_s13(static_cast<db_s13_t>(p1) + dp1);
        }
        if (aq && tc0 > 0) {
            db_s13_t dq1 = clip3_s13(-tc0, tc0, (static_cast<db_s13_t>(q2) + rl0 - (static_cast<db_s13_t>(q1) << 1)) >> 1);
            q1_n = clip1_s13(static_cast<db_s13_t>(q1) + dq1);
        }
    }
}

// =====================================================================
// Chroma Edge Filter Core (H.264 §8.7.2.2 - §8.7.2.4)
// =====================================================================
static void filter_chroma_edge(
    uint8_t p1, uint8_t p0, uint8_t q0, uint8_t q1,
    uint8_t bS, uint8_t alpha, uint8_t beta, const uint8_t clip_tab[5],
    uint8_t& p0_n, uint8_t& q0_n
) {
#pragma HLS INLINE
    p0_n = p0;
    q0_n = q0;

    if (bS == 0) return;

    ap_uint<9> diff0  = abs_diff_u8(p0, q0);
    ap_uint<9> diff_p = abs_diff_u8(p1, p0);
    ap_uint<9> diff_q = abs_diff_u8(q1, q0);

    if (diff0 >= alpha || diff_p >= beta || diff_q >= beta) return;

    if (bS == 4) {
        p0_n = static_cast<uint8_t>(((static_cast<ap_uint<11> >(p1) << 1) + static_cast<ap_uint<11> >(p0) + static_cast<ap_uint<11> >(q1) + 2) >> 2);
        q0_n = static_cast<uint8_t>(((static_cast<ap_uint<11> >(q1) << 1) + static_cast<ap_uint<11> >(q0) + static_cast<ap_uint<11> >(p1) + 2) >> 2);
    } else {
        db_s13_t tc0 = static_cast<db_s13_t>(clip_tab[bS]);
        db_s13_t tc  = tc0 + db_s13_t(1);
        db_s13_t edge_diff = static_cast<db_s13_t>(q0) - static_cast<db_s13_t>(p0);
        db_s13_t p1_m_q1   = static_cast<db_s13_t>(p1) - static_cast<db_s13_t>(q1);
        db_s13_t dif = clip3_s13(-tc, tc, ((edge_diff << 2) + p1_m_q1 + db_s13_t(4)) >> 3);

        p0_n = clip1_s13(static_cast<db_s13_t>(p0) + dif);
        q0_n = clip1_s13(static_cast<db_s13_t>(q0) - dif);
    }
}

// =====================================================================
// Top-Level Deblocking Filter Implementation
// =====================================================================
void deblock_ip_top(
    hls::stream<ReconstructedMb>&    recon_in,
    hls::stream<DeblockMbMetadata>&  meta_in,
    hls::stream<DeblockedMb>&        deblock_out,
    hls::stream<DeblockFaultReport>& fault_out,
    hls::stream<DeblockDoneToken>&   done_out
) {
#pragma HLS INTERFACE mode=axis port=recon_in
#pragma HLS INTERFACE mode=axis port=meta_in
#pragma HLS INTERFACE mode=axis port=deblock_out
#pragma HLS INTERFACE mode=axis port=fault_out
#pragma HLS INTERFACE mode=axis port=done_out
#pragma HLS INTERFACE mode=ap_ctrl_none port=return

    // Line buffers for previous macroblock row (120 MBs wide)
    // latency=2 ensures RAMB18E2/RAMB36E2 internal output registers (DOA_REG=1)
    // break BRAM-read-to-deblock-filter critical paths at 180+ MHz.
    static uint8_t row_buf_y[120][16][16];
#pragma HLS bind_storage variable=row_buf_y type=ram_2p impl=bram latency=2
    static uint8_t row_buf_u[120][8][8];
#pragma HLS bind_storage variable=row_buf_u type=ram_2p impl=bram latency=2
    static uint8_t row_buf_v[120][8][8];
#pragma HLS bind_storage variable=row_buf_v type=ram_2p impl=bram latency=2
    static DeblockMbMetadata row_buf_meta[120];
#pragma HLS bind_storage variable=row_buf_meta type=ram_2p impl=bram latency=2

    // Left neighbor buffers (1 macroblock depth)
    static uint8_t left_y[16][16];
#pragma HLS ARRAY_PARTITION variable=left_y complete dim=2
    static uint8_t left_u[8][8];
#pragma HLS ARRAY_PARTITION variable=left_u complete dim=2
    static uint8_t left_v[8][8];
#pragma HLS ARRAY_PARTITION variable=left_v complete dim=2
    static DeblockMbMetadata left_meta;

    // Working buffers for current macroblock
    uint8_t curr_y[16][16];
#pragma HLS ARRAY_PARTITION variable=curr_y complete dim=2
    uint8_t curr_u[8][8];
#pragma HLS ARRAY_PARTITION variable=curr_u complete dim=2
    uint8_t curr_v[8][8];
#pragma HLS ARRAY_PARTITION variable=curr_v complete dim=2

    // Read inputs
    ReconstructedMb recon = recon_in.read();
    DeblockMbMetadata meta = meta_in.read();

    DeblockFaultCode fcode = DEBLOCK_FAULT_NONE;

    // Check framing & metadata alignment
    if (recon.frame_num != meta.frame_num || recon.mb_addr != meta.mb_addr) {
        fcode = DEBLOCK_FAULT_METADATA_UNAVAILABLE;
    }
    if (meta.mb_x >= 120 || meta.mb_y >= 68) {
        fcode = DEBLOCK_FAULT_CONTEXT_BUFFER_OVERRUN;
    }

    uint8_t mx = meta.mb_x;
    uint8_t my = meta.mb_y;

    // Load current macroblock pixels
LOAD_CURR_Y:
    for (int r = 0; r < 16; r++) {
#pragma HLS PIPELINE II=1
        for (int c = 0; c < 16; c++) {
            curr_y[r][c] = recon.recon_y[r][c];
        }
    }
LOAD_CURR_UV:
    for (int r = 0; r < 8; r++) {
#pragma HLS PIPELINE II=1
        for (int c = 0; c < 8; c++) {
            curr_u[r][c] = recon.recon_u[r][c];
            curr_v[r][c] = recon.recon_v[r][c];
        }
    }

    if (meta.disable_deblocking_filter_idc != 1) {
        // =============================================================
        // 1. VERTICAL EDGES (edge = 0..3)
        // =============================================================
    VERT_EDGE_LOOP:
        for (int edge = 0; edge < 4; edge++) {
            if (edge == 0 && mx == 0) {
                // Left picture boundary: skip edge 0
                continue;
            }

            if (edge == 0) {
                // Edge 0: Between left MB and curr MB
                int qp_p = left_meta.qp;
                int qp_q = meta.qp;
                int qp_avg = (qp_p + qp_q + 1) >> 1;
                int idxA = clip3(0, 51, qp_avg + meta.slice_alpha_c0_offset);
                int idxB = clip3(0, 51, qp_avg + meta.slice_beta_offset);
                uint8_t alpha = ALPHA_TABLE[idxA];
                uint8_t beta = BETA_TABLE[idxB];
                const uint8_t* ct = CLIP_TAB[idxA];

            VERT_E0_LUMA_ROW:
                for (int r = 0; r < 16; r++) {
#pragma HLS PIPELINE II=1
                    int blk_r = r >> 2;
                    uint8_t bS = compute_bs_luma(true, left_meta, meta, blk_r, 3, blk_r, 0);
                    if (bS > 4) fcode = DEBLOCK_FAULT_INVALID_BS;

                    uint8_t p0 = left_y[r][15];
                    uint8_t p1 = left_y[r][14];
                    uint8_t p2 = left_y[r][13];
                    uint8_t p3 = left_y[r][12];
                    uint8_t q0 = curr_y[r][0];
                    uint8_t q1 = curr_y[r][1];
                    uint8_t q2 = curr_y[r][2];
                    uint8_t q3 = curr_y[r][3];

                    uint8_t p2_n, p1_n, p0_n, q0_n, q1_n, q2_n;
                    filter_luma_edge(p3, p2, p1, p0, q0, q1, q2, q3, bS, alpha, beta, ct,
                                     p2_n, p1_n, p0_n, q0_n, q1_n, q2_n);

                    left_y[r][15] = p0_n;
                    left_y[r][14] = p1_n;
                    left_y[r][13] = p2_n;
                    curr_y[r][0]  = q0_n;
                    curr_y[r][1]  = q1_n;
                    curr_y[r][2]  = q2_n;
                }

                // Chroma vertical edge 0
                int qpc_p = QP_SCALE_CR[clip3(0, 51, qp_p + static_cast<int>(left_meta.chroma_qp_index_offset))];
                int qpc_q = QP_SCALE_CR[clip3(0, 51, qp_q + static_cast<int>(meta.chroma_qp_index_offset))];
                int qpc_avg = (qpc_p + qpc_q + 1) >> 1;
                int idxA_c = clip3(0, 51, qpc_avg + meta.slice_alpha_c0_offset);
                int idxB_c = clip3(0, 51, qpc_avg + meta.slice_beta_offset);
                uint8_t alpha_c = ALPHA_TABLE[idxA_c];
                uint8_t beta_c = BETA_TABLE[idxB_c];
                const uint8_t* ct_c = CLIP_TAB[idxA_c];

            VERT_E0_CHROMA_ROW:
                for (int r = 0; r < 8; r++) {
#pragma HLS PIPELINE II=1
                    int blk_r = r >> 1; // 4:2:0 chroma block corresponds to 2 luma rows
                    uint8_t bS_c = compute_bs_luma(true, left_meta, meta, blk_r, 3, blk_r, 0);

                    uint8_t u_p0_n, u_q0_n, v_p0_n, v_q0_n;
                    filter_chroma_edge(left_u[r][6], left_u[r][7], curr_u[r][0], curr_u[r][1],
                                       bS_c, alpha_c, beta_c, ct_c, u_p0_n, u_q0_n);
                    filter_chroma_edge(left_v[r][6], left_v[r][7], curr_v[r][0], curr_v[r][1],
                                       bS_c, alpha_c, beta_c, ct_c, v_p0_n, v_q0_n);

                    left_u[r][7] = u_p0_n;
                    curr_u[r][0] = u_q0_n;
                    left_v[r][7] = v_p0_n;
                    curr_v[r][0] = v_q0_n;
                }

                // Left MB is now done with all vertical and top edges! Stash into row buffer
                if (mx > 0) {
                STASH_ROW_Y:
                    for (int r = 0; r < 16; r++) {
#pragma HLS PIPELINE II=1
                        for (int c = 0; c < 16; c++) {
                            row_buf_y[mx - 1][r][c] = left_y[r][c];
                        }
                    }
                STASH_ROW_UV:
                    for (int r = 0; r < 8; r++) {
#pragma HLS PIPELINE II=1
                        for (int c = 0; c < 8; c++) {
                            row_buf_u[mx - 1][r][c] = left_u[r][c];
                            row_buf_v[mx - 1][r][c] = left_v[r][c];
                        }
                    }
                    row_buf_meta[mx - 1] = left_meta;
                }

            } else {
                // Internal vertical edges (edge 1, 2, 3 within curr)
                int qp_avg = meta.qp;
                int idxA = clip3(0, 51, qp_avg + meta.slice_alpha_c0_offset);
                int idxB = clip3(0, 51, qp_avg + meta.slice_beta_offset);
                uint8_t alpha = ALPHA_TABLE[idxA];
                uint8_t beta = BETA_TABLE[idxB];
                const uint8_t* ct = CLIP_TAB[idxA];
                int qx = edge << 2;
                int px = qx - 1;

            VERT_EINT_LUMA_ROW:
                for (int r = 0; r < 16; r++) {
#pragma HLS PIPELINE II=1
                    int blk_r = r >> 2;
                    uint8_t bS = compute_bs_luma(false, meta, meta, blk_r, edge - 1, blk_r, edge);
                    if (bS > 4) fcode = DEBLOCK_FAULT_INVALID_BS;

                    uint8_t p0 = curr_y[r][px];
                    uint8_t p1 = curr_y[r][px - 1];
                    uint8_t p2 = curr_y[r][px - 2];
                    uint8_t p3 = (px >= 3) ? curr_y[r][px - 3] : p2;
                    uint8_t q0 = curr_y[r][qx];
                    uint8_t q1 = curr_y[r][qx + 1];
                    uint8_t q2 = curr_y[r][qx + 2];
                    uint8_t q3 = (qx + 3 < 16) ? curr_y[r][qx + 3] : q2;

                    uint8_t p2_n, p1_n, p0_n, q0_n, q1_n, q2_n;
                    filter_luma_edge(p3, p2, p1, p0, q0, q1, q2, q3, bS, alpha, beta, ct,
                                     p2_n, p1_n, p0_n, q0_n, q1_n, q2_n);

                    curr_y[r][px]     = p0_n;
                    curr_y[r][px - 1] = p1_n;
                    curr_y[r][px - 2] = p2_n;
                    curr_y[r][qx]     = q0_n;
                    curr_y[r][qx + 1] = q1_n;
                    curr_y[r][qx + 2] = q2_n;
                }

                if (edge == 2) {
                    // Chroma internal edge at col 4
                    int qpc_avg = QP_SCALE_CR[clip3(0, 51, static_cast<int>(meta.qp) + static_cast<int>(meta.chroma_qp_index_offset))];
                    int idxA_c = clip3(0, 51, qpc_avg + meta.slice_alpha_c0_offset);
                    int idxB_c = clip3(0, 51, qpc_avg + meta.slice_beta_offset);
                    uint8_t alpha_c = ALPHA_TABLE[idxA_c];
                    uint8_t beta_c = BETA_TABLE[idxB_c];
                    const uint8_t* ct_c = CLIP_TAB[idxA_c];

                VERT_EINT_CHROMA_ROW:
                    for (int r = 0; r < 8; r++) {
#pragma HLS PIPELINE II=1
                        int blk_r = r >> 1;
                        uint8_t bS_c = compute_bs_luma(false, meta, meta, blk_r, 1, blk_r, 2);

                        uint8_t u_p0_n, u_q0_n, v_p0_n, v_q0_n;
                        filter_chroma_edge(curr_u[r][2], curr_u[r][3], curr_u[r][4], curr_u[r][5],
                                           bS_c, alpha_c, beta_c, ct_c, u_p0_n, u_q0_n);
                        filter_chroma_edge(curr_v[r][2], curr_v[r][3], curr_v[r][4], curr_v[r][5],
                                           bS_c, alpha_c, beta_c, ct_c, v_p0_n, v_q0_n);

                        curr_u[r][3] = u_p0_n;
                        curr_u[r][4] = u_q0_n;
                        curr_v[r][3] = v_p0_n;
                        curr_v[r][4] = v_q0_n;
                    }
                }
            }
        } // end vertical edges

        // =============================================================
        // 2. HORIZONTAL EDGES (edge = 0..3)
        // =============================================================
    HORIZ_EDGE_LOOP:
        for (int edge = 0; edge < 4; edge++) {
            if (edge == 0 && my == 0) {
                // Top picture boundary: skip edge 0
                continue;
            }

            if (edge == 0) {
                // Edge 0: Between row_buf (top MB) and curr MB
                DeblockMbMetadata top_meta = row_buf_meta[mx];
                int qp_p = top_meta.qp;
                int qp_q = meta.qp;
                int qp_avg = (qp_p + qp_q + 1) >> 1;
                int idxA = clip3(0, 51, qp_avg + meta.slice_alpha_c0_offset);
                int idxB = clip3(0, 51, qp_avg + meta.slice_beta_offset);
                uint8_t alpha = ALPHA_TABLE[idxA];
                uint8_t beta = BETA_TABLE[idxB];
                const uint8_t* ct = CLIP_TAB[idxA];

                // Stage filter results into non-aliased 1D arrays to break curr_y/row_buf_y RMW dependence
                uint8_t e0_p0[16], e0_p1[16], e0_p2[16];
                uint8_t e0_q0[16], e0_q1[16], e0_q2[16];
                bool e0_bad_bs = false;

            HORIZ_E0_LUMA_COL:
                for (int c = 0; c < 16; c++) {
#pragma HLS PIPELINE II=1
                    int blk_c = c >> 2;
                    uint8_t bS = compute_bs_luma(true, top_meta, meta, 3, blk_c, 0, blk_c);
                    if (bS > 4) e0_bad_bs = true;

                    uint8_t p0 = row_buf_y[mx][15][c];
                    uint8_t p1 = row_buf_y[mx][14][c];
                    uint8_t p2 = row_buf_y[mx][13][c];
                    uint8_t p3 = row_buf_y[mx][12][c];
                    uint8_t q0 = curr_y[0][c];
                    uint8_t q1 = curr_y[1][c];
                    uint8_t q2 = curr_y[2][c];
                    uint8_t q3 = curr_y[3][c];

                    uint8_t p2_n, p1_n, p0_n, q0_n, q1_n, q2_n;
                    filter_luma_edge(p3, p2, p1, p0, q0, q1, q2, q3, bS, alpha, beta, ct,
                                     p2_n, p1_n, p0_n, q0_n, q1_n, q2_n);

                    e0_p0[c] = p0_n; e0_p1[c] = p1_n; e0_p2[c] = p2_n;
                    e0_q0[c] = q0_n; e0_q1[c] = q1_n; e0_q2[c] = q2_n;
                }
                if (e0_bad_bs) fcode = DEBLOCK_FAULT_INVALID_BS;

            HORIZ_E0_LUMA_COMMIT:
                for (int c = 0; c < 16; c++) {
#pragma HLS PIPELINE II=1
                    row_buf_y[mx][15][c] = e0_p0[c];
                    row_buf_y[mx][14][c] = e0_p1[c];
                    row_buf_y[mx][13][c] = e0_p2[c];
                    curr_y[0][c]         = e0_q0[c];
                    curr_y[1][c]         = e0_q1[c];
                    curr_y[2][c]         = e0_q2[c];
                }

                // Chroma horizontal edge 0
                int qpc_p = QP_SCALE_CR[clip3(0, 51, qp_p + static_cast<int>(top_meta.chroma_qp_index_offset))];
                int qpc_q = QP_SCALE_CR[clip3(0, 51, qp_q + static_cast<int>(meta.chroma_qp_index_offset))];
                int qpc_avg = (qpc_p + qpc_q + 1) >> 1;
                int idxA_c = clip3(0, 51, qpc_avg + meta.slice_alpha_c0_offset);
                int idxB_c = clip3(0, 51, qpc_avg + meta.slice_beta_offset);
                uint8_t alpha_c = ALPHA_TABLE[idxA_c];
                uint8_t beta_c = BETA_TABLE[idxB_c];
                const uint8_t* ct_c = CLIP_TAB[idxA_c];

                uint8_t e0c_up0[8], e0c_uq0[8], e0c_vp0[8], e0c_vq0[8];

            HORIZ_E0_CHROMA_COL:
                for (int c = 0; c < 8; c++) {
#pragma HLS PIPELINE II=1
                    int blk_c = c >> 1;
                    uint8_t bS_c = compute_bs_luma(true, top_meta, meta, 3, blk_c, 0, blk_c);

                    uint8_t u_p0_n, u_q0_n, v_p0_n, v_q0_n;
                    filter_chroma_edge(row_buf_u[mx][6][c], row_buf_u[mx][7][c], curr_u[0][c], curr_u[1][c],
                                       bS_c, alpha_c, beta_c, ct_c, u_p0_n, u_q0_n);
                    filter_chroma_edge(row_buf_v[mx][6][c], row_buf_v[mx][7][c], curr_v[0][c], curr_v[1][c],
                                       bS_c, alpha_c, beta_c, ct_c, v_p0_n, v_q0_n);

                    e0c_up0[c] = u_p0_n; e0c_uq0[c] = u_q0_n;
                    e0c_vp0[c] = v_p0_n; e0c_vq0[c] = v_q0_n;
                }

            HORIZ_E0_CHROMA_COMMIT:
                for (int c = 0; c < 8; c++) {
#pragma HLS PIPELINE II=1
                    row_buf_u[mx][7][c] = e0c_up0[c];
                    curr_u[0][c]        = e0c_uq0[c];
                    row_buf_v[mx][7][c] = e0c_vp0[c];
                    curr_v[0][c]        = e0c_vq0[c];
                }

                // Top MB is now 100% complete and final! Emit to DPB!
                DeblockedMb top_mb;
                top_mb.frame_num  = meta.frame_num;
                top_mb.mb_addr    = (my - 1) * 120 + mx;
                top_mb.mb_x       = mx;
                top_mb.mb_y       = my - 1;
                top_mb.is_last_mb = false;
            EMIT_TOP_Y:
                for (int r = 0; r < 16; r++) {
#pragma HLS PIPELINE II=1
                    for (int c = 0; c < 16; c++) {
                        top_mb.pixel_y[r][c] = row_buf_y[mx][r][c];
                    }
                }
            EMIT_TOP_UV:
                for (int r = 0; r < 8; r++) {
#pragma HLS PIPELINE II=1
                    for (int c = 0; c < 8; c++) {
                        top_mb.pixel_u[r][c] = row_buf_u[mx][r][c];
                        top_mb.pixel_v[r][c] = row_buf_v[mx][r][c];
                    }
                }
                deblock_out.write(top_mb);

                DeblockDoneToken top_token;
                top_token.frame_num       = top_mb.frame_num;
                top_token.mb_addr         = top_mb.mb_addr;
                top_token.frame_completed = false;
                top_token.valid           = true;
                done_out.write(top_token);

            } else {
                // Internal horizontal edges (edge 1, 2, 3 within curr)
                int qp_avg = meta.qp;
                int idxA = clip3(0, 51, qp_avg + meta.slice_alpha_c0_offset);
                int idxB = clip3(0, 51, qp_avg + meta.slice_beta_offset);
                uint8_t alpha = ALPHA_TABLE[idxA];
                uint8_t beta = BETA_TABLE[idxB];
                const uint8_t* ct = CLIP_TAB[idxA];
                int qy = edge << 2;
                int py = qy - 1;

                uint8_t ei_p0[16], ei_p1[16], ei_p2[16];
                uint8_t ei_q0[16], ei_q1[16], ei_q2[16];
                bool ei_bad_bs = false;

            HORIZ_EINT_LUMA_COL:
                for (int c = 0; c < 16; c++) {
#pragma HLS PIPELINE II=1
                    int blk_c = c >> 2;
                    uint8_t bS = compute_bs_luma(false, meta, meta, edge - 1, blk_c, edge, blk_c);
                    if (bS > 4) ei_bad_bs = true;

                    uint8_t p0 = curr_y[py][c];
                    uint8_t p1 = curr_y[py - 1][c];
                    uint8_t p2 = curr_y[py - 2][c];
                    uint8_t p3 = (py >= 3) ? curr_y[py - 3][c] : p2;
                    uint8_t q0 = curr_y[qy][c];
                    uint8_t q1 = curr_y[qy + 1][c];
                    uint8_t q2 = curr_y[qy + 2][c];
                    uint8_t q3 = (qy + 3 < 16) ? curr_y[qy + 3][c] : q2;

                    uint8_t p2_n, p1_n, p0_n, q0_n, q1_n, q2_n;
                    filter_luma_edge(p3, p2, p1, p0, q0, q1, q2, q3, bS, alpha, beta, ct,
                                     p2_n, p1_n, p0_n, q0_n, q1_n, q2_n);

                    ei_p0[c] = p0_n; ei_p1[c] = p1_n; ei_p2[c] = p2_n;
                    ei_q0[c] = q0_n; ei_q1[c] = q1_n; ei_q2[c] = q2_n;
                }
                if (ei_bad_bs) fcode = DEBLOCK_FAULT_INVALID_BS;

            HORIZ_EINT_LUMA_COMMIT:
                for (int c = 0; c < 16; c++) {
#pragma HLS PIPELINE II=1
                    curr_y[py][c]     = ei_p0[c];
                    curr_y[py - 1][c] = ei_p1[c];
                    curr_y[py - 2][c] = ei_p2[c];
                    curr_y[qy][c]     = ei_q0[c];
                    curr_y[qy + 1][c] = ei_q1[c];
                    curr_y[qy + 2][c] = ei_q2[c];
                }

                if (edge == 2) {
                    // Chroma internal edge at row 4
                    int qpc_avg = QP_SCALE_CR[clip3(0, 51, static_cast<int>(meta.qp) + static_cast<int>(meta.chroma_qp_index_offset))];
                    int idxA_c = clip3(0, 51, qpc_avg + meta.slice_alpha_c0_offset);
                    int idxB_c = clip3(0, 51, qpc_avg + meta.slice_beta_offset);
                    uint8_t alpha_c = ALPHA_TABLE[idxA_c];
                    uint8_t beta_c = BETA_TABLE[idxB_c];
                    const uint8_t* ct_c = CLIP_TAB[idxA_c];

                    uint8_t eic_up0[8], eic_uq0[8], eic_vp0[8], eic_vq0[8];

                HORIZ_EINT_CHROMA_COL:
                    for (int c = 0; c < 8; c++) {
#pragma HLS PIPELINE II=1
                        int blk_c = c >> 1;
                        uint8_t bS_c = compute_bs_luma(false, meta, meta, 1, blk_c, 2, blk_c);

                        uint8_t u_p0_n, u_q0_n, v_p0_n, v_q0_n;
                        filter_chroma_edge(curr_u[2][c], curr_u[3][c], curr_u[4][c], curr_u[5][c],
                                           bS_c, alpha_c, beta_c, ct_c, u_p0_n, u_q0_n);
                        filter_chroma_edge(curr_v[2][c], curr_v[3][c], curr_v[4][c], curr_v[5][c],
                                           bS_c, alpha_c, beta_c, ct_c, v_p0_n, v_q0_n);

                        eic_up0[c] = u_p0_n; eic_uq0[c] = u_q0_n;
                        eic_vp0[c] = v_p0_n; eic_vq0[c] = v_q0_n;
                    }

                HORIZ_EINT_CHROMA_COMMIT:
                    for (int c = 0; c < 8; c++) {
#pragma HLS PIPELINE II=1
                        curr_u[3][c] = eic_up0[c];
                        curr_u[4][c] = eic_uq0[c];
                        curr_v[3][c] = eic_vp0[c];
                        curr_v[4][c] = eic_vq0[c];
                    }
                }
            }
        } // end horizontal edges
    } // end if (filter enabled)

    // Update left neighbor buffers for next macroblock in row
UPDATE_LEFT_Y:
    for (int r = 0; r < 16; r++) {
#pragma HLS PIPELINE II=1
        for (int c = 0; c < 16; c++) {
            left_y[r][c] = curr_y[r][c];
        }
    }
UPDATE_LEFT_UV:
    for (int r = 0; r < 8; r++) {
#pragma HLS PIPELINE II=1
        for (int c = 0; c < 8; c++) {
            left_u[r][c] = curr_u[r][c];
            left_v[r][c] = curr_v[r][c];
        }
    }
    left_meta = meta;

    // Rightmost MB of a row: stash into row buffer
    if (mx == 119) {
    STASH_ROW119_Y:
        for (int r = 0; r < 16; r++) {
#pragma HLS PIPELINE II=1
            for (int c = 0; c < 16; c++) {
                row_buf_y[119][r][c] = left_y[r][c];
            }
        }
    STASH_ROW119_UV:
        for (int r = 0; r < 8; r++) {
#pragma HLS PIPELINE II=1
            for (int c = 0; c < 8; c++) {
                row_buf_u[119][r][c] = left_u[r][c];
                row_buf_v[119][r][c] = left_v[r][c];
            }
        }
        row_buf_meta[119] = left_meta;
    }

    // =================================================================
    // End of Frame Flush: Emit all 120 MBs of row 67
    // =================================================================
    if (meta.mb_addr == 8159) {
    FLUSH_ROW67:
        for (int fx = 0; fx < 120; fx++) {
            DeblockedMb last_row_mb;
            last_row_mb.frame_num  = meta.frame_num;
            last_row_mb.mb_addr    = 67 * 120 + fx;
            last_row_mb.mb_x       = fx;
            last_row_mb.mb_y       = 67;
            last_row_mb.is_last_mb = (fx == 119);

        FLUSH_Y:
            for (int r = 0; r < 16; r++) {
#pragma HLS PIPELINE II=1
                for (int c = 0; c < 16; c++) {
                    last_row_mb.pixel_y[r][c] = row_buf_y[fx][r][c];
                }
            }
        FLUSH_UV:
            for (int r = 0; r < 8; r++) {
#pragma HLS PIPELINE II=1
                for (int c = 0; c < 8; c++) {
                    last_row_mb.pixel_u[r][c] = row_buf_u[fx][r][c];
                    last_row_mb.pixel_v[r][c] = row_buf_v[fx][r][c];
                }
            }
            deblock_out.write(last_row_mb);

            DeblockDoneToken last_token;
            last_token.frame_num       = meta.frame_num;
            last_token.mb_addr         = last_row_mb.mb_addr;
            last_token.frame_completed = (fx == 119);
            last_token.valid           = true;
            done_out.write(last_token);
        }
    }

    // Emit fault report
    DeblockFaultReport report;
    report.frame_num  = meta.frame_num;
    report.mb_addr    = meta.mb_addr;
    report.fault_code = fcode;
    fault_out.write(report);
}
