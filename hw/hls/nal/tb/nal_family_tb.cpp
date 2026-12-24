
#include <iostream>
#include <vector>
#include <cassert>
#include <cstdio>
#include "../src/nal_family.h"

void run_vector(const char* name, std::vector<uint8_t> data, 
                ap_uint<1> exp_fault, ap_uint<32> exp_fn = 0, ap_uint<32> exp_poc = 0, ap_uint<32> exp_st = 0,
                bool check_fields = false, int exp_sps_fault = 0,
                std::vector<uint8_t> expected_payload = std::vector<uint8_t>()) {
    hls::stream<axis_byte_t> in_stream("in_stream");
    hls::stream<ap_uint<8>> out_slice_payload("out_slice_payload");
    
    for(size_t i = 0; i < data.size(); i++) {
        axis_byte_t b; b.data = data[i]; b.last = (i == data.size() - 1);
        in_stream.write(b);
    }
    
    ap_uint<32> out_nal_length = 0;
    ap_uint<32> out_pic_width_in_mbs = 0, out_pic_height_in_mbs = 0;
    ap_uint<5> out_nal_type = 0; ap_uint<2> out_nal_ref_idc = 0;
    ap_uint<32> out_pic_width_in_mbs_minus1 = 0, out_pic_height_in_map_units_minus1 = 0;
    ap_uint<1> out_frame_mbs_only_flag_out = 0, out_frame_cropping_flag = 0;
    ap_uint<32> out_crop_left = 0, out_crop_right = 0, out_crop_top = 0, out_crop_bottom = 0;
    ap_uint<1> out_sps_fault = 0, out_pps_fault = 0;
    ap_uint<32> out_pps_id = 0, out_sps_id = 0;
    ap_uint<1> out_entropy_coding_mode_flag_out = 0, out_weighted_pred_flag_out = 0;
    ap_uint<32> out_num_ref_idx_l0_active_minus1 = 0, out_num_ref_idx_l1_active_minus1 = 0;
    ap_uint<2> out_weighted_bipred_idc_out = 0;
    ap_int<32> out_pic_init_qp_minus26 = 0, in_active_pic_init_qp_minus26 = 0;
    ap_uint<1> out_deblocking_filter_control_present_flag_out = 0, out_constrained_intra_pred_flag = 0;
    ap_uint<1> out_redundant_pic_cnt_present_flag_out = 0;
    ap_uint<32> out_first_mb_in_slice = 0, out_slice_type = 0, out_pic_parameter_set_id = 0;
    ap_uint<32> out_frame_num = 0, out_idr_pic_id = 0, out_pic_order_cnt_lsb = 0;
    ap_uint<1> out_slice_header_fault = 0, out_inside_nal = 0, in_inside_nal = 0, out_slice_data_start = 0;
    ap_uint<32> out_bit_offset = 0;
    ap_uint<6> out_slice_qp = 0;
    ap_int<8> out_chroma_qp_index_offset = 0;

    ap_uint<32> log2_max_frame_num_minus4 = 0;
    ap_uint<32> pic_order_cnt_type = 0;
    ap_uint<32> log2_max_pic_order_cnt_lsb_minus4 = 0;
    ap_uint<1> entropy_coding_mode_flag = 0;
    ap_uint<1> weighted_pred_flag = 0;
    ap_uint<2> weighted_bipred_idc = 0;
    ap_uint<1> redundant_pic_cnt_present_flag = 0;
    ap_uint<1> deblocking_filter_control_present_flag = 0;
    ap_uint<1> frame_mbs_only_flag = 1;

    fprintf(stderr, "==== Running %s ====\n", name);
    nal_family_top(in_stream, out_slice_payload, out_nal_length, entropy_coding_mode_flag, weighted_pred_flag, weighted_bipred_idc, redundant_pic_cnt_present_flag, deblocking_filter_control_present_flag, frame_mbs_only_flag, out_nal_type, out_nal_ref_idc, out_pic_width_in_mbs_minus1, out_pic_height_in_map_units_minus1, out_pic_width_in_mbs, out_pic_height_in_mbs, out_frame_mbs_only_flag_out, out_frame_cropping_flag, out_crop_left, out_crop_right, out_crop_top, out_crop_bottom, out_sps_fault, out_pps_id, out_sps_id, out_entropy_coding_mode_flag_out, out_num_ref_idx_l0_active_minus1, out_num_ref_idx_l1_active_minus1, out_weighted_pred_flag_out, out_weighted_bipred_idc_out, out_pic_init_qp_minus26, out_deblocking_filter_control_present_flag_out, out_constrained_intra_pred_flag, out_redundant_pic_cnt_present_flag_out, out_pps_fault, out_first_mb_in_slice, out_slice_type, out_pic_parameter_set_id, out_frame_num, out_idr_pic_id, out_pic_order_cnt_lsb, out_slice_header_fault, out_bit_offset, in_active_pic_init_qp_minus26, in_inside_nal, out_inside_nal, out_slice_data_start, out_slice_qp, out_chroma_qp_index_offset);

    std::vector<uint8_t> actual_payload;
    while(!out_slice_payload.empty()) {
        actual_payload.push_back(out_slice_payload.read());
    }

    bool pass = true;
    if (out_slice_header_fault != exp_fault) {
        fprintf(stderr, "FAIL: expected slice_fault=%d, got %d\n", (int)exp_fault, (int)out_slice_header_fault);
        pass = false;
    }
    if (out_sps_fault != exp_sps_fault) {
        fprintf(stderr, "FAIL: expected sps_fault=%d, got %d\n", (int)exp_sps_fault, (int)out_sps_fault);
        pass = false;
    }

    if (check_fields) {
        if (out_frame_num != exp_fn) { fprintf(stderr, "FAIL: fn=%d (exp %d)\n", (int)out_frame_num, (int)exp_fn); pass = false; }
        if (out_pic_order_cnt_lsb != exp_poc) { fprintf(stderr, "FAIL: poc=%d (exp %d)\n", (int)out_pic_order_cnt_lsb, (int)exp_poc); pass = false; }
        if (out_slice_type != exp_st) { fprintf(stderr, "FAIL: st=%d (exp %d)\n", (int)out_slice_type, (int)exp_st); pass = false; }
    }
    
    if (expected_payload.size() > 0) {
        if (actual_payload.size() != expected_payload.size()) {
            fprintf(stderr, "FAIL: payload size mismatch. Exp %zu, got %zu\n", expected_payload.size(), actual_payload.size());
            pass = false;
        } else {
            for(size_t i = 0; i < expected_payload.size(); i++) {
                if(actual_payload[i] != expected_payload[i]) {
                    fprintf(stderr, "FAIL: payload mismatch at byte %zu. Exp %02x, got %02x\n", i, expected_payload[i], actual_payload[i]);
                    pass = false;
                    break;
                }
            }
        }
    }

    if (pass) {
        fprintf(stderr, "PASS: %s\n", name);
        if (expected_payload.size() > 0) {
            fprintf(stderr, "  Payload check passed (%zu bytes)\n", actual_payload.size());
        }
    }
    fprintf(stderr, "\n");
}



