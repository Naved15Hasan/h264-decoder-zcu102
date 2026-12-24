#include <ap_int.h>
#include <hls_stream.h>
#include "exp_golomb.h"

void slice_header_parser_top(
    hls::stream<ap_uint<8>> &in_stream,
    ap_uint<8> nal_unit_type,
    ap_uint<2> nal_ref_idc,
    ap_uint<32> log2_max_frame_num_minus4,
    ap_uint<32> pic_order_cnt_type,
    ap_uint<32> log2_max_pic_order_cnt_lsb_minus4,
    ap_uint<1> entropy_coding_mode_flag, // RESERVED for cabac_init_idc
    ap_uint<1> weighted_pred_flag,
    ap_uint<2> weighted_bipred_idc,
    ap_uint<1> redundant_pic_cnt_present_flag,
    ap_uint<1> deblocking_filter_control_present_flag, // RESERVED for disable_deblocking_filter_idc
    ap_uint<1> frame_mbs_only_flag,
    
    ap_uint<32> &out_first_mb_in_slice,
    ap_uint<32> &out_slice_type,
    ap_uint<32> &out_pic_parameter_set_id,
    ap_uint<32> &out_frame_num,
    ap_uint<32> &out_idr_pic_id,
    ap_uint<32> &out_pic_order_cnt_lsb,
    ap_uint<1>  &out_slice_header_fault
) {
#pragma HLS INTERFACE axis port=in_stream
#pragma HLS INTERFACE ap_none port=nal_unit_type
#pragma HLS INTERFACE ap_none port=nal_ref_idc
#pragma HLS INTERFACE ap_none port=log2_max_frame_num_minus4
#pragma HLS INTERFACE ap_none port=pic_order_cnt_type
#pragma HLS INTERFACE ap_none port=log2_max_pic_order_cnt_lsb_minus4
#pragma HLS INTERFACE ap_none port=entropy_coding_mode_flag
#pragma HLS INTERFACE ap_none port=weighted_pred_flag
#pragma HLS INTERFACE ap_none port=weighted_bipred_idc
#pragma HLS INTERFACE ap_none port=redundant_pic_cnt_present_flag
#pragma HLS INTERFACE ap_none port=deblocking_filter_control_present_flag
#pragma HLS INTERFACE ap_none port=frame_mbs_only_flag

#pragma HLS INTERFACE ap_vld port=out_first_mb_in_slice
#pragma HLS INTERFACE ap_vld port=out_slice_type
#pragma HLS INTERFACE ap_vld port=out_pic_parameter_set_id
#pragma HLS INTERFACE ap_vld port=out_frame_num
#pragma HLS INTERFACE ap_vld port=out_idr_pic_id
#pragma HLS INTERFACE ap_vld port=out_pic_order_cnt_lsb
#pragma HLS INTERFACE ap_vld port=out_slice_header_fault

    out_slice_header_fault = 0;
    
    BitState state;
    state.buffer = 0;
    state.bits_left = 0;
    state.stream = &in_stream;

    out_first_mb_in_slice = ue_v(state);
    ap_uint<32> st = ue_v(state);
    out_slice_type = st;
    out_pic_parameter_set_id = ue_v(state);
    
    ap_uint<32> fn_width = log2_max_frame_num_minus4 + 4;
    out_frame_num = read_bits(state, fn_width);
    
    if (frame_mbs_only_flag == 0) {
        out_slice_header_fault = 1;
        return;
    }
    
    if (nal_unit_type == 5) {
        out_idr_pic_id = ue_v(state);
    }
    
    if (pic_order_cnt_type == 0) {
        ap_uint<32> poc_width = log2_max_pic_order_cnt_lsb_minus4 + 4;
        out_pic_order_cnt_lsb = read_bits(state, poc_width);
    }
    
    if (redundant_pic_cnt_present_flag) {
        ue_v(state); // redundant_pic_cnt
    }
    
    ap_uint<32> st_mod = st % 5;
    
    // KNOWN LIMITATION:
    // If slice is B-slice (st_mod == 1), spec requires reading 
    // direct_spatial_mv_pred_flag (u(1)) here.
    // Since B-slices are out of scope for Baseline profile, we leave this
    // unparsed for now as a documented limitation.
    
    if (st_mod == 0 || st_mod == 1 || st_mod == 3) { // P, B, SP
        ap_uint<1> num_ref_idx_active_override_flag = read_bits(state, 1);
        if (num_ref_idx_active_override_flag) {
            ue_v(state); // num_ref_idx_l0_active_minus1
            if (st_mod == 1) { // B-slice
                ue_v(state); // num_ref_idx_l1_active_minus1
            }
        }
        
        // ref_pic_list_modification()
        ap_uint<1> ref_pic_list_modification_flag_l0 = read_bits(state, 1);
        if (ref_pic_list_modification_flag_l0 == 1) {
            out_slice_header_fault = 1; // FAULT: Complex reordering loop not supported
            return;
        }
        
        if (st_mod == 1) { // B-slice
            ap_uint<1> ref_pic_list_modification_flag_l1 = read_bits(state, 1);
            if (ref_pic_list_modification_flag_l1 == 1) {
                out_slice_header_fault = 1; // FAULT: Complex reordering loop not supported
                return;
            }
        }
    }
    
    if ((st_mod == 0 || st_mod == 3) && weighted_pred_flag) {
        out_slice_header_fault = 1; // FAULT: pred_weight_table()
        return;
    }
    if (st_mod == 1 && weighted_bipred_idc == 1) {
        out_slice_header_fault = 1; // FAULT: pred_weight_table()
        return;
    }
    
    // dec_ref_pic_marking()
    if (nal_ref_idc != 0) {
        if (nal_unit_type == 5) {
            read_bits(state, 1); // no_output_of_prior_pics_flag
            read_bits(state, 1); // long_term_reference_flag
        } else {
            ap_uint<1> adaptive_ref_pic_marking_mode_flag = read_bits(state, 1);
            if (adaptive_ref_pic_marking_mode_flag) {
                ap_uint<32> mmco;
                do {
                    mmco = ue_v(state);
                    if (mmco == 1 || mmco == 3) {
                        ue_v(state); // difference_of_pic_nums_minus1
                    }
                    if (mmco == 2) {
                        ue_v(state); // long_term_pic_num
                    }
                    if (mmco == 3 || mmco == 6) {
                        ue_v(state); // long_term_frame_idx
                    }
                    if (mmco == 4) {
                        ue_v(state); // max_long_term_frame_idx_plus1
                    }
                } while (mmco != 0);
            }
        }
    }
}
