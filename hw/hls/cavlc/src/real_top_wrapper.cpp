#include "cavlc_ip_top.h"

uint32_t cavlc_top(hls::stream<uint8_t> &slice_data_stream,
                   uint32_t slice_size_bytes,
                   uint32_t initial_bit_pos,
                   const SliceContext &ctx,
                   uint32_t frame_num,
                   hls::stream<CavlcAxiStreamBeat> &out_stream,
                   hls::stream<ap_uint<256>> &meta_stream) {
#pragma HLS INTERFACE axis port=slice_data_stream register_mode=both register depth=10000
#pragma HLS INTERFACE axis port=out_stream register_mode=both register depth=5000
#pragma HLS INTERFACE axis port=meta_stream register_mode=both register depth=1000
#pragma HLS INTERFACE ap_ctrl_hs port=return

    CavlcIpTop ip;
    ip.decode_slice_stream(slice_data_stream, slice_size_bytes, initial_bit_pos, ctx, frame_num, out_stream, meta_stream);
    return (uint32_t)ip.get_fault();
}

