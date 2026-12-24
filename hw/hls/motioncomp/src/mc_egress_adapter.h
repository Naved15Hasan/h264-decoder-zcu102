// mc_egress_adapter.h — Module 09: Motion Compensation Streaming Egress Adapter
//
// Wraps motion_comp_mb16x16_top and converts its planar array outputs and scalar
// metadata into standard AXI4-Stream FIFOs (hls::stream<>) for the
// Module 09 -> Module 10 interface:
//
// 1. hls::stream<PredictedMb>& pred_mb_out:
//    Carries 16x16 luma prediction and 8x8 Cb/Cr chroma predictions (3,072 bits/beat).
// 2. hls::stream<MbTuser>& tuser_out:
//    Carries per-macroblock control signals (is_intra=false, is_skip, qp, coords).
// 3. hls::stream<McOutTuser>& mc_tuser_out:
//    Carries partition MVs (mv0, mv1) and part_shape for debug/trace/downstream logging.
//
#pragma once

#include "motion_comp.h"
#include "../../common/h264_common_types.h"
#include "../../common/hls_compat.h"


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
);

inline void motion_comp_egress_adapter(
    const McMbMeta&           mb_in,
    const MvPredInput&        mv_pred_in,
    const MvPredInput&        mv_pred_in_p1,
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
    motion_comp_egress_adapter(
        mb_in, mv_pred_in, mv_pred_in_p1, mv_pred_in, mv_pred_in,
        part_shape, is_skip, a_avail, b_avail,
        ref_luma, ref_chroma_u, ref_chroma_v,
        qp, pred_mb_out, tuser_out, mc_tuser_out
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
);
