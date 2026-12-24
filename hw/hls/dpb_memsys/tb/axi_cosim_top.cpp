#include "../../deblock/src/deblock_filter.h"
#include "../src/dpb_types.h"
#include "../src/dpb_fsm.h"
#include "../src/dpb_engines.h"
#include "../../motioncomp/src/motion_comp_top.h"
#include <hls_stream.h>

#define _VSTR2(x) #x
#define _VSTR(x) _VSTR2(x)
#ifdef VERIF_ROOT
#define VERIF_PATH_ROOT _VSTR(VERIF_ROOT)
#else
#define VERIF_PATH_ROOT "../../../../verif"
#endif

void dpb_memsys_ip_top(
    hls::stream<DeblockedMb>& deblock_stream,
    hls::stream<DpbPixelBeat>& display_stream,
    hls::stream<DpbVsyncToken>& vsync_stream,
    ap_uint<128>* m_axi_wb,
    ap_uint<128>* m_axi_disp,
    uint32_t& out_ref_slot_base,
    DpbFaultCode& fault_out
);

void axi_cosim_top(
    hls::stream<DeblockedMb>& deblock_stream,
    const McMbMeta&            mb_in,
    const MvPredInput&         mv_pred_in,
    const MvPredInput&         mv_pred_in_p1,
    McPartShape                part_shape,
    bool                       is_skip,
    bool                       a_avail,
    bool                       b_avail,
    uint8_t                    qp,
    hls::stream<PredictedMb>&  pred_mb_out,
    hls::stream<MbTuser>&      tuser_out,
    hls::stream<McOutTuser>&   mc_tuser_out,
    ap_uint<128>*              m_axi_wb,
    ap_uint<128>*              m_axi_disp,
    ap_uint<128>*              m_axi_mc
) {
#pragma HLS INTERFACE m_axi port=m_axi_wb depth=2000000 bundle=gmem_wb
#pragma HLS INTERFACE m_axi port=m_axi_disp depth=2000000 bundle=gmem_disp
#pragma HLS INTERFACE m_axi port=m_axi_mc depth=2000000 bundle=gmem_mc
#pragma HLS INTERFACE axis port=deblock_stream
#pragma HLS INTERFACE axis port=pred_mb_out
#pragma HLS INTERFACE axis port=tuser_out
#pragma HLS INTERFACE axis port=mc_tuser_out
#pragma HLS INTERFACE ap_ctrl_hs port=return

    hls::stream<DpbPixelBeat> dummy_display_stream;
    hls::stream<DpbVsyncToken> dummy_vsync_stream;
    uint32_t ref_slot_base = 0;
    DpbFaultCode fault;

    dummy_vsync_stream.write(DpbVsyncToken{});
    while (!deblock_stream.empty()) {
        dpb_memsys_ip_top(deblock_stream, dummy_display_stream, dummy_vsync_stream, m_axi_wb, m_axi_disp, ref_slot_base, fault);
        // drain dummy stream to avoid warnings
        while (!dummy_display_stream.empty()) {
            dummy_display_stream.read();
        }
    }

    if (mb_in.mb_addr != 9999) {
        motion_comp_top(
            m_axi_mc,
            ref_slot_base,
            ref_slot_base + 2088960,
            ref_slot_base + 2611200,
            mb_in, mv_pred_in, mv_pred_in_p1, mv_pred_in, mv_pred_in,
            part_shape, is_skip, a_avail, b_avail,
            qp, pred_mb_out, tuser_out, mc_tuser_out
        );
    }
}
