// mc_egress_adapter.cpp — Implementation of Module 09 Streaming Egress Adapter
//
// Drives the Module 09 -> Module 10 streaming interface.
//

#include "mc_egress_adapter.h"

void motion_comp_egress_adapter(
    const McMbMeta&           mb_in,
    const MvPredInput&        mv_pred_in,
    const MvPredInput&        mv_pred_in_p1,
    const MvPredInput&        mv_pred_in_p2,
    const MvPredInput&        mv_pred_in_p3,
    McPartShape               part_shape,
    bool                      is_skip,
    bool                      a_avail,
    bool                      b_avail,
    const uint8_t             ref_luma[MC_LUMA_TILE][MC_LUMA_TILE],
    const uint8_t             ref_chroma_u[MC_CHROMA_TILE][MC_CHROMA_TILE],
    const uint8_t             ref_chroma_v[MC_CHROMA_TILE][MC_CHROMA_TILE],
    uint8_t                   qp,
    hls::stream<PredictedMb>& pred_mb_out,
    hls::stream<MbTuser>&     tuser_out,
    hls::stream<McOutTuser>&  mc_tuser_out
) {
#pragma HLS INLINE off

    uint8_t pred_y[16][16];
    uint8_t pred_u[8][8];
    uint8_t pred_v[8][8];
#pragma HLS ARRAY_PARTITION variable=ref_luma complete dim=2
#pragma HLS ARRAY_PARTITION variable=ref_chroma_u complete dim=2
#pragma HLS ARRAY_PARTITION variable=ref_chroma_v complete dim=2
#pragma HLS ARRAY_PARTITION variable=pred_y complete dim=2
#pragma HLS ARRAY_PARTITION variable=pred_u complete dim=2
#pragma HLS ARRAY_PARTITION variable=pred_v complete dim=2
    uint32_t frame_num_out = 0;
    uint16_t mb_addr_out = 0;
    bool is_intra_out = false;
    MotionVector mv_out{0, 0};
    MotionVector mv_out_p1{0, 0};

    // Execute genuine core motion compensation
    motion_comp_mb16x16_top(
        mb_in,
        mv_pred_in,
        mv_pred_in_p1,
        mv_pred_in_p2,
        mv_pred_in_p3,
        part_shape,
        is_skip,
        a_avail,
        b_avail,
        ref_luma,
        ref_chroma_u,
        ref_chroma_v,
        pred_y,
        pred_u,
        pred_v,
        frame_num_out,
        mb_addr_out,
        is_intra_out,
        mv_out,
        mv_out_p1
    );

    mc_pack_egress_streams(
        frame_num_out,
        mb_addr_out,
        is_skip,
        qp,
        mv_out,
        mv_out_p1,
        part_shape,
        pred_y,
        pred_u,
        pred_v,
        pred_mb_out,
        tuser_out,
        mc_tuser_out
    );
}

void mc_pack_egress_streams(
    uint32_t frame_num,
    uint16_t mb_addr,
    bool is_skip,
    uint8_t qp,
    const MotionVector& mv0,
    const MotionVector& mv1,
    McPartShape part_shape,
    const uint8_t pred_y[16][16],
    const uint8_t pred_u[8][8],
    const uint8_t pred_v[8][8],
    hls::stream<PredictedMb>& pred_mb_out,
    hls::stream<MbTuser>&     tuser_out,
    hls::stream<McOutTuser>&  mc_tuser_out
) {
#pragma HLS INLINE off
#pragma HLS ARRAY_PARTITION variable=pred_y complete dim=2
#pragma HLS ARRAY_PARTITION variable=pred_u complete dim=2
#pragma HLS ARRAY_PARTITION variable=pred_v complete dim=2

    // 1. Pack PredictedMb via shift-register rows (eliminates pmb_pred_y RAM + 4.999ns FSM CE fanout)
    PredictedMb pmb;
#pragma HLS ARRAY_PARTITION variable=pmb.pred_y complete dim=0
#pragma HLS ARRAY_PARTITION variable=pmb.pred_u complete dim=0
#pragma HLS ARRAY_PARTITION variable=pmb.pred_v complete dim=0

PACK_LUMA_ROW:
    for (int r = 0; r < 16; r++) {
#pragma HLS PIPELINE II=1
        for (int k = 0; k < 15; k++) {
#pragma HLS UNROLL
            for (int c = 0; c < 16; c++) {
#pragma HLS UNROLL
                pmb.pred_y[k][c] = pmb.pred_y[k + 1][c];
            }
        }
        for (int c = 0; c < 16; c++) {
#pragma HLS UNROLL
            pmb.pred_y[15][c] = pred_y[r][c];
        }
    }
PACK_CHROMA_ROW:
    for (int r = 0; r < 8; r++) {
#pragma HLS PIPELINE II=1
        for (int k = 0; k < 7; k++) {
#pragma HLS UNROLL
            for (int c = 0; c < 8; c++) {
#pragma HLS UNROLL
                pmb.pred_u[k][c] = pmb.pred_u[k + 1][c];
                pmb.pred_v[k][c] = pmb.pred_v[k + 1][c];
            }
        }
        for (int c = 0; c < 8; c++) {
#pragma HLS UNROLL
            pmb.pred_u[7][c] = pred_u[r][c];
            pmb.pred_v[7][c] = pred_v[r][c];
        }
    }
    pred_mb_out.write(pmb);

    // 2. Pack MbTuser sideband control
    MbTuser tuser;
    tuser.block_id = 0;
    tuser.mb_x = static_cast<uint8_t>(mb_addr % 120);
    tuser.mb_y = static_cast<uint8_t>(mb_addr / 120);
    tuser.is_intra = false;
    tuser.is_skip = is_skip;
    tuser.qp = qp;
    tuser.is_i16 = false;
    tuser.is_last_block = false;
    tuser_out.write(tuser);

    // 3. Pack McOutTuser metadata
    McOutTuser mc_tuser;
    mc_tuser.frame_num  = frame_num;
    mc_tuser.mb_addr    = mb_addr;
    mc_tuser.is_skip    = is_skip;
    mc_tuser.is_intra   = false;
    mc_tuser.mv0_x      = mv0.mvx;
    mc_tuser.mv0_y      = mv0.mvy;
    mc_tuser.mv1_x      = mv1.mvx;
    mc_tuser.mv1_y      = mv1.mvy;
    mc_tuser.part_shape = static_cast<uint8_t>(part_shape);
    mc_tuser_out.write(mc_tuser);
}
