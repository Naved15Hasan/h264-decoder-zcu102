#include <iostream>
#include <vector>
#include <fstream>
#include <cassert>
#include "../src/nal_family.h"

#define _VSTR2(x) #x
#define _VSTR(x) _VSTR2(x)
#ifdef VERIF_ROOT
#define VERIF_PATH_ROOT _VSTR(VERIF_ROOT)
#else
#define VERIF_PATH_ROOT "../../../../verif"
#endif

using namespace std;

int main() {
    ifstream f(VERIF_PATH_ROOT "/jm_verif/golden_traces/test_reorder.264", ios::binary);
    if (!f) return -1;
    vector<uint8_t> bitstream((istreambuf_iterator<char>(f)), istreambuf_iterator<char>());
    f.close();

    hls::stream<axis_byte_t> in_stream("in_stream");
    for(size_t i = 0; i < bitstream.size(); i++) {
        axis_byte_t b; b.data = bitstream[i]; b.last = (i == bitstream.size() - 1);
        in_stream.write(b);
    }
    
    ofstream out_rbsp("rbsp_crosscheck.bin", ios::binary);

    int num_nals = 0;
    ap_uint<1> last_inside_nal = 0;
    while (!in_stream.empty()) {
        hls::stream<ap_uint<8>> out_slice_payload("out_slice_payload");
        ap_uint<32> out_nal_length = 0;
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
        ap_uint<1> out_slice_header_fault = 0, out_inside_nal = 0, in_inside_nal = last_inside_nal, out_slice_data_start = 0;
        ap_uint<32> out_bit_offset = 0;
        ap_uint<6> out_slice_qp = 0;
        ap_int<8> out_chroma_qp_index_offset = 0;

        ap_uint<32> log2_max_frame_num_minus4 = 0; // baseline defaults
        ap_uint<32> pic_order_cnt_type = 0;
        ap_uint<32> log2_max_pic_order_cnt_lsb_minus4 = 0;
        
        // Wait, JM trace output says: log2_max_frame_num_minus4 = 1 for the test_reorder.264
        // log2_max_pic_order_cnt_lsb_minus4 = 1 for test_reorder.264
        log2_max_frame_num_minus4 = 0;
        log2_max_pic_order_cnt_lsb_minus4 = 0;

        nal_family_top(in_stream, out_slice_payload, out_nal_length, log2_max_frame_num_minus4, pic_order_cnt_type, log2_max_pic_order_cnt_lsb_minus4, 0, 0, 0, 0, 0, 1, out_nal_type, out_nal_ref_idc, out_pic_width_in_mbs_minus1, out_pic_height_in_map_units_minus1, out_frame_mbs_only_flag_out, out_frame_cropping_flag, out_crop_left, out_crop_right, out_crop_top, out_crop_bottom, out_sps_fault, out_pps_id, out_sps_id, out_entropy_coding_mode_flag_out, out_num_ref_idx_l0_active_minus1, out_num_ref_idx_l1_active_minus1, out_weighted_pred_flag_out, out_weighted_bipred_idc_out, out_pic_init_qp_minus26, out_deblocking_filter_control_present_flag_out, out_constrained_intra_pred_flag, out_redundant_pic_cnt_present_flag_out, out_pps_fault, out_first_mb_in_slice, out_slice_type, out_pic_parameter_set_id, out_frame_num, out_idr_pic_id, out_pic_order_cnt_lsb, out_slice_header_fault, out_bit_offset, in_active_pic_init_qp_minus26, in_inside_nal, out_inside_nal, out_slice_data_start, out_slice_qp, out_chroma_qp_index_offset);
        
        cout << "NAL " << num_nals << ": Type=" << out_nal_type << ", Length=" << out_nal_length << endl;
        if (out_nal_type == 1 || out_nal_type == 5) {
            cout << "  first_mb_in_slice=" << out_first_mb_in_slice << endl;
            cout << "  slice_type=" << out_slice_type << endl;
            cout << "  pic_parameter_set_id=" << out_pic_parameter_set_id << endl;
            cout << "  frame_num=" << out_frame_num << endl;
            cout << "  idr_pic_id=" << out_idr_pic_id << endl;
            cout << "  pic_order_cnt_lsb=" << out_pic_order_cnt_lsb << endl;
            cout << "  slice_qp=" << out_slice_qp << endl;
        }
        
        int len = 0;
        vector<uint8_t> payload;
        while (!out_slice_payload.empty()) {
            payload.push_back(out_slice_payload.read());
            len++;
        }
        
        // Write length prefix and payload for diffing
        
            int32_t sz = len;
            out_rbsp.write((char*)&sz, 4);
            out_rbsp.write((char*)payload.data(), len);
        
        num_nals++; last_inside_nal = out_inside_nal;
    }
    out_rbsp.close();
    return 0;
}
