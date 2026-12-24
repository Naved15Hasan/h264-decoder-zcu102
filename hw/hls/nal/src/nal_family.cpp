#include "nal_family.h"
#include "exp_golomb.h"
#include "../../common/h264_shared_interfaces.h"

// sps_parser, pps_parser, slice_header_parser same as before
void sps_parser(BitState &state, ap_uint<32> &out_pic_width_in_mbs_minus1, ap_uint<32> &out_pic_height_in_map_units_minus1, ap_uint<1>  &out_frame_mbs_only_flag, ap_uint<1>  &out_frame_cropping_flag, ap_uint<32> &out_crop_left, ap_uint<32> &out_crop_right, ap_uint<32> &out_crop_top, ap_uint<32> &out_crop_bottom, ap_uint<1>  &out_sps_fault, ap_uint<32> &out_log2_max_frame_num_minus4, ap_uint<32> &out_pic_order_cnt_type, ap_uint<32> &out_log2_max_pic_order_cnt_lsb_minus4) {
#pragma HLS inline __attribute__((always_inline))
  out_sps_fault = 0;
  ap_uint<8> profile_idc = read_bits(state, 8);
  if (profile_idc != 66) {
    out_sps_fault = 1;
    return;
  }
  ap_uint<8> constraint_set = read_bits(state, 8);
  ap_uint<8> level_idc = read_bits(state, 8);
  ap_uint<32> seq_parameter_set_id = ue_v(state);
  out_log2_max_frame_num_minus4 = ue_v(state);
  out_pic_order_cnt_type = ue_v(state);
  if (out_pic_order_cnt_type == 0) {
    out_log2_max_pic_order_cnt_lsb_minus4 = ue_v(state);
  } else if (out_pic_order_cnt_type == 1) {
    out_sps_fault = 1;
    return;
  }
  ue_v(state);
  read_bits(state, 1);
  out_pic_width_in_mbs_minus1 = ue_v(state);
  out_pic_height_in_map_units_minus1 = ue_v(state);
  out_frame_mbs_only_flag = read_bits(state, 1);
  if (out_frame_mbs_only_flag == 0) {
    out_sps_fault = 1;
    return;
  }
  read_bits(state, 1);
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

void pps_parser(BitState &state, ap_uint<32> &out_pps_id, ap_uint<32> &out_sps_id, ap_uint<1>  &out_entropy_coding_mode_flag, ap_uint<32> &out_num_ref_idx_l0_active_minus1, ap_uint<32> &out_num_ref_idx_l1_active_minus1, ap_uint<1>  &out_weighted_pred_flag, ap_uint<2>  &out_weighted_bipred_idc, ap_int<32>  &out_pic_init_qp_minus26, ap_uint<1>  &out_deblocking_filter_control_present_flag, ap_uint<1>  &out_constrained_intra_pred_flag, ap_uint<1>  &out_redundant_pic_cnt_present_flag, ap_uint<1>  &out_pps_fault, ap_int<8> &out_chroma_qp_index_offset) {
    #pragma HLS INLINE
    out_pps_fault = 0; out_chroma_qp_index_offset = 0; out_pps_id = ue_v(state); out_sps_id = ue_v(state);
    out_entropy_coding_mode_flag = read_bits(state, 1);
    ap_uint<1> bottom_field_pic_order_in_frame_present_flag = read_bits(state, 1);
    ap_uint<32> num_slice_groups_minus1 = ue_v(state);
    if (num_slice_groups_minus1 > 0) { out_pps_fault = 1; return; }
    out_num_ref_idx_l0_active_minus1 = ue_v(state); out_num_ref_idx_l1_active_minus1 = ue_v(state);
    out_weighted_pred_flag = read_bits(state, 1); out_weighted_bipred_idc = read_bits(state, 2);
    out_pic_init_qp_minus26 = se_v(state);
    se_v(state); // pic_init_qs_minus26
    ap_int<32> raw_cqp = se_v(state);
    if (raw_cqp < -12) raw_cqp = -12;
    if (raw_cqp > 12)  raw_cqp = 12;
    out_chroma_qp_index_offset = (ap_int<8>)raw_cqp;
    out_deblocking_filter_control_present_flag = read_bits(state, 1);
    out_constrained_intra_pred_flag = read_bits(state, 1);
    out_redundant_pic_cnt_present_flag = read_bits(state, 1);
}

void slice_header_parser(BitState &state, ap_uint<8> nal_unit_type, ap_uint<2> nal_ref_idc, ap_uint<32> log2_max_frame_num_minus4, ap_uint<32> pic_order_cnt_type, ap_uint<32> log2_max_pic_order_cnt_lsb_minus4, ap_uint<1> entropy_coding_mode_flag, ap_uint<1> weighted_pred_flag, ap_uint<2> weighted_bipred_idc, ap_uint<1> redundant_pic_cnt_present_flag, ap_uint<1> deblocking_filter_control_present_flag, ap_uint<1> frame_mbs_only_flag, ap_uint<32> &out_first_mb_in_slice, ap_uint<32> &out_slice_type, ap_uint<32> &out_pic_parameter_set_id, ap_uint<32> &out_frame_num, ap_uint<32> &out_idr_pic_id, ap_uint<32> &out_pic_order_cnt_lsb, ap_uint<1>  &out_slice_header_fault, ap_int<32> in_active_pic_init_qp_minus26, ap_uint<6> &out_slice_qp) {
    #pragma HLS INLINE
    out_slice_header_fault = 0;
    (void)entropy_coding_mode_flag;
    (void)weighted_pred_flag;
    (void)weighted_bipred_idc;
    (void)redundant_pic_cnt_present_flag;
    (void)deblocking_filter_control_present_flag;
    out_first_mb_in_slice = ue_v(state);
    ap_uint<32> st = ue_v(state); out_slice_type = normalize_slice_type(st);
    out_pic_parameter_set_id = ue_v(state);
    ap_uint<32> fn_width = log2_max_frame_num_minus4 + 4;
    out_frame_num = read_bits(state, fn_width);
    if (frame_mbs_only_flag == 0) { out_slice_header_fault = 1; return; }
    if (nal_unit_type == 5) { out_idr_pic_id = ue_v(state); }
    if (pic_order_cnt_type == 0) { ap_uint<32> poc_width = log2_max_pic_order_cnt_lsb_minus4 + 4; out_pic_order_cnt_lsb = read_bits(state, poc_width); }
    if (redundant_pic_cnt_present_flag) { ue_v(state); }
    ap_uint<3> st_mod = normalize_slice_type(st);
    if (st_mod > 4) {
        out_slice_header_fault = 1;
        return;
    }
    if (st_mod == 0 || st_mod == 1 || st_mod == 3) {
        ap_uint<1> num_ref_idx_active_override_flag = read_bits(state, 1);
        if (num_ref_idx_active_override_flag) { ue_v(state); if (st_mod == 1) ue_v(state); }
        ap_uint<1> ref_pic_list_modification_flag_l0 = read_bits(state, 1);
        if (ref_pic_list_modification_flag_l0 == 1) { out_slice_header_fault = 1; return; }
        if (st_mod == 1) { ap_uint<1> ref_pic_list_modification_flag_l1 = read_bits(state, 1); if (ref_pic_list_modification_flag_l1 == 1) { out_slice_header_fault = 1; return; } }
    }
    if ((st_mod == 0 || st_mod == 3) && weighted_pred_flag) { out_slice_header_fault = 1; return; }
    if (st_mod == 1 && weighted_bipred_idc == 1) { out_slice_header_fault = 1; return; }
    if (nal_ref_idc != 0) {
        if (nal_unit_type == 5) { read_bits(state, 1); read_bits(state, 1); } else {
            ap_uint<1> adaptive_ref_pic_marking_mode_flag = read_bits(state, 1);
            if (adaptive_ref_pic_marking_mode_flag) {
                ap_uint<32> mmco;
                do { mmco = ue_v(state); if (mmco == 1 || mmco == 3) ue_v(state); if (mmco == 2) ue_v(state); if (mmco == 3 || mmco == 6) ue_v(state); if (mmco == 4) ue_v(state); } while (mmco != 0);
            }
        }
    }
    ap_int<32> slice_qp_delta = se_v(state);
    if (deblocking_filter_control_present_flag) {
        ap_uint<32> disable_deblocking_filter_idc = ue_v(state);
        if (disable_deblocking_filter_idc != 1) {
            se_v(state);
            se_v(state);
        }
    }
    ap_int<32> qp_calc = 26 + in_active_pic_init_qp_minus26 + slice_qp_delta;
    if (qp_calc < 0 || qp_calc > 51) {
        state.fault = true;
        qp_calc = 0; // fallback
    }
    out_slice_qp = (ap_uint<6>)qp_calc;
    if (state.fault) out_slice_header_fault = 1;
}

void nal_family_top(
    hls::stream<axis_byte_t> &in_stream, hls::stream<ap_uint<8>> &out_slice_payload, ap_uint<32> &out_nal_length,
    ap_uint<1> entropy_coding_mode_flag, ap_uint<1> weighted_pred_flag, ap_uint<2> weighted_bipred_idc, ap_uint<1> redundant_pic_cnt_present_flag, ap_uint<1> deblocking_filter_control_present_flag, ap_uint<1> frame_mbs_only_flag,
    ap_uint<5> &out_nal_type, ap_uint<2> &out_nal_ref_idc, ap_uint<32> &out_pic_width_in_mbs_minus1, ap_uint<32> &out_pic_height_in_map_units_minus1, ap_uint<32> &out_pic_width_in_mbs, ap_uint<32> &out_pic_height_in_mbs, ap_uint<1>  &out_frame_mbs_only_flag_out, ap_uint<1>  &out_frame_cropping_flag, ap_uint<32> &out_crop_left, ap_uint<32> &out_crop_right, ap_uint<32> &out_crop_top, ap_uint<32> &out_crop_bottom, ap_uint<1>  &out_sps_fault,
    ap_uint<32> &out_pps_id, ap_uint<32> &out_sps_id, ap_uint<1>  &out_entropy_coding_mode_flag, ap_uint<32> &out_num_ref_idx_l0_active_minus1, ap_uint<32> &out_num_ref_idx_l1_active_minus1, ap_uint<1>  &out_weighted_pred_flag, ap_uint<2>  &out_weighted_bipred_idc, ap_int<32>  &out_pic_init_qp_minus26, ap_uint<1>  &out_deblocking_filter_control_present_flag, ap_uint<1>  &out_constrained_intra_pred_flag, ap_uint<1>  &out_redundant_pic_cnt_present_flag, ap_uint<1>  &out_pps_fault,
    ap_uint<32> &out_first_mb_in_slice, ap_uint<32> &out_slice_type, ap_uint<32> &out_pic_parameter_set_id, ap_uint<32> &out_frame_num, ap_uint<32> &out_idr_pic_id, ap_uint<32> &out_pic_order_cnt_lsb, ap_uint<1>  &out_slice_header_fault, ap_uint<32> &out_bit_offset, ap_int<32> in_active_pic_init_qp_minus26, ap_uint<1> in_inside_nal, ap_uint<1> &out_inside_nal, ap_uint<1> &out_slice_data_start, ap_uint<6> &out_slice_qp, ap_int<8> &out_chroma_qp_index_offset
) {

    static ap_uint<32> internal_log2_max_frame_num_minus4 = 0;
    static ap_uint<32> internal_pic_order_cnt_type = 0;
    static ap_uint<32> internal_log2_max_pic_order_cnt_lsb_minus4 = 0;
            
    // Internal PPS state
    static ap_int<32> internal_pic_init_qp_minus26 = 0;
    static ap_uint<1> internal_sps_entropy_coding_mode_flag = 0;
    static ap_uint<1> internal_sps_weighted_pred_flag = 0;
    static ap_uint<2> internal_sps_weighted_bipred_idc = 0;
    static ap_uint<1> internal_sps_redundant_pic_cnt_present_flag = 0;
    static ap_uint<1> internal_sps_deblocking_filter_control_present_flag = 0;
    static ap_uint<32> internal_active_pps_id = 0;
    static ap_uint<32> internal_active_sps_id = 0;
        
#pragma HLS INTERFACE axis port=in_stream
#pragma HLS INTERFACE axis port=out_slice_payload
#pragma HLS INTERFACE ap_vld port=out_nal_length
#pragma HLS INTERFACE ap_vld port=out_nal_type
#pragma HLS INTERFACE ap_vld port=out_nal_ref_idc
#pragma HLS INTERFACE ap_vld port=out_bit_offset
#pragma HLS INTERFACE ap_none port=in_active_pic_init_qp_minus26
#pragma HLS INTERFACE ap_none port=in_inside_nal
#pragma HLS INTERFACE ap_vld port=out_inside_nal
#pragma HLS INTERFACE ap_vld port=out_slice_data_start
#pragma HLS INTERFACE ap_vld port=out_slice_qp
#pragma HLS INTERFACE ap_vld port=out_chroma_qp_index_offset

#pragma HLS ALLOCATION function instances=ue_v limit=1
#pragma HLS ALLOCATION function instances=se_v limit=1
#pragma HLS ALLOCATION function instances=read_bits limit=1
#pragma HLS ALLOCATION function instances=pull_next_byte limit=1

    // PULL MODEL: No dataflow pragmas. Direct execution.
    out_slice_data_start = 0;
    out_slice_qp = 0;
    // Wait for a start code before beginning a NAL unit
    bool inside_nal = in_inside_nal;
    ap_uint<8> zeros = 0;

    // Scan for start code
    while(!inside_nal) {
        if (in_stream.empty()) return;
        axis_byte_t b = in_stream.read();
        if (b.data == 0x00) { zeros++; }
        else if (b.data == 0x01 && zeros >= 2) { inside_nal = true; break; }
        else { zeros = 0; }
        if (b.last) return;
    }

    BitState state;
    init_state(state, &in_stream, &out_slice_payload);

    // Read the NAL header byte
    ap_uint<8> header_byte = 0;
    while(1) {
        if (in_stream.empty()) return;
        axis_byte_t b = in_stream.read();
        if (b.data == 0x00) { state.zeros++; }
        else if (b.data == 0x01 && state.zeros >= 2) { 
            // empty NAL
            out_nal_length = 0; 
            return; 
        }
        else if (b.data == 0x03 && state.zeros >= 2) {
            // EPB in header? Unlikely but spec compliant
            for(int i=0; i<state.zeros; i++) {
                out_slice_payload.write(0x00);
                state.length++;
            }
            state.zeros = 0;
            // Next read will hit 'else' below
        } else {
            for(int i=0; i<state.zeros; i++) {
                out_slice_payload.write(0x00);
                state.length++;
            }
            out_slice_payload.write(b.data);
            state.length++;
            header_byte = b.data;
            state.zeros = 0;
            if (b.last) state.eof = true;
            break;
        }
    }
    
    // We have the header byte, we incremented state.length, and wrote it to out_slice_payload.
    // `state.bits_read` represents bits consumed by parser. We artificially set it to 8.
    state.bits_read = 8;
    
    ap_uint<5> nal_unit_type = header_byte & 0x1F;
    ap_uint<2> nal_ref_idc = (header_byte >> 5) & 0x03;
    out_nal_type = nal_unit_type;
    out_nal_ref_idc = nal_ref_idc;

    if (nal_unit_type == 7) {
        sps_parser(state, out_pic_width_in_mbs_minus1, out_pic_height_in_map_units_minus1, out_frame_mbs_only_flag_out, out_frame_cropping_flag, out_crop_left, out_crop_right, out_crop_top, out_crop_bottom, out_sps_fault, internal_log2_max_frame_num_minus4, internal_pic_order_cnt_type, internal_log2_max_pic_order_cnt_lsb_minus4);
        out_pic_width_in_mbs = out_pic_width_in_mbs_minus1 + 1;
        out_pic_height_in_mbs = (out_pic_height_in_map_units_minus1 + 1) * (2 - out_frame_mbs_only_flag_out);
    } else if (nal_unit_type == 8) {
        pps_parser(state, out_pps_id, out_sps_id, internal_sps_entropy_coding_mode_flag, out_num_ref_idx_l0_active_minus1, out_num_ref_idx_l1_active_minus1, internal_sps_weighted_pred_flag, internal_sps_weighted_bipred_idc, internal_pic_init_qp_minus26, internal_sps_deblocking_filter_control_present_flag, out_constrained_intra_pred_flag, internal_sps_redundant_pic_cnt_present_flag, out_pps_fault, out_chroma_qp_index_offset);
        out_entropy_coding_mode_flag = internal_sps_entropy_coding_mode_flag;
        out_weighted_pred_flag = internal_sps_weighted_pred_flag;
        out_weighted_bipred_idc = internal_sps_weighted_bipred_idc;
        out_pic_init_qp_minus26 = internal_pic_init_qp_minus26;
        out_deblocking_filter_control_present_flag = internal_sps_deblocking_filter_control_present_flag;
        out_redundant_pic_cnt_present_flag = internal_sps_redundant_pic_cnt_present_flag;
        internal_active_pps_id = out_pps_id;
    } else if (nal_unit_type == 1 || nal_unit_type == 5) {
        slice_header_parser(state, nal_unit_type, nal_ref_idc, internal_log2_max_frame_num_minus4, internal_pic_order_cnt_type, internal_log2_max_pic_order_cnt_lsb_minus4, internal_sps_entropy_coding_mode_flag, internal_sps_weighted_pred_flag, internal_sps_weighted_bipred_idc, internal_sps_redundant_pic_cnt_present_flag, internal_sps_deblocking_filter_control_present_flag, frame_mbs_only_flag, out_first_mb_in_slice, out_slice_type, out_pic_parameter_set_id, out_frame_num, out_idr_pic_id, out_pic_order_cnt_lsb, out_slice_header_fault, internal_pic_init_qp_minus26, out_slice_qp);
        if (out_pic_parameter_set_id != internal_active_pps_id) {
            out_slice_header_fault = 1;
        }
        out_slice_data_start = 1;
    }

    // Expose bit offset for CAVLC
    out_bit_offset = state.bits_read - state.bits_left;
#ifndef __SYNTHESIS__
    fprintf(stderr, "[DEBUG nal] Final bits_read=%d, bits_left=%d, out_bit_offset=%d ", (int)state.bits_read, (int)state.bits_left, (int)out_bit_offset);
#endif

    // Drain the rest of the NAL
    while(!state.eof) {
        // pull_next_byte internally writes to out_slice_payload and handles EPBs
        ap_uint<8> b = pull_next_byte(state);
        // We do nothing with 'b' because pull_next_byte already pushed it to out_slice_payload
        // and updated state.length
        if (state.eof && state.pending_count == 0 && b == 0) break;
    }
    
    // We found the NEXT start code (or EOF). The NAL is over.
    out_nal_length = state.length;
    // We are now positioned at the start of the NEXT NAL (because pull_next_byte hit 00 00 01)
    // If we hit EOF due to b.last, we reset. If we hit 00 00 01, we are already inside the next NAL.
    out_inside_nal = state.eof && (state.zeros == 0); // Note: pull_next_byte zeroes out state.zeros on 00 00 01
    return;
}
