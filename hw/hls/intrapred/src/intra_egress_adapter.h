// intra_egress_adapter.h — Module 08: Intra Prediction Streaming Egress Adapter
//
// Wraps intra_pred_mb_top and converts its outputs into standard AXI4-Stream
// FIFOs (hls::stream<>) for the Module 08 -> Module 10 interface:
//
// 1. hls::stream<PredictedMb>& pred_mb_out:
//    - For I_16x16: carries intra 16x16 luma prediction and 8x8 chroma predictions.
//    - For I_4x4: carries self-reconstructed luma in pred_y (the I_4x4 framing exception)
//      and 8x8 chroma predictions in pred_u/pred_v.
// 2. hls::stream<MbTuser>& tuser_out:
//    - Carries is_intra=true, is_i16 (true for I_16x16, false for I_4x4), qp, coordinates.
//
#pragma once

#include "intra_pred.h"
#include "../../common/h264_common_types.h"
#include "../../common/hls_compat.h"

void intra_pred_egress_adapter(
    const MbId&               mb_id,
    IntraModeInfo&            mode_info,
    const Neighbor16Ctx&      mb_ctx_16,
    const NeighborChroma8Ctx& mb_ctx_chroma_u,
    const NeighborChroma8Ctx& mb_ctx_chroma_v,
    const int16_t             residual_y[16][16],
    IqitFaultCode             fault_code,
    uint8_t                   qp,
    hls::stream<PredictedMb>& pred_mb_out,
    hls::stream<MbTuser>&     tuser_out
);
