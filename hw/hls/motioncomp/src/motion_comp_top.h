// motion_comp_top.h — Module 09: Motion Compensation IP Top Level Wrapper
//
// Integrates:
// 1. mc_fetch_engine: DDR4 AXI-MM Master fetch with Clause 8.4.2.2.1 picture edge clamping
// 2. On-chip BRAM reference tile buffer: 21x21 luma, 9x9 Cb, 9x9 Cr
// 3. motion_comp_mb16x16_top: sub-pel interpolation and MV reconstruction
// 4. mc_egress_adapter: ratified streaming output to Module 10 (hls::stream<PredictedMb>,
//    hls::stream<MbTuser>, hls::stream<McOutTuser>)
//
// Conforms to:
// - MC read master interface
// - Reference frame buffer organization
// - Module 09 -> Module 10 streaming egress interface
//
#pragma once

#include "motion_comp.h"
#include "mc_fetch_engine.h"
#include "mc_egress_adapter.h"
#include "../../common/h264_common_types.h"
#include "../../common/hls_compat.h"

void motion_comp_top(
    hls::burst_maxi<ap_uint<256>>  ddr4_mem,
    uint64_t                   ref_luma_base,
    uint64_t                   ref_cb_base,
    uint64_t                   ref_cr_base,
    const McMbMeta&            mb_in,
    const MvPredInput&         mv_pred_in,
    const MvPredInput&         mv_pred_in_p1,
    const MvPredInput&         mv_pred_in_p2,
    const MvPredInput&         mv_pred_in_p3,
    McPartShape                part_shape,
    bool                       is_skip,
    bool                       a_avail,
    bool                       b_avail,
    uint8_t                    qp,
    hls::stream<PredictedMb>&  pred_mb_out,
    hls::stream<MbTuser>&      tuser_out,
    hls::stream<McOutTuser>&   mc_tuser_out
);


