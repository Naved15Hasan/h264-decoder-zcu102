`timescale 1ns / 1ps
module ctx_packer (
    input wire [31:0] log2_max_frame_num_minus4,
    input wire [31:0] pic_order_cnt_type,
    input wire [31:0] log2_max_pic_order_cnt_lsb_minus4,
    input wire [0:0]  entropy_coding_mode_flag,
    input wire [0:0]  weighted_pred_flag,
    input wire [31:0] weighted_bipred_idc,
    input wire [31:0] pic_init_qp_minus26,
    input wire [31:0] chroma_format_idc,
    input wire [31:0] slice_type,
    input wire [31:0] slice_qp,
    input wire [31:0] first_mb_in_slice,
    input wire [31:0] num_ref_idx_l0_active,
    input wire [31:0] pic_width_in_mbs,
    input wire [31:0] pic_height_in_mbs,
    output wire [87:0] ctx
);
    // struct SliceContext {
    //     uint8_t slice_type;               // 8 bits
    //     uint8_t slice_qp;                 // 8 bits
    //     uint16_t first_mb_in_slice;       // 16 bits
    //     uint8_t num_ref_idx_l0_active;    // 8 bits
    //     uint16_t pic_width_in_mbs;        // 16 bits
    //     uint16_t pic_height_in_mbs;       // 16 bits
    //     uint8_t chroma_format_idc;        // 8 bits
    //     bool entropy_coding_mode_flag;    // 1 bit
    //     // total = 81 bits, padded to 88 by HLS struct packing?
    // };
    // Wait! Let's check the EXACT bit widths in cavlc_top.v!
endmodule