void run_sequential_sps_slice() {
    fprintf(stderr, "\n==== Running NEW Sequential SPS -> Slice Vector ====\n");
    hls::stream<axis_byte_t> in_stream("in_stream");
    hls::stream<ap_uint<8>> out_slice_payload("out_slice_payload");
    
    // Persistent state across NAL units!
    ap_uint<32> out_nal_length = 0;
    ap_uint<5> out_nal_type = 0; ap_uint<2> out_nal_ref_idc = 0;
    ap_uint<32> out_pic_width_in_mbs_minus1 = 0, out_pic_height_in_map_units_minus1 = 0;
    ap_uint<32> out_pic_width_in_mbs = 0, out_pic_height_in_mbs = 0;
    ap_uint<1> out_frame_mbs_only_flag_out = 0, out_frame_cropping_flag = 0;
    ap_uint<32> out_crop_left = 0, out_crop_right = 0, out_crop_top = 0, out_crop_bottom = 0;
    ap_uint<1> out_sps_fault = 0, out_pps_fault = 0;
    ap_uint<32> out_pps_id = 0, out_sps_id = 0;
    ap_uint<1> out_entropy_coding_mode_flag_out = 0, out_weighted_pred_flag_out = 0;
    ap_uint<32> out_num_ref_idx_l0_active_minus1 = 0, out_num_ref_idx_l1_active_minus1 = 0;
    ap_uint<2> out_weighted_bipred_idc_out = 0;
    ap_int<32> out_pic_init_qp_minus26 = 0;
    ap_uint<1> out_deblocking_filter_control_present_flag_out = 0, out_constrained_intra_pred_flag = 0;
    ap_uint<1> out_redundant_pic_cnt_present_flag_out = 0;
    ap_uint<32> out_first_mb_in_slice = 0, out_slice_type = 0, out_pic_parameter_set_id = 0;
    ap_uint<32> out_frame_num = 0, out_idr_pic_id = 0, out_pic_order_cnt_lsb = 0;
    ap_uint<1> out_slice_header_fault = 0, out_inside_nal = 0, out_slice_data_start = 0;
    ap_uint<32> out_bit_offset = 0;
    ap_uint<6> out_slice_qp = 0;
    ap_int<8> out_chroma_qp_index_offset = 0;

    ap_uint<32> log2_max_frame_num_minus4 = 0;
    ap_uint<32> pic_order_cnt_type = 2;
    ap_uint<32> log2_max_pic_order_cnt_lsb_minus4 = 0;
    ap_uint<1> entropy_coding_mode_flag = 0, weighted_pred_flag = 0;
    ap_uint<2> weighted_bipred_idc = 0;
    ap_uint<1> redundant_pic_cnt_present_flag = 0, deblocking_filter_control_present_flag = 0;
    ap_uint<1> frame_mbs_only_flag = 1;
    ap_int<32> in_active_pic_init_qp_minus26 = 0;
    ap_uint<1> in_inside_nal = 0;

    std::vector<uint8_t> sps_data = {0x00, 0x00, 0x01, 0x67, 0x42, 0x00, 0x28, 0xE9, 0x02, 0x83, 0xF4, 0x25, 0x92, 0x00};
    for(size_t i = 0; i < sps_data.size(); i++) {
        axis_byte_t b; b.data = sps_data[i]; b.last = (i == sps_data.size() - 1);
        in_stream.write(b);
    }
    
    nal_family_top(in_stream, out_slice_payload, out_nal_length, entropy_coding_mode_flag, weighted_pred_flag, weighted_bipred_idc, redundant_pic_cnt_present_flag, deblocking_filter_control_present_flag, frame_mbs_only_flag, out_nal_type, out_nal_ref_idc, out_pic_width_in_mbs_minus1, out_pic_height_in_map_units_minus1, out_pic_width_in_mbs, out_pic_height_in_mbs, out_frame_mbs_only_flag_out, out_frame_cropping_flag, out_crop_left, out_crop_right, out_crop_top, out_crop_bottom, out_sps_fault, out_pps_id, out_sps_id, out_entropy_coding_mode_flag_out, out_num_ref_idx_l0_active_minus1, out_num_ref_idx_l1_active_minus1, out_weighted_pred_flag_out, out_weighted_bipred_idc_out, out_pic_init_qp_minus26, out_deblocking_filter_control_present_flag_out, out_constrained_intra_pred_flag, out_redundant_pic_cnt_present_flag_out, out_pps_fault, out_first_mb_in_slice, out_slice_type, out_pic_parameter_set_id, out_frame_num, out_idr_pic_id, out_pic_order_cnt_lsb, out_slice_header_fault, out_bit_offset, in_active_pic_init_qp_minus26, in_inside_nal, out_inside_nal, out_slice_data_start, out_slice_qp, out_chroma_qp_index_offset);
    
    while (!out_slice_payload.empty()) out_slice_payload.read();

    fprintf(stderr, "[SPS CALL RESULT] out_pic_width_in_mbs_minus1=%d, out_pic_height_in_map_units_minus1=%d\n", (int)out_pic_width_in_mbs_minus1, (int)out_pic_height_in_map_units_minus1);
    fprintf(stderr, "[SPS CALL RESULT] out_pic_width_in_mbs=%d, out_pic_height_in_mbs=%d\n", (int)out_pic_width_in_mbs, (int)out_pic_height_in_mbs);

    std::vector<uint8_t> slice_data = {0x00, 0x00, 0x01, 0x01, 0xB8, 0x00, 0x80}; 
    for(size_t i = 0; i < slice_data.size(); i++) {
        axis_byte_t b; b.data = slice_data[i]; b.last = (i == slice_data.size() - 1);
        in_stream.write(b);
    }
    
    nal_family_top(in_stream, out_slice_payload, out_nal_length, entropy_coding_mode_flag, weighted_pred_flag, weighted_bipred_idc, redundant_pic_cnt_present_flag, deblocking_filter_control_present_flag, frame_mbs_only_flag, out_nal_type, out_nal_ref_idc, out_pic_width_in_mbs_minus1, out_pic_height_in_map_units_minus1, out_pic_width_in_mbs, out_pic_height_in_mbs, out_frame_mbs_only_flag_out, out_frame_cropping_flag, out_crop_left, out_crop_right, out_crop_top, out_crop_bottom, out_sps_fault, out_pps_id, out_sps_id, out_entropy_coding_mode_flag_out, out_num_ref_idx_l0_active_minus1, out_num_ref_idx_l1_active_minus1, out_weighted_pred_flag_out, out_weighted_bipred_idc_out, out_pic_init_qp_minus26, out_deblocking_filter_control_present_flag_out, out_constrained_intra_pred_flag, out_redundant_pic_cnt_present_flag_out, out_pps_fault, out_first_mb_in_slice, out_slice_type, out_pic_parameter_set_id, out_frame_num, out_idr_pic_id, out_pic_order_cnt_lsb, out_slice_header_fault, out_bit_offset, in_active_pic_init_qp_minus26, in_inside_nal, out_inside_nal, out_slice_data_start, out_slice_qp, out_chroma_qp_index_offset);
    
    while (!out_slice_payload.empty()) out_slice_payload.read();
    fprintf(stderr, "[SLICE CALL RESULT] out_pic_width_in_mbs=%d, out_pic_height_in_mbs=%d\n", (int)out_pic_width_in_mbs, (int)out_pic_height_in_mbs);
}

