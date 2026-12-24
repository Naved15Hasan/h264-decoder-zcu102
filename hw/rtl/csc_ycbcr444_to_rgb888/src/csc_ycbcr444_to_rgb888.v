`timescale 1ns / 1ps
// =============================================================================
// Module: csc_ycbcr444_to_rgb888
// Description:
//   3-stage pipelined AXI4-Stream ITU-R BT.709 (limited range Y:16..235,
//   Cb/Cr:16..240) YCbCr 4:4:4 -> full-range RGB888 [0..255] color-space
//   converter with full AXI4-Stream backpressure and SOF/EOL sideband propagation.
//
// Bit Packing (matches outfmt_ip_top m_axis_video_tdata):
//   s_axis_tdata[7:0]   = Y  (Luma)
//   s_axis_tdata[15:8]  = U  (Cb)
//   s_axis_tdata[23:16] = V  (Cr)
//
//   m_axis_tdata[23:16] = R
//   m_axis_tdata[15:8]  = G
//   m_axis_tdata[7:0]   = B
//
// Fixed-Point Q10 Equations (exact rounding +512, clamped to [0, 255]):
//   Y' = Y - 16, U' = Cb - 128, V' = Cr - 128
//   R = clip((1192 * Y' + 1836 * V'              + 512) >>> 10)  [1.16406, 1.79297]
//   G = clip((1192 * Y' -  218 * U' -  546 * V'  + 512) >>> 10)  [-0.21289, -0.53320]
//   B = clip((1192 * Y' + 2163 * U'              + 512) >>> 10)  [2.11230]
// =============================================================================

module csc_ycbcr444_to_rgb888 (
    input  wire        aclk,
    input  wire        aresetn,

    input  wire [23:0] s_axis_tdata,
    input  wire        s_axis_tvalid,
    output wire        s_axis_tready,
    input  wire        s_axis_tuser,
    input  wire        s_axis_tlast,

    output wire [23:0] m_axis_tdata,
    output wire        m_axis_tvalid,
    input  wire        m_axis_tready,
    output wire        m_axis_tuser,
    output wire        m_axis_tlast
);

    // Fixed-point Q10 coefficients
    localparam signed [12:0] COEFF_Y  = 13'sd1192;
    localparam signed [12:0] COEFF_RV = 13'sd1836;
    localparam signed [12:0] COEFF_GU = 13'sd218;
    localparam signed [12:0] COEFF_GV = 13'sd546;
    localparam signed [12:0] COEFF_BU = 13'sd2163;
    localparam signed [21:0] ROUND_Q10 = 22'sd512;

    // Stall-free global pipeline enable when output register can accept
    wire pipe_en;

    // -------------------------------------------------------------------------
    // Stage 1: Offset Subtraction (Y - 16, Cb - 128, Cr - 128)
    // -------------------------------------------------------------------------
    wire signed [9:0] in_y_s = $signed({2'b00, s_axis_tdata[7:0]})  - 10'sd16;
    wire signed [9:0] in_u_s = $signed({2'b00, s_axis_tdata[15:8]}) - 10'sd128;
    wire signed [9:0] in_v_s = $signed({2'b00, s_axis_tdata[23:16]}) - 10'sd128;

    reg signed [9:0] s1_dy, s1_du, s1_dv;
    reg              s1_tuser, s1_tlast, s1_valid;

    always @(posedge aclk or negedge aresetn) begin
        if (!aresetn) begin
            s1_dy    <= 10'sd0;
            s1_du    <= 10'sd0;
            s1_dv    <= 10'sd0;
            s1_tuser <= 1'b0;
            s1_tlast <= 1'b0;
            s1_valid <= 1'b0;
        end else if (pipe_en) begin
            s1_dy    <= in_y_s;
            s1_du    <= in_u_s;
            s1_dv    <= in_v_s;
            s1_tuser <= s_axis_tuser;
            s1_tlast <= s_axis_tlast;
            s1_valid <= s_axis_tvalid;
        end
    end

    // -------------------------------------------------------------------------
    // Stage 2: Signed Multiplications (10b x 13b -> 22b)
    // -------------------------------------------------------------------------
    reg signed [21:0] s2_cy, s2_rv, s2_gu, s2_gv, s2_bu;
    reg               s2_tuser, s2_tlast, s2_valid;

    always @(posedge aclk or negedge aresetn) begin
        if (!aresetn) begin
            s2_cy    <= 22'sd0;
            s2_rv    <= 22'sd0;
            s2_gu    <= 22'sd0;
            s2_gv    <= 22'sd0;
            s2_bu    <= 22'sd0;
            s2_tuser <= 1'b0;
            s2_tlast <= 1'b0;
            s2_valid <= 1'b0;
        end else if (pipe_en) begin
            s2_cy    <= s1_dy * COEFF_Y;
            s2_rv    <= s1_dv * COEFF_RV;
            s2_gu    <= s1_du * COEFF_GU;
            s2_gv    <= s1_dv * COEFF_GV;
            s2_bu    <= s1_du * COEFF_BU;
            s2_tuser <= s1_tuser;
            s2_tlast <= s1_tlast;
            s2_valid <= s1_valid;
        end
    end

    // -------------------------------------------------------------------------
    // Stage 3: Accumulate, Round, Clamp [0..255], and Output Registers
    // -------------------------------------------------------------------------
    wire signed [21:0] r_acc = s2_cy + s2_rv + ROUND_Q10;
    wire signed [21:0] g_acc = s2_cy - s2_gu - s2_gv + ROUND_Q10;
    wire signed [21:0] b_acc = s2_cy + s2_bu + ROUND_Q10;

    wire signed [11:0] r_shifted = r_acc[21:10];
    wire signed [11:0] g_shifted = g_acc[21:10];
    wire signed [11:0] b_shifted = b_acc[21:10];

    function [7:0] clamp_u8;
        input signed [11:0] val;
        begin
            if (val < 12'sd0)
                clamp_u8 = 8'd0;
            else if (val > 12'sd255)
                clamp_u8 = 8'd255;
            else
                clamp_u8 = val[7:0];
        end
    endfunction

    reg [23:0] s3_tdata;
    reg        s3_tuser, s3_tlast, s3_valid;

    always @(posedge aclk or negedge aresetn) begin
        if (!aresetn) begin
            s3_tdata <= 24'd0;
            s3_tuser <= 1'b0;
            s3_tlast <= 1'b0;
            s3_valid <= 1'b0;
        end else if (pipe_en) begin
            s3_tdata <= {clamp_u8(r_shifted), clamp_u8(g_shifted), clamp_u8(b_shifted)};
            s3_tuser <= s2_tuser;
            s3_tlast <= s2_tlast;
            s3_valid <= s2_valid;
        end
    end

    assign pipe_en       = !s3_valid || m_axis_tready;
    assign s_axis_tready = pipe_en;
    assign m_axis_tdata  = s3_tdata;
    assign m_axis_tvalid = s3_valid;
    assign m_axis_tuser  = s3_tuser;
    assign m_axis_tlast  = s3_tlast;

endmodule
