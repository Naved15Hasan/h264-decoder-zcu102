`timescale 1ns / 1ps
module cavlc_wrapper (
    input  wire        ap_clk,
    input  wire        ap_rst_n,
    input  wire        ap_start,
    output wire        ap_done,
    output wire        ap_idle,
    output wire        ap_ready,
    input  wire [7:0]  slice_data_stream_TDATA,
    input  wire        slice_data_stream_TVALID,
    output wire        slice_data_stream_TREADY,
    input  wire [31:0] slice_size_bytes,
    input  wire [31:0] initial_bit_pos,
    input  wire [31:0] frame_num,
    output wire [255:0] out_stream_TDATA,
    output wire        out_stream_TVALID,
    input  wire        out_stream_TREADY,

    input  wire [7:0]  slice_type,
    input  wire [7:0]  slice_qp,
    input  wire [15:0] num_mbs_in_slice,
    input  wire [15:0] first_mb_in_slice,
    input  wire [7:0]  num_ref_idx_l0_active,
    input  wire [15:0] pic_width_in_mbs,
    input  wire [15:0] pic_height_in_mbs
);

    wire [87:0] ctx = {
        pic_height_in_mbs,
        pic_width_in_mbs,
        num_ref_idx_l0_active,
        first_mb_in_slice,
        num_mbs_in_slice,
        slice_qp,
        slice_type
    };

    cavlc_top inst (
        .ap_clk(ap_clk),
        .ap_rst_n(ap_rst_n),
        .ap_start(ap_start),
        .ap_done(ap_done),
        .ap_idle(ap_idle),
        .ap_ready(ap_ready),
        .slice_data_stream_TDATA(slice_data_stream_TDATA),
        .slice_data_stream_TVALID(slice_data_stream_TVALID),
        .slice_data_stream_TREADY(slice_data_stream_TREADY),
        .slice_size_bytes(slice_size_bytes),
        .initial_bit_pos(initial_bit_pos),
        .ctx(ctx),
        .frame_num(frame_num),
        .out_stream_TDATA(out_stream_TDATA),
        .out_stream_TVALID(out_stream_TVALID),
        .out_stream_TREADY(out_stream_TREADY)
    );

endmodule
