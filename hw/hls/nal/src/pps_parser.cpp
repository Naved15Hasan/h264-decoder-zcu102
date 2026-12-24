#include <ap_int.h>
#include <hls_stream.h>
#include "exp_golomb.h"

void pps_parser_top(
    hls::stream<ap_uint<8>> &in_stream,
    ap_uint<32> &out_pps_id,
    ap_uint<32> &out_sps_id,
    ap_uint<1>  &out_entropy_coding_mode_flag,
    ap_uint<32> &out_num_ref_idx_l0_active_minus1,
    ap_uint<32> &out_num_ref_idx_l1_active_minus1,
    ap_uint<1>  &out_weighted_pred_flag,
    ap_uint<2>  &out_weighted_bipred_idc,
    ap_int<32>  &out_pic_init_qp_minus26,
    ap_uint<1>  &out_deblocking_filter_control_present_flag,
    ap_uint<1>  &out_constrained_intra_pred_flag,
    ap_uint<1>  &out_redundant_pic_cnt_present_flag,
    ap_uint<1>  &out_pps_fault
) {
#pragma HLS INTERFACE axis port=in_stream
#pragma HLS INTERFACE ap_vld port=out_pps_id
#pragma HLS INTERFACE ap_vld port=out_sps_id
#pragma HLS INTERFACE ap_vld port=out_entropy_coding_mode_flag
#pragma HLS INTERFACE ap_vld port=out_num_ref_idx_l0_active_minus1
#pragma HLS INTERFACE ap_vld port=out_num_ref_idx_l1_active_minus1
#pragma HLS INTERFACE ap_vld port=out_weighted_pred_flag
#pragma HLS INTERFACE ap_vld port=out_weighted_bipred_idc
#pragma HLS INTERFACE ap_vld port=out_pic_init_qp_minus26
#pragma HLS INTERFACE ap_vld port=out_deblocking_filter_control_present_flag
#pragma HLS INTERFACE ap_vld port=out_constrained_intra_pred_flag
#pragma HLS INTERFACE ap_vld port=out_redundant_pic_cnt_present_flag
#pragma HLS INTERFACE ap_vld port=out_pps_fault

    out_pps_fault = 0; // Default safe state

    BitState state;
    state.buffer = 0;
    state.bits_left = 0;
    state.stream = &in_stream;

    out_pps_id = ue_v(state);
    out_sps_id = ue_v(state);
    out_entropy_coding_mode_flag = read_bits(state, 1);
    read_bits(state, 1); // bottom_field_pic_order_in_frame_present_flag
    
    ap_uint<32> num_slice_groups_minus1 = ue_v(state);
    if (num_slice_groups_minus1 > 0) {
        out_pps_fault = 1;
        return; // Complex slice group map types are not supported.
    }
    
    out_num_ref_idx_l0_active_minus1 = ue_v(state);
    out_num_ref_idx_l1_active_minus1 = ue_v(state);
    
    out_weighted_pred_flag = read_bits(state, 1);
    out_weighted_bipred_idc = read_bits(state, 2);
    
    out_pic_init_qp_minus26 = se_v(state);
    se_v(state); // pic_init_qs_minus26
    se_v(state); // chroma_qp_index_offset
    
    out_deblocking_filter_control_present_flag = read_bits(state, 1);
    out_constrained_intra_pred_flag = read_bits(state, 1);
    out_redundant_pic_cnt_present_flag = read_bits(state, 1);
    
    // KNOWN LIMITATION:
    // We strictly stop parsing here.
    // H.264 specifies that if more_rbsp_data() is true, optional extensions
    // follow (transform_8x8_mode_flag, pic_scaling_matrix_present_flag, etc).
    // Since more_rbsp_data() requires precise knowledge of the NAL unit boundary
    // and trailing bits (which this block currently does not track), we do not
    // silently guess. We explicitly halt at redundant_pic_cnt_present_flag.
}