int main() {
    run_vector("Vector 1: Clean Parse (I-slice)", {0x00, 0x00, 0x01, 0x01, 0xB8, 0x00, 0x80}, 0);
    run_vector("Vector 2: P-slice Fault (ref_pic_list_modification_flag_l0=1)", {0x00, 0x00, 0x01, 0x01, 0xE0, 0x08, 0x80}, 1);
    run_vector("Vector 3: I-slice Reference Picture", {0x00, 0x00, 0x01, 0x21, 0xB8, 0x00, 0x80}, 0);
    run_vector("Vector 4: Clean Parse IDR Slice", {0x00, 0x00, 0x01, 0x65, 0xB8, 0x40, 0x80}, 0);
    run_vector("Vector 5: Clean Parse P-slice", {0x00, 0x00, 0x01, 0x21, 0xE0, 0x00, 0x80}, 0);
    run_vector("Vector 6: Clean Parse P-slice with override", {0x00, 0x00, 0x01, 0x21, 0xE2, 0x38, 0x80}, 0, 1, 1, 0, true);
    run_vector("Vector 7: Invalid slice_type 12", {0x00, 0x00, 0x01, 0x01, 0x8D, 0x80}, 1);
    run_vector("Vector 8: SPS High Profile Rejection", {0x00, 0x00, 0x01, 0x67, 0x64, 0x00, 0x28, 0xE9, 0x02, 0x83, 0xF4, 0x25, 0x92, 0x00}, 0, 0, 0, 0, false, 1);

    run_vector("EPB 1: Standard 0x03 Stripping", 
               {0x00, 0x00, 0x01, 0x01, 0xB8, 0x00, 0x80, 0x00, 0x00, 0x03, 0x01, 0xFF}, 0, 0, 0, 0, false, 0, 
               {0x01, 0xB8, 0x00, 0x80, 0x00, 0x00, 0x01, 0xFF});
               
    run_vector("EPB 2: 3+ Consecutive Zeros (Multiple EPB)", 
               {0x00, 0x00, 0x01, 0x01, 0xB8, 0x00, 0x80, 0x00, 0x00, 0x03, 0x00, 0x00, 0x03, 0x00, 0x00, 0x03, 0x01, 0xFF}, 0, 0, 0, 0, false, 0, 
               {0x01, 0xB8, 0x00, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0xFF});

    run_vector("EPB 3: End of Stream Zeroes without EPB", 
               {0x00, 0x00, 0x01, 0x01, 0xB8, 0x00, 0x80, 0xFF, 0x00, 0x00, 0x00}, 0, 0, 0, 0, false, 0, 
               {0x01, 0xB8, 0x00, 0x80, 0xFF, 0x00, 0x00, 0x00});

    run_vector("Vector E: All Zeros valid_buffer=0 Trigger", {0x00, 0x00, 0x01, 0x01, 0x00, 0x00}, 1);
    run_sequential_sps_slice();

    // v4 Check: PPS chroma_qp_index_offset = -2 (Odyssey libx264 PPS: 68 ce 04 cb 20)
    {
        hls::stream<axis_byte_t> pps_in("pps_in");
        hls::stream<ap_uint<8>> pps_pay("pps_pay");
        std::vector<uint8_t> pps_bytes = {0x00, 0x00, 0x00, 0x01, 0x68, 0xce, 0x04, 0xcb, 0x20};
        for (size_t i = 0; i < pps_bytes.size(); i++) {
            axis_byte_t b; b.data = pps_bytes[i]; b.last = (i == pps_bytes.size() - 1);
            pps_in.write(b);
        }
        ap_uint<32> nl=0, wm1=0, hm1=0, w=0, h=0, cl=0, cr=0, ct=0, cb=0, pid=0, sid=0, r0=0, r1=0, fmb=0, st=0, pr=0, fn=0, iid=0, poc=0, bo=0;
        ap_uint<5> nt=0; ap_uint<2> ri=0, wbo=0; ap_uint<1> fo=0, cf=0, sf=0, pf=0, eo=0, wo=0, do_=0, co=0, ro=0, shf=0, ni=0, ss=0;
        ap_int<32> pqp=0; ap_uint<6> sqp=0; ap_int<8> cqp=0;
        nal_family_top(pps_in, pps_pay, nl, 0, 0, 0, 0, 0, 1, nt, ri, wm1, hm1, w, h, fo, cf, cl, cr, ct, cb, sf,
                       pid, sid, eo, r0, r1, wo, wbo, pqp, do_, co, ro, pf, fmb, st, pr, fn, iid, poc, shf, bo, 0, 0, ni, ss, sqp, cqp);
        while (!pps_pay.empty()) pps_pay.read();
        if (nt != 8 || pf != 0 || pqp != -4 || cqp != -2) {
            fprintf(stderr, "FAIL: Odyssey PPS check nt=%d pf=%d pqp=%d cqp=%d (exp nt=8 pf=0 pqp=-4 cqp=-2)\n",
                    (int)nt, (int)pf, (int)pqp, (int)cqp);
            return 1;
        }
        fprintf(stderr, "PASS: Odyssey PPS chroma_qp_index_offset=%d, pic_init_qp_minus26=%d\n", (int)cqp, (int)pqp);
    }

    std::cout << "ALL REGRESSION TESTS COMPLETED.\n";
    return 0;
}
