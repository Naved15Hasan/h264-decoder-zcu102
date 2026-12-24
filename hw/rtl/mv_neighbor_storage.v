`timescale 1ns / 1ps
// =============================================================================
// Module: mv_neighbor_storage
// Complete H.264 Clause 8.4.1 MV Predictor and Quadrant Neighbor Storage
// Supports: P_Skip, P_16x16, P_16x8, P_8x16 with full quadrant context
// =============================================================================

module mv_neighbor_storage (
    input  wire         clk,
    input  wire         rst_n,

    // From CAVLC meta stream
    input  wire [255:0] meta_in_tdata,
    input  wire         meta_in_tvalid,
    output wire         meta_in_tready,

    input  wire [7:0]   pic_width_mbs,
    
    // To Motion Comp top
    output wire [255:0] mv_pred_in,
    output wire [255:0] mv_pred_in_p1,
    output wire [255:0] mv_pred_in_p2,
    output wire [255:0] mv_pred_in_p3,

    // Extracted metadata for Deblock & Pipeline control
    output wire [7:0]   out_part_shape,
    output wire [15:0]  out_nz_luma,
    output wire [7:0]   out_nz_chroma,
    output wire         out_is_intra,
    output wire         out_is_skip,
    output wire         out_is_i16,
    output wire [7:0]   out_mb_type,
    output wire [5:0]   out_qp,
    output wire         fifo_meta_valid,

    // Direct Reconstructed MVs for Deblocking Filter
    output wire [31:0]  out_mv0,
    output wire [31:0]  out_mv1,
    output wire [31:0]  out_mv2,
    output wire [31:0]  out_mv3,

    // Live Intra 4x4 & Chroma modes packed by cavlc_top
    output wire [63:0]  out_intra4x4_parsed,
    output wire [2:0]   out_intra_chroma_mode,

    // Triggered when macroblock is committed/reconstructed
    input  wire         fe_mb_advance
);

    wire [255:0] fifo_meta_data;
    wire         fifo_meta_ready = fe_mb_advance;

    h264_mb_decoupling_fifo #(
        .DATA_WIDTH(256),
        .DEPTH(128)
    ) u_fifo_meta (
        .clk(clk),
        .rst_n(rst_n),
        .s_axis_tdata(meta_in_tdata),
        .s_axis_tvalid(meta_in_tvalid),
        .s_axis_tready(meta_in_tready),
        .m_axis_tdata(fifo_meta_data),
        .m_axis_tvalid(fifo_meta_valid),
        .m_axis_tready(fifo_meta_ready),
        .count(),
        .empty(),
        .full(),
        .almost_full()
    );

    wire [15:0] meta_mb_addr  = fifo_meta_data[15:0];
    wire [7:0]  meta_mb_x     = fifo_meta_data[23:16];
    wire [7:0]  meta_mb_y     = fifo_meta_data[31:24];
    wire [7:0]  meta_mb_type  = fifo_meta_data[39:32];
    wire        meta_is_intra = fifo_meta_data[40];
    wire        meta_is_skip  = fifo_meta_data[41];
    wire        meta_is_i16   = fifo_meta_data[42];
    wire [3:0]  cbp_luma      = fifo_meta_data[47:44];
    wire [1:0]  cbp_chroma    = fifo_meta_data[49:48];
    wire [5:0]  meta_qp       = fifo_meta_data[55:50];

    // Partition shape: 0 = 16x16 / skip, 1 = 16x8, 2 = 8x16, 3 = 8x8
    wire [7:0] part_shape = meta_is_skip ? 8'd0 :
                            (meta_mb_type == 8'd0) ? 8'd0 :
                            (meta_mb_type == 8'd1) ? 8'd1 :
                            (meta_mb_type == 8'd2) ? 8'd2 :
                            (meta_mb_type == 8'd3 || meta_mb_type == 8'd4) ? 8'd3 : 8'd0;
    assign out_part_shape = part_shape;

    // MVD extraction:
    // Partition 0 MVD: bits [95:64]
    // Partition 1 MVD: 16x8 uses mvd_l0[2] ([159:128]); 8x16 uses mvd_l0[1] ([127:96]); 8x8 uses mvd_l0[1] ([127:96])
    // Partition 2 MVD: 8x8 uses mvd_l0[2] ([159:128])
    // Partition 3 MVD: 8x8 uses mvd_l0[3] ([191:160])
    wire [31:0] mvd0 = fifo_meta_data[95:64];
    wire [31:0] mvd1 = (part_shape == 8'd1) ? fifo_meta_data[159:128] : fifo_meta_data[127:96];
    wire [31:0] mvd2 = fifo_meta_data[159:128];
    wire [31:0] mvd3 = fifo_meta_data[191:160];

    // -------------------------------------------------------------
    // Quadrant-level Neighbor Storage
    // -------------------------------------------------------------
    // Left MB quadrants: Q1 (top-right), Q3 (bottom-right)
    reg [31:0] left_mv_q1,  left_ref_q1;
    reg [31:0] left_mv_q3,  left_ref_q3;
    // Saved Top-Left MB bottom-right quadrant (Q3 of (mb_x-1, mb_y-1)) captured
    // before MB (mb_x-1, mb_y) overwrites top_mv_q3[mb_x-1] on fe_mb_advance.
    reg [31:0] prev_top_mv_q3, prev_top_ref_q3;

    // Top MB line buffers inferred as Block RAM (depth 128)
    (* ram_style = "block" *) reg [31:0] top_mv_q2 [0:127];
    (* ram_style = "block" *) reg [31:0] top_ref_q2 [0:127];
    (* ram_style = "block" *) reg [31:0] top_mv_q3 [0:127];
    (* ram_style = "block" *) reg [31:0] top_ref_q3 [0:127];

    integer init_i;
    initial begin
        for (init_i = 0; init_i < 128; init_i = init_i + 1) begin
            top_mv_q2[init_i]  = 32'd0;
            top_ref_q2[init_i] = 32'hFFFFFFFF;
            top_mv_q3[init_i]  = 32'd0;
            top_ref_q3[init_i] = 32'hFFFFFFFF;
        end
    end

    // Registered BRAM read data
    reg [31:0] q2_mv_curr, q2_ref_curr;
    reg [31:0] q2_mv_tr,   q2_ref_tr;
    reg [31:0] q3_mv_curr, q3_ref_curr;

    always @(posedge clk) begin
        q2_mv_curr  <= top_mv_q2[meta_mb_x];
        q2_ref_curr <= top_ref_q2[meta_mb_x];
        q2_mv_tr    <= top_mv_q2[meta_mb_x + 8'd1];
        q2_ref_tr   <= top_ref_q2[meta_mb_x + 8'd1];
        q3_mv_curr  <= top_mv_q3[meta_mb_x];
        q3_ref_curr <= top_ref_q3[meta_mb_x];
    end

    // -------------------------------------------------------------
    // 6-Stage Pipelined Availability + Partition 0..3 MV Predictors
    // Stage 0: BRAM read + register geometric/FIFO control
    // Stage 1: Capture BRAM outputs into FFs (breaks BRAM->carry path)
    // Stage 2: Partition 0 predictor & MV (+ independent P1 neighbor muxes)
    // Stage 3: Partition 1 predictor & MV
    // Stage 4: Partition 2 predictor & MV
    // Stage 5: Partition 3 predictor, MV, quadrant MVs & registered outputs
    // -------------------------------------------------------------
    reg        s0_a_avail, s0_b_avail, s0_tr_avail, s0_tl_avail;
    reg [7:0]  s0_part_shape;
    reg [7:0]  s0_meta_mb_x;
    reg        s0_meta_is_intra, s0_meta_is_skip;
    reg [31:0] s0_mvd0, s0_mvd1, s0_mvd2, s0_mvd3;
    reg [31:0] s0_left_mv_q1, s0_left_ref_q1;
    reg [31:0] s0_left_mv_q3, s0_left_ref_q3;
    reg [31:0] s0_tl_mv_q3,   s0_tl_ref_q3;

    always @(posedge clk) begin
        if (!rst_n) begin
            s0_a_avail       <= 1'b0;
            s0_b_avail       <= 1'b0;
            s0_tr_avail      <= 1'b0;
            s0_tl_avail      <= 1'b0;
            s0_part_shape    <= 8'd0;
            s0_meta_mb_x     <= 8'd0;
            s0_meta_is_intra <= 1'b0;
            s0_meta_is_skip  <= 1'b0;
            s0_mvd0          <= 32'd0;
            s0_mvd1          <= 32'd0;
            s0_mvd2          <= 32'd0;
            s0_mvd3          <= 32'd0;
            s0_left_mv_q1    <= 32'd0;
            s0_left_ref_q1   <= 32'hFFFFFFFF;
            s0_left_mv_q3    <= 32'd0;
            s0_left_ref_q3   <= 32'hFFFFFFFF;
            s0_tl_mv_q3      <= 32'd0;
            s0_tl_ref_q3     <= 32'hFFFFFFFF;
        end else begin
            s0_a_avail       <= (meta_mb_x > 8'd0);
            s0_b_avail       <= (meta_mb_y > 8'd0);
            s0_tr_avail      <= (meta_mb_y > 8'd0) && (meta_mb_x < pic_width_mbs - 8'd1);
            s0_tl_avail      <= (meta_mb_y > 8'd0) && (meta_mb_x > 8'd0);
            s0_part_shape    <= part_shape;
            s0_meta_mb_x     <= meta_mb_x;
            s0_meta_is_intra <= meta_is_intra;
            s0_meta_is_skip  <= meta_is_skip;
            s0_mvd0          <= mvd0;
            s0_mvd1          <= mvd1;
            s0_mvd2          <= mvd2;
            s0_mvd3          <= mvd3;
            s0_left_mv_q1    <= left_mv_q1;
            s0_left_ref_q1   <= left_ref_q1;
            s0_left_mv_q3    <= left_mv_q3;
            s0_left_ref_q3   <= left_ref_q3;
            s0_tl_mv_q3      <= prev_top_mv_q3;
            s0_tl_ref_q3     <= prev_top_ref_q3;
        end
    end

    // ---- Stage 1 Registers: Pure BRAM Capture (0 LUTs from DOUTADOUT) + Delay ----
    reg [31:0] s1_q2_mv_curr, s1_q2_ref_curr;
    reg [31:0] s1_q2_mv_tr,   s1_q2_ref_tr;
    reg [31:0] s1_q3_mv_tl,   s1_q3_ref_tl;
    reg [31:0] s1_q3_mv_curr, s1_q3_ref_curr;

    always @(posedge clk) begin
        s1_q2_mv_curr  <= q2_mv_curr;
        s1_q2_ref_curr <= q2_ref_curr;
        s1_q2_mv_tr    <= q2_mv_tr;
        s1_q2_ref_tr   <= q2_ref_tr;
        s1_q3_mv_curr  <= q3_mv_curr;
        s1_q3_ref_curr <= q3_ref_curr;
    end

    reg        s1_a_avail, s1_b_avail, s1_tr_avail, s1_tl_avail;
    reg [7:0]  s1_part_shape, s1_meta_mb_x;
    reg        s1_meta_is_intra, s1_meta_is_skip;
    reg [31:0] s1_mvd0, s1_mvd1, s1_mvd2, s1_mvd3;
    reg [31:0] s1_left_mv_q1, s1_left_ref_q1;
    reg [31:0] s1_left_mv_q3, s1_left_ref_q3;

    always @(posedge clk) begin
        if (!rst_n) begin
            s1_a_avail       <= 1'b0;
            s1_b_avail       <= 1'b0;
            s1_tr_avail      <= 1'b0;
            s1_tl_avail      <= 1'b0;
            s1_part_shape    <= 8'd0;
            s1_meta_mb_x     <= 8'd0;
            s1_meta_is_intra <= 1'b0;
            s1_meta_is_skip  <= 1'b0;
            s1_mvd0          <= 32'd0;
            s1_mvd1          <= 32'd0;
            s1_mvd2          <= 32'd0;
            s1_mvd3          <= 32'd0;
            s1_left_mv_q1    <= 32'd0;
            s1_left_ref_q1   <= 32'hFFFFFFFF;
            s1_left_mv_q3    <= 32'd0;
            s1_left_ref_q3   <= 32'hFFFFFFFF;
            s1_q3_mv_tl      <= 32'd0;
            s1_q3_ref_tl     <= 32'hFFFFFFFF;
        end else begin
            s1_a_avail       <= s0_a_avail;
            s1_b_avail       <= s0_b_avail;
            s1_tr_avail      <= s0_tr_avail;
            s1_tl_avail      <= s0_tl_avail;
            s1_part_shape    <= s0_part_shape;
            s1_meta_mb_x     <= s0_meta_mb_x;
            s1_meta_is_intra <= s0_meta_is_intra;
            s1_meta_is_skip  <= s0_meta_is_skip;
            s1_mvd0          <= s0_mvd0;
            s1_mvd1          <= s0_mvd1;
            s1_mvd2          <= s0_mvd2;
            s1_mvd3          <= s0_mvd3;
            s1_left_mv_q1    <= s0_left_mv_q1;
            s1_left_ref_q1   <= s0_left_ref_q1;
            s1_left_mv_q3    <= s0_left_mv_q3;
            s1_left_ref_q3   <= s0_left_ref_q3;
            s1_q3_mv_tl      <= s0_tl_mv_q3;
            s1_q3_ref_tl     <= s0_tl_ref_q3;
        end
    end

    // Combinational Median Predictor Function
    function signed [15:0] median3;
        input signed [15:0] a, b, c;
        reg signed [15:0] min_ab, max_ab;
        begin
            min_ab = (a < b) ? a : b;
            max_ab = (a > b) ? a : b;
            median3 = (c < min_ab) ? min_ab : ((c > max_ab) ? max_ab : c);
        end
    endfunction

    // ---- Stage 2 Comb: Partition 0 ONLY + independent P1 neighbor muxes ----
    wire [31:0] p0_mv_a  = s1_a_avail ? s1_left_mv_q1  : 32'd0;
    wire [31:0] p0_ref_a = s1_a_avail ? s1_left_ref_q1 : 32'hFFFFFFFF;

    wire [31:0] p0_mv_b  = s1_b_avail ? s1_q2_mv_curr  : 32'd0;
    wire [31:0] p0_ref_b = s1_b_avail ? s1_q2_ref_curr : 32'hFFFFFFFF;

    wire [31:0] p0_mv_c_norm  = s1_tr_avail ? s1_q2_mv_tr  : (s1_tl_avail ? s1_q3_mv_tl  : 32'd0);
    wire [31:0] p0_ref_c_norm = s1_tr_avail ? s1_q2_ref_tr : (s1_tl_avail ? s1_q3_ref_tl : 32'hFFFFFFFF);

    wire [31:0] p0_mv_c_8x16  = s1_b_avail  ? s1_q3_mv_curr  : (s1_tl_avail ? s1_q3_mv_tl  : 32'd0);
    wire [31:0] p0_ref_c_8x16 = s1_b_avail  ? s1_q3_ref_curr : (s1_tl_avail ? s1_q3_ref_tl : 32'hFFFFFFFF);

    wire [31:0] p0_mv_c_pre   = (s1_part_shape == 8'd2 || s1_part_shape == 8'd3) ? p0_mv_c_8x16  : p0_mv_c_norm;
    wire [31:0] p0_ref_c_pre  = (s1_part_shape == 8'd2 || s1_part_shape == 8'd3) ? p0_ref_c_8x16 : p0_ref_c_norm;

    wire p0_b_exists = s1_b_avail;
    wire p0_c_exists = (s1_part_shape == 8'd2 || s1_part_shape == 8'd3) ? (s1_b_avail || s1_tl_avail) : (s1_tr_avail || s1_tl_avail);
    wire p0_a_exists = s1_a_avail;

    wire [31:0] p0_mv_b_eff  = (!p0_b_exists && !p0_c_exists && p0_a_exists) ? p0_mv_a  : p0_mv_b;
    wire [31:0] p0_ref_b_eff = (!p0_b_exists && !p0_c_exists && p0_a_exists) ? p0_ref_a : p0_ref_b;
    wire [31:0] p0_mv_c_eff  = (!p0_b_exists && !p0_c_exists && p0_a_exists) ? p0_mv_a  : p0_mv_c_pre;
    wire [31:0] p0_ref_c_eff = (!p0_b_exists && !p0_c_exists && p0_a_exists) ? p0_ref_a : p0_ref_c_pre;

    wire [31:0] s1_ref_current = s1_meta_is_intra ? 32'hFFFFFFFF : 32'd0;
    wire [255:0] p0_pred_bus = {
        s1_ref_current, p0_ref_c_eff, p0_mv_c_eff, p0_ref_b_eff, p0_mv_b_eff, p0_ref_a, p0_mv_a, s1_mvd0
    };

    wire [1:0]  p0_match_cnt    = (p0_ref_a == 32'd0) + (p0_ref_b_eff == 32'd0) + (p0_ref_c_eff == 32'd0);
    wire [31:0] p0_single_match = (p0_ref_a == 32'd0) ? p0_mv_a :
                                  (p0_ref_b_eff == 32'd0) ? p0_mv_b_eff : p0_mv_c_eff;

    wire signed [15:0] p0_med_x = median3(p0_mv_a[15:0],  p0_mv_b_eff[15:0],  p0_mv_c_eff[15:0]);
    wire signed [15:0] p0_med_y = median3(p0_mv_a[31:16], p0_mv_b_eff[31:16], p0_mv_c_eff[31:16]);

    wire signed [15:0] p0_pred_x = (s1_part_shape == 8'd1 && p0_ref_b_eff == 32'd0) ? p0_mv_b_eff[15:0] :
                                   (s1_part_shape == 8'd2 && p0_ref_a == 32'd0)     ? p0_mv_a[15:0] :
                                   (p0_match_cnt == 2'd1) ? p0_single_match[15:0] : p0_med_x;

    wire signed [15:0] p0_pred_y = (s1_part_shape == 8'd1 && p0_ref_b_eff == 32'd0) ? p0_mv_b_eff[31:16] :
                                   (s1_part_shape == 8'd2 && p0_ref_a == 32'd0)     ? p0_mv_a[31:16] :
                                   (p0_match_cnt == 2'd1) ? p0_single_match[31:16] : p0_med_y;

    wire p0_skip_zero = (!s1_a_avail || !s1_b_avail) ||
                        (p0_ref_a == 32'd0 && p0_mv_a == 32'd0) ||
                        (p0_ref_b_eff == 32'd0 && p0_mv_b_eff == 32'd0);

    wire signed [15:0] mv0_x_c = s1_meta_is_skip ? (p0_skip_zero ? 16'd0 : p0_pred_x) : (p0_pred_x + s1_mvd0[15:0]);
    wire signed [15:0] mv0_y_c = s1_meta_is_skip ? (p0_skip_zero ? 16'd0 : p0_pred_y) : (p0_pred_y + s1_mvd0[31:16]);
    wire [31:0] mv0_c = {mv0_y_c, mv0_x_c};

    // Independent Partition 1 neighbor terms (from s1 FFs, parallel to P0)
    wire [31:0] p1_mv_a_16x8_c  = s1_a_avail ? s1_left_mv_q3  : 32'd0;
    wire [31:0] p1_ref_a_16x8_c = s1_a_avail ? s1_left_ref_q3 : 32'hFFFFFFFF;
    wire [31:0] p1_mv_c_16x8_c  = s1_a_avail ? s1_left_mv_q1  : 32'd0;
    wire [31:0] p1_ref_c_16x8_c = s1_a_avail ? s1_left_ref_q1 : 32'hFFFFFFFF;
    wire [31:0] p1_mv_b_8x16_c  = s1_b_avail  ? s1_q3_mv_curr  : 32'd0;
    wire [31:0] p1_ref_b_8x16_c = s1_b_avail  ? s1_q3_ref_curr : 32'hFFFFFFFF;
    wire [31:0] p1_mv_c_8x16_c  = s1_tr_avail ? s1_q2_mv_tr    : (s1_b_avail ? s1_q2_mv_curr  : 32'd0);
    wire [31:0] p1_ref_c_8x16_c = s1_tr_avail ? s1_q2_ref_tr   : (s1_b_avail ? s1_q2_ref_curr : 32'hFFFFFFFF);
    wire [31:0] p1_mv_c_pre_c   = (s1_part_shape == 8'd1) ? p1_mv_c_16x8_c  : p1_mv_c_8x16_c;
    wire [31:0] p1_ref_c_pre_c  = (s1_part_shape == 8'd1) ? p1_ref_c_16x8_c : p1_ref_c_8x16_c;

    // ---- Stage 2 Registers ----
    reg [255:0] s2_mv_pred_in;
    reg [31:0]  s2_mv0;
    reg [31:0]  s2_p1_mv_a_16x8, s2_p1_ref_a_16x8;
    reg [31:0]  s2_p1_mv_b_8x16, s2_p1_ref_b_8x16;
    reg [31:0]  s2_p1_mv_c,      s2_p1_ref_c;
    reg [31:0]  s2_left_mv_q3,   s2_left_ref_q3;
    reg         s2_a_avail, s2_meta_is_intra;
    reg [7:0]   s2_part_shape, s2_meta_mb_x;
    reg [31:0]  s2_mvd1, s2_mvd2, s2_mvd3;

    always @(posedge clk) begin
        if (!rst_n) begin
            s2_mv_pred_in    <= 256'd0;
            s2_mv0           <= 32'd0;
            s2_p1_mv_a_16x8  <= 32'd0;
            s2_p1_ref_a_16x8 <= 32'hFFFFFFFF;
            s2_p1_mv_b_8x16  <= 32'd0;
            s2_p1_ref_b_8x16 <= 32'hFFFFFFFF;
            s2_p1_mv_c       <= 32'd0;
            s2_p1_ref_c      <= 32'hFFFFFFFF;
            s2_left_mv_q3    <= 32'd0;
            s2_left_ref_q3   <= 32'hFFFFFFFF;
            s2_a_avail       <= 1'b0;
            s2_meta_is_intra <= 1'b0;
            s2_part_shape    <= 8'd0;
            s2_meta_mb_x     <= 8'd0;
            s2_mvd1          <= 32'd0;
            s2_mvd2          <= 32'd0;
            s2_mvd3          <= 32'd0;
        end else begin
            s2_mv_pred_in    <= p0_pred_bus;
            s2_mv0           <= mv0_c;
            s2_p1_mv_a_16x8  <= p1_mv_a_16x8_c;
            s2_p1_ref_a_16x8 <= p1_ref_a_16x8_c;
            s2_p1_mv_b_8x16  <= p1_mv_b_8x16_c;
            s2_p1_ref_b_8x16 <= p1_ref_b_8x16_c;
            s2_p1_mv_c       <= p1_mv_c_pre_c;
            s2_p1_ref_c      <= p1_ref_c_pre_c;
            s2_left_mv_q3    <= s1_left_mv_q3;
            s2_left_ref_q3   <= s1_left_ref_q3;
            s2_a_avail       <= s1_a_avail;
            s2_meta_is_intra <= s1_meta_is_intra;
            s2_part_shape    <= s1_part_shape;
            s2_meta_mb_x     <= s1_meta_mb_x;
            s2_mvd1          <= s1_mvd1;
            s2_mvd2          <= s1_mvd2;
            s2_mvd3          <= s1_mvd3;
        end
    end

    // ---- Stage 3 Comb: Partition 1 ONLY (16x8 and 8x16) ----
    wire [31:0] s2_ref_current = s2_meta_is_intra ? 32'hFFFFFFFF : 32'd0;
    wire [31:0] p1_mv_a  = (s2_part_shape == 8'd1) ? s2_p1_mv_a_16x8  : s2_mv0;
    wire [31:0] p1_ref_a = (s2_part_shape == 8'd1) ? s2_p1_ref_a_16x8 : 32'd0;
    wire [31:0] p1_mv_b  = (s2_part_shape == 8'd1) ? s2_mv0           : s2_p1_mv_b_8x16;
    wire [31:0] p1_ref_b = (s2_part_shape == 8'd1) ? 32'd0            : s2_p1_ref_b_8x16;
    wire [31:0] p1_mv_c  = s2_p1_mv_c;
    wire [31:0] p1_ref_c = s2_p1_ref_c;

    wire [255:0] p1_pred_bus = {
        s2_ref_current, p1_ref_c, p1_mv_c, p1_ref_b, p1_mv_b, p1_ref_a, p1_mv_a, s2_mvd1
    };

    wire [1:0]  p1_match_cnt    = (p1_ref_a == 32'd0) + (p1_ref_b == 32'd0) + (p1_ref_c == 32'd0);
    wire [31:0] p1_single_match = (p1_ref_a == 32'd0) ? p1_mv_a :
                                  (p1_ref_b == 32'd0) ? p1_mv_b : p1_mv_c;

    wire signed [15:0] p1_med_x = median3(p1_mv_a[15:0],  p1_mv_b[15:0],  p1_mv_c[15:0]);
    wire signed [15:0] p1_med_y = median3(p1_mv_a[31:16], p1_mv_b[31:16], p1_mv_c[31:16]);

    wire signed [15:0] p1_pred_x = (s2_part_shape == 8'd1 && p1_ref_a == 32'd0) ? p1_mv_a[15:0] :
                                   (s2_part_shape == 8'd2 && p1_ref_c == 32'd0) ? p1_mv_c[15:0] :
                                   (p1_match_cnt == 2'd1) ? p1_single_match[15:0] : p1_med_x;

    wire signed [15:0] p1_pred_y = (s2_part_shape == 8'd1 && p1_ref_a == 32'd0) ? p1_mv_a[31:16] :
                                   (s2_part_shape == 8'd2 && p1_ref_c == 32'd0) ? p1_mv_c[31:16] :
                                   (p1_match_cnt == 2'd1) ? p1_single_match[31:16] : p1_med_y;

    wire signed [15:0] mv1_x_c = (s2_part_shape != 8'd0) ? (p1_pred_x + s2_mvd1[15:0])  : s2_mv0[15:0];
    wire signed [15:0] mv1_y_c = (s2_part_shape != 8'd0) ? (p1_pred_y + s2_mvd1[31:16]) : s2_mv0[31:16];
    wire [31:0] mv1_c = {mv1_y_c, mv1_x_c};

    // ---- Stage 3 Registers ----
    reg [255:0] s3_mv_pred_in, s3_mv_pred_in_p1;
    reg [31:0]  s3_mv0, s3_mv1;
    reg [31:0]  s3_left_mv_q3, s3_left_ref_q3;
    reg         s3_a_avail, s3_meta_is_intra;
    reg [7:0]   s3_part_shape, s3_meta_mb_x;
    reg [31:0]  s3_mvd2, s3_mvd3;

    always @(posedge clk) begin
        if (!rst_n) begin
            s3_mv_pred_in    <= 256'd0;
            s3_mv_pred_in_p1 <= 256'd0;
            s3_mv0           <= 32'd0;
            s3_mv1           <= 32'd0;
            s3_left_mv_q3    <= 32'd0;
            s3_left_ref_q3   <= 32'hFFFFFFFF;
            s3_a_avail       <= 1'b0;
            s3_meta_is_intra <= 1'b0;
            s3_part_shape    <= 8'd0;
            s3_meta_mb_x     <= 8'd0;
            s3_mvd2          <= 32'd0;
            s3_mvd3          <= 32'd0;
        end else begin
            s3_mv_pred_in    <= s2_mv_pred_in;
            s3_mv_pred_in_p1 <= p1_pred_bus;
            s3_mv0           <= s2_mv0;
            s3_mv1           <= mv1_c;
            s3_left_mv_q3    <= s2_left_mv_q3;
            s3_left_ref_q3   <= s2_left_ref_q3;
            s3_a_avail       <= s2_a_avail;
            s3_meta_is_intra <= s2_meta_is_intra;
            s3_part_shape    <= s2_part_shape;
            s3_meta_mb_x     <= s2_meta_mb_x;
            s3_mvd2          <= s2_mvd2;
            s3_mvd3          <= s2_mvd3;
        end
    end

    // ---- Stage 4 Comb: Partition 2 ONLY ----
    wire [31:0] s3_ref_current = s3_meta_is_intra ? 32'hFFFFFFFF : 32'd0;
    wire [31:0] p2_mv_a  = s3_a_avail ? s3_left_mv_q3  : 32'd0;
    wire [31:0] p2_ref_a = s3_a_avail ? s3_left_ref_q3 : 32'hFFFFFFFF;
    wire [31:0] p2_mv_b  = s3_mv0;
    wire [31:0] p2_ref_b = 32'd0;
    wire [31:0] p2_mv_c  = s3_mv1;
    wire [31:0] p2_ref_c = 32'd0;

    wire [255:0] p2_pred_bus = {
        s3_ref_current, p2_ref_c, p2_mv_c, p2_ref_b, p2_mv_b, p2_ref_a, p2_mv_a, s3_mvd2
    };

    wire [1:0]  p2_match_cnt    = (p2_ref_a == 32'd0) + (p2_ref_b == 32'd0) + (p2_ref_c == 32'd0);
    wire [31:0] p2_single_match = (p2_ref_a == 32'd0) ? p2_mv_a :
                                  (p2_ref_b == 32'd0) ? p2_mv_b : p2_mv_c;

    wire signed [15:0] p2_med_x = median3(p2_mv_a[15:0],  p2_mv_b[15:0],  p2_mv_c[15:0]);
    wire signed [15:0] p2_med_y = median3(p2_mv_a[31:16], p2_mv_b[31:16], p2_mv_c[31:16]);

    wire signed [15:0] p2_pred_x = (p2_match_cnt == 2'd1) ? p2_single_match[15:0]  : p2_med_x;
    wire signed [15:0] p2_pred_y = (p2_match_cnt == 2'd1) ? p2_single_match[31:16] : p2_med_y;

    wire signed [15:0] mv2_x_c = (s3_part_shape == 8'd3) ? (p2_pred_x + s3_mvd2[15:0]) :
                                 (s3_part_shape == 8'd1) ? s3_mv1[15:0] : s3_mv0[15:0];
    wire signed [15:0] mv2_y_c = (s3_part_shape == 8'd3) ? (p2_pred_y + s3_mvd2[31:16]) :
                                 (s3_part_shape == 8'd1) ? s3_mv1[31:16] : s3_mv0[31:16];
    wire [31:0] mv2_c = {mv2_y_c, mv2_x_c};

    // ---- Stage 4 Registers ----
    reg [255:0] s4_mv_pred_in, s4_mv_pred_in_p1, s4_mv_pred_in_p2;
    reg [31:0]  s4_mv0, s4_mv1, s4_mv2;
    reg         s4_meta_is_intra;
    reg [7:0]   s4_part_shape, s4_meta_mb_x;
    reg [31:0]  s4_mvd3;

    always @(posedge clk) begin
        if (!rst_n) begin
            s4_mv_pred_in    <= 256'd0;
            s4_mv_pred_in_p1 <= 256'd0;
            s4_mv_pred_in_p2 <= 256'd0;
            s4_mv0           <= 32'd0;
            s4_mv1           <= 32'd0;
            s4_mv2           <= 32'd0;
            s4_meta_is_intra <= 1'b0;
            s4_part_shape    <= 8'd0;
            s4_meta_mb_x     <= 8'd0;
            s4_mvd3          <= 32'd0;
        end else begin
            s4_mv_pred_in    <= s3_mv_pred_in;
            s4_mv_pred_in_p1 <= s3_mv_pred_in_p1;
            s4_mv_pred_in_p2 <= p2_pred_bus;
            s4_mv0           <= s3_mv0;
            s4_mv1           <= s3_mv1;
            s4_mv2           <= mv2_c;
            s4_meta_is_intra <= s3_meta_is_intra;
            s4_part_shape    <= s3_part_shape;
            s4_meta_mb_x     <= s3_meta_mb_x;
            s4_mvd3          <= s3_mvd3;
        end
    end

    // ---- Stage 5 Comb: Partition 3 ONLY -> Registered Outputs ----
    wire [31:0] s4_ref_current = s4_meta_is_intra ? 32'hFFFFFFFF : 32'd0;
    wire [31:0] p3_mv_a  = s4_mv2;
    wire [31:0] p3_ref_a = 32'd0;
    wire [31:0] p3_mv_b  = s4_mv1;
    wire [31:0] p3_ref_b = 32'd0;
    wire [31:0] p3_mv_c  = s4_mv0;
    wire [31:0] p3_ref_c = 32'd0;

    wire [255:0] p3_pred_bus = {
        s4_ref_current, p3_ref_c, p3_mv_c, p3_ref_b, p3_mv_b, p3_ref_a, p3_mv_a, s4_mvd3
    };

    wire signed [15:0] p3_med_x = median3(p3_mv_a[15:0],  p3_mv_b[15:0],  p3_mv_c[15:0]);
    wire signed [15:0] p3_med_y = median3(p3_mv_a[31:16], p3_mv_b[31:16], p3_mv_c[31:16]);

    wire signed [15:0] mv3_x_c = (s4_part_shape == 8'd3) ? (p3_med_x + s4_mvd3[15:0]) :
                                 (s4_part_shape == 8'd1 || s4_part_shape == 8'd2) ? s4_mv1[15:0] : s4_mv0[15:0];
    wire signed [15:0] mv3_y_c = (s4_part_shape == 8'd3) ? (p3_med_y + s4_mvd3[31:16]) :
                                 (s4_part_shape == 8'd1 || s4_part_shape == 8'd2) ? s4_mv1[31:16] : s4_mv0[31:16];
    wire [31:0] mv3_c = {mv3_y_c, mv3_x_c};

    wire [31:0] q1_mv_c = (s4_part_shape == 8'd3) ? s4_mv1 : (s4_part_shape == 8'd1) ? s4_mv0 : (s4_part_shape == 8'd2) ? s4_mv1 : s4_mv0;
    wire [31:0] q2_mv_c = (s4_part_shape == 8'd3) ? s4_mv2 : (s4_part_shape == 8'd1) ? s4_mv1 : (s4_part_shape == 8'd2) ? s4_mv0 : s4_mv0;
    wire [31:0] q3_mv_c = (s4_part_shape == 8'd3) ? mv3_c  : (s4_part_shape == 8'd1) ? s4_mv1 : (s4_part_shape == 8'd2) ? s4_mv1 : s4_mv0;

    // ---- Stage 5 Output Registers ----
    reg [255:0] s5_mv_pred_in, s5_mv_pred_in_p1, s5_mv_pred_in_p2, s5_mv_pred_in_p3;
    reg [31:0]  s5_out_mv0, s5_out_mv1, s5_out_mv2, s5_out_mv3;
    reg [31:0]  s5_q1_mv, s5_q2_mv, s5_q3_mv;
    reg         s5_meta_is_intra;
    reg [7:0]   s5_meta_mb_x;

    always @(posedge clk) begin
        if (!rst_n) begin
            s5_mv_pred_in    <= 256'd0;
            s5_mv_pred_in_p1 <= 256'd0;
            s5_mv_pred_in_p2 <= 256'd0;
            s5_mv_pred_in_p3 <= 256'd0;
            s5_out_mv0       <= 32'd0;
            s5_out_mv1       <= 32'd0;
            s5_out_mv2       <= 32'd0;
            s5_out_mv3       <= 32'd0;
            s5_q1_mv         <= 32'd0;
            s5_q2_mv         <= 32'd0;
            s5_q3_mv         <= 32'd0;
            s5_meta_is_intra <= 1'b0;
            s5_meta_mb_x     <= 8'd0;
        end else begin
            s5_mv_pred_in    <= s4_mv_pred_in;
            s5_mv_pred_in_p1 <= s4_mv_pred_in_p1;
            s5_mv_pred_in_p2 <= s4_mv_pred_in_p2;
            s5_mv_pred_in_p3 <= p3_pred_bus;
            s5_out_mv0       <= s4_meta_is_intra ? 32'd0 : s4_mv0;
            s5_out_mv1       <= s4_meta_is_intra ? 32'd0 : s4_mv1;
            s5_out_mv2       <= s4_meta_is_intra ? 32'd0 : s4_mv2;
            s5_out_mv3       <= s4_meta_is_intra ? 32'd0 : mv3_c;
            s5_q1_mv         <= q1_mv_c;
            s5_q2_mv         <= q2_mv_c;
            s5_q3_mv         <= q3_mv_c;
            s5_meta_is_intra <= s4_meta_is_intra;
            s5_meta_mb_x     <= s4_meta_mb_x;
        end
    end

    assign mv_pred_in    = s5_mv_pred_in;
    assign mv_pred_in_p1 = s5_mv_pred_in_p1;
    assign mv_pred_in_p2 = s5_mv_pred_in_p2;
    assign mv_pred_in_p3 = s5_mv_pred_in_p3;
    assign out_mv0       = s5_out_mv0;
    assign out_mv1       = s5_out_mv1;
    assign out_mv2       = s5_out_mv2;
    assign out_mv3       = s5_out_mv3;

    // Deblock Sideband Passthrough
    wire        meta_has_nz_mask = fifo_meta_data[43];
    wire [15:0] meta_nz_luma     = meta_is_intra ? fifo_meta_data[175:160] : fifo_meta_data[207:192];
    assign out_nz_luma   = meta_has_nz_mask ? meta_nz_luma
                                            : {{4{cbp_luma[3]}}, {4{cbp_luma[2]}}, {4{cbp_luma[1]}}, {4{cbp_luma[0]}}};
    assign out_nz_chroma = (cbp_chroma > 2'd0) ? 8'hFF : 8'h00;
    assign out_is_intra  = fifo_meta_valid ? meta_is_intra : 1'b0;
    assign out_is_skip   = fifo_meta_valid ? meta_is_skip  : 1'b0;
    assign out_is_i16    = fifo_meta_valid ? meta_is_i16   : 1'b0;
    assign out_mb_type   = fifo_meta_valid ? meta_mb_type  : 8'd0;
    assign out_qp        = meta_qp;
    assign out_intra4x4_parsed   = fifo_meta_data[255:192];
    assign out_intra_chroma_mode = fifo_meta_data[58:56];

    // -------------------------------------------------------------
    // Macroblock Commit: Update Quadrant Storage from Stage-5 FFs
    // -------------------------------------------------------------
    always @(posedge clk) begin
        if (!rst_n) begin
            left_mv_q1      <= 32'd0; left_ref_q1     <= 32'hFFFFFFFF;
            left_mv_q3      <= 32'd0; left_ref_q3     <= 32'hFFFFFFFF;
            prev_top_mv_q3  <= 32'd0; prev_top_ref_q3 <= 32'hFFFFFFFF;
        end else if (fe_mb_advance) begin
            // Capture pre-overwrite top row Q3 of (mb_x, mb_y-1) as top-left neighbor D for (mb_x+1, mb_y)
            prev_top_mv_q3  <= s1_q3_mv_curr;
            prev_top_ref_q3 <= s1_q3_ref_curr;
            if (s5_meta_is_intra) begin
                left_mv_q1  <= 32'd0; left_ref_q1 <= 32'hFFFFFFFF;
                left_mv_q3  <= 32'd0; left_ref_q3 <= 32'hFFFFFFFF;
                top_mv_q2[s5_meta_mb_x] <= 32'd0; top_ref_q2[s5_meta_mb_x] <= 32'hFFFFFFFF;
                top_mv_q3[s5_meta_mb_x] <= 32'd0; top_ref_q3[s5_meta_mb_x] <= 32'hFFFFFFFF;
            end else begin
                left_mv_q1  <= s5_q1_mv; left_ref_q1 <= 32'd0;
                left_mv_q3  <= s5_q3_mv; left_ref_q3 <= 32'd0;
                top_mv_q2[s5_meta_mb_x] <= s5_q2_mv; top_ref_q2[s5_meta_mb_x] <= 32'd0;
                top_mv_q3[s5_meta_mb_x] <= s5_q3_mv; top_ref_q3[s5_meta_mb_x] <= 32'd0;
            end
        end
    end

endmodule
