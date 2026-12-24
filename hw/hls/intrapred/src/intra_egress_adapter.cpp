// intra_egress_adapter.cpp — Implementation of Module 08 Streaming Egress Adapter
//
// Drives the Module 08 -> Module 10 streaming interface.
//

#include "intra_egress_adapter.h"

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
) {
#pragma HLS INLINE off

    MbPrediction pred_out;
    uint8_t recon_y_out[16][16];

    // Execute genuine core intra prediction (and self-hosted I_4x4 reconstruction)
    intra_pred_mb_top(
        mb_id,
        mode_info,
        mb_ctx_16,
        mb_ctx_chroma_u,
        mb_ctx_chroma_v,
        residual_y,
        fault_code,
        pred_out,
        recon_y_out
    );

    // 1. Pack PredictedMb (3,072 bits payload)
    PredictedMb pmb;
PACK_LUMA_ROW:
    for (int r = 0; r < 16; r++) {
#pragma HLS PIPELINE II=1
    PACK_LUMA_COL:
        for (int c = 0; c < 16; c++) {
            if (mode_info.is_i16) {
                // I_16x16: normal prediction plane
                pmb.pred_y[r][c] = pred_out.pred_y[r][c];
            } else {
                // I_4x4: self-reconstructed luma per §5.3 framing exception
                pmb.pred_y[r][c] = recon_y_out[r][c];
            }
        }
    }
PACK_CHROMA_ROW:
    for (int r = 0; r < 8; r++) {
#pragma HLS PIPELINE II=1
    PACK_CHROMA_COL:
        for (int c = 0; c < 8; c++) {
            pmb.pred_u[r][c] = pred_out.pred_u[r][c];
            pmb.pred_v[r][c] = pred_out.pred_v[r][c];
        }
    }
    pred_mb_out.write(pmb);

    // 2. Pack MbTuser sideband control
    MbTuser tuser;
    tuser.block_id = 0;
    tuser.mb_x = static_cast<uint8_t>(mb_id.mb_addr % 120);
    tuser.mb_y = static_cast<uint8_t>(mb_id.mb_addr / 120);
    tuser.is_intra = true;
    tuser.is_skip = false;
    tuser.qp = qp;
    tuser.is_i16 = mode_info.is_i16;
    tuser.is_last_block = false;
    tuser_out.write(tuser);
}
