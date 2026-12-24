#include <ap_int.h>
#include <hls_stream.h>
#include "exp_golomb.h"

void sps_parser_top(
    hls::stream<ap_uint<8>> &in_stream,
    // Note: Returning raw _minus1 values is intentional. The downstream caller 
    // is strictly responsible for adding +1 to these dimensions to compute 
    // the final FrameWidthInMbs and FrameHeightInMbs.
    ap_uint<32> &out_pic_width_in_mbs_minus1,
    ap_uint<32> &out_pic_height_in_map_units_minus1,
    ap_uint<1>  &out_frame_mbs_only_flag,
    ap_uint<1>  &out_frame_cropping_flag,
    ap_uint<32> &out_crop_left,
    ap_uint<32> &out_crop_right,
    ap_uint<32> &out_crop_top,
    ap_uint<32> &out_crop_bottom,
    ap_uint<1>  &out_sps_fault
) {
#pragma HLS INTERFACE axis port=in_stream
#pragma HLS INTERFACE ap_vld port=out_pic_width_in_mbs_minus1
#pragma HLS INTERFACE ap_vld port=out_pic_height_in_map_units_minus1
#pragma HLS INTERFACE ap_vld port=out_frame_mbs_only_flag
#pragma HLS INTERFACE ap_vld port=out_frame_cropping_flag
#pragma HLS INTERFACE ap_vld port=out_crop_left
#pragma HLS INTERFACE ap_vld port=out_crop_right
#pragma HLS INTERFACE ap_vld port=out_crop_top
#pragma HLS INTERFACE ap_vld port=out_crop_bottom
#pragma HLS INTERFACE ap_vld port=out_sps_fault

    // Safe default to ensure it's not left in an undefined state
    out_sps_fault = 0;

    BitState state;
    state.buffer = 0;
    state.bits_left = 0;
    state.stream = &in_stream;
    
    ap_uint<8> profile_idc = read_bits(state, 8);
    ap_uint<8> constraint_set = read_bits(state, 8);
    ap_uint<8> level_idc = read_bits(state, 8);
    ap_uint<32> seq_parameter_set_id = ue_v(state);
    ap_uint<32> log2_max_frame_num_minus4 = ue_v(state);
    ap_uint<32> pic_order_cnt_type = ue_v(state);
    
    if (pic_order_cnt_type == 0) {
        ue_v(state); // log2_max_pic_order_cnt_lsb_minus4
    } else if (pic_order_cnt_type == 1) {
        out_sps_fault = 1;
        return; // Abort immediately, unsupported type would corrupt alignment
    }
    
    ue_v(state); // max_num_ref_frames
    read_bits(state, 1); // gaps_in_frame_num_value_allowed_flag
    
    out_pic_width_in_mbs_minus1 = ue_v(state);
    out_pic_height_in_map_units_minus1 = ue_v(state);
    out_frame_mbs_only_flag = read_bits(state, 1);
    
    if (out_frame_mbs_only_flag == 0) {
        out_sps_fault = 1;
        return; // Abort immediately, interlaced parsing logic not implemented
    }
    
    read_bits(state, 1); // direct_8x8_inference_flag
    out_frame_cropping_flag = read_bits(state, 1);
    
    if (out_frame_cropping_flag) {
        out_crop_left = ue_v(state);
        out_crop_right = ue_v(state);
        out_crop_top = ue_v(state);
        out_crop_bottom = ue_v(state);
    } else {
        out_crop_left = 0;
        out_crop_right = 0;
        out_crop_top = 0;
        out_crop_bottom = 0;
    }
}
