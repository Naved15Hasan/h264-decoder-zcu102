#include "iqit_ip_top.h"

void iqit_top(hls::stream<CavlcAxiStreamBeat> &in_stream,
              uint32_t frame_num,
              int8_t chroma_qp_index_offset,
              MacroblockResidual &out_res) {
#pragma HLS INTERFACE axis register_mode=both register port=in_stream depth=64
#pragma HLS INTERFACE ap_ctrl_hs port=return
    IqitIpTop ip;
    ip.process_macroblock_stream(in_stream, frame_num, out_res, chroma_qp_index_offset);
}
