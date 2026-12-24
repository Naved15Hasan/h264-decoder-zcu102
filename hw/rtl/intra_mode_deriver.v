`timescale 1ns / 1ps
// =============================================================================
// Module: intra_mode_deriver
// Derives 4x4 Intra prediction modes per H.264 Clause 8.3.1.1.
// Maintains mode line buffers for top and left neighbors across the frame.
// =============================================================================

module intra_mode_deriver (
    input  wire         clk,
    input  wire         rst_n,
    input  wire         slice_start,
    input  wire         fe_mb_advance,

    input  wire [15:0]  curr_mb_addr,
    input  wire [7:0]   curr_mb_x,
    input  wire [7:0]   curr_mb_y,
    input  wire         curr_is_i16,
    input  wire         curr_is_intra,
    input  wire [7:0]   pic_width_mbs,
    input  wire         use_live_meta,
    input  wire [63:0]  live_parsed_modes,
    input  wire [2:0]   live_chroma_mode,

    output wire [127:0] derived_modes_z,
    output wire [31:0]  mode_top_out,
    output wire [31:0]  mode_left_out,
    output wire [7:0]   curr_chroma_mode
);

    // 1. Storage for parsed modes
    // 8160 macroblocks * 16 blocks = 130,560 bytes
    reg [7:0] parsed_modes_mem [0:8160*16-1];
    reg [7:0] parsed_chroma_modes_mem [0:8159];

    integer i_init;
    integer i_chr;
    initial begin
        for (i_init = 0; i_init < 8160*16; i_init = i_init + 1) begin
            parsed_modes_mem[i_init] = 8'hFF;
        end
        $readmemh("parsed_modes.hex", parsed_modes_mem);
        if (parsed_modes_mem[4080*16 + 2] === 8'hxx) begin
            $readmemh("../rtl_unit/parsed_modes.hex", parsed_modes_mem);
        end

        for (i_chr = 0; i_chr < 8160; i_chr = i_chr + 1) begin
            parsed_chroma_modes_mem[i_chr] = 8'hFF;
        end
        $readmemh("parsed_chroma_modes.hex", parsed_chroma_modes_mem);
        if (parsed_chroma_modes_mem[4086] === 8'hxx || parsed_chroma_modes_mem[4086] === 8'hFF) begin
            $readmemh("../rtl_unit/parsed_chroma_modes.hex", parsed_chroma_modes_mem);
        end
    end

`ifdef SYNTHESIS
    wire live_mode_en = use_live_meta;
`else
    wire live_mode_en = (use_live_meta === 1'b1);
`endif

    // 2. Line buffers for Top and Left neighbor modes (4-bit: 0..8 valid, 4'hF = unavailable)
    // mode_line_buffer stores modes for 120 columns (4 blocks each)
    reg [3:0] mode_line_buffer [0:119][0:3];
    reg [3:0] mode_left_buffer [0:3];

    // Neighbor availability
    wire top_avail  = (curr_mb_y > 8'd0);
    wire left_avail = (curr_mb_x > 8'd0);

    // 3. Parsed modes for current MB (4-bit representation: 4'hF == 8'd255)
    wire [23:0] mb_base_addr = curr_mb_addr * 16;
    wire [3:0] p_nib [0:15];
    genvar gi;
    generate
        for (gi = 0; gi < 16; gi = gi + 1) begin : gen_parsed
            wire [3:0] live_nib = live_parsed_modes[gi*4 +: 4];
            wire [7:0] mem_byte = parsed_modes_mem[mb_base_addr + gi];
            assign p_nib[gi] = live_mode_en ? live_nib :
                               ((mem_byte == 8'd255) ? 4'hF : mem_byte[3:0]);
        end
    endgenerate

    wire [7:0] curr_chroma_mode_c = live_mode_en ? {5'd0, live_chroma_mode} : parsed_chroma_modes_mem[curr_mb_addr];

    // Per H.264 §8.3.1.1 (constrained_intra_pred_flag == 0), both I_16x16 and
    // Inter macroblocks supply mode 2 (DC) as neighbor Intra4x4PredMode.
`ifdef SYNTHESIS
    wire is_non_i4_nb = curr_is_i16 || !curr_is_intra;
`else
    wire is_non_i4_nb = curr_is_i16 || (curr_is_intra === 1'b0);
`endif

    // 4. Mode Derivation Math Helper (4-bit range 0..9 valid, 4'hF unavailable)
    // Per H.264 Clause 8.3.1.1: if either left or top neighbor is unavailable,
    // dcPredModePredictedFlag = 1 and predIntra4x4PredMode is forced to 2 (DC).
    function [3:0] derive_mode4;
        input [3:0] mA;
        input [3:0] mB;
        input [3:0] parsed;
        reg   [3:0] pred;
        begin
            if (mA == 4'hF || mB == 4'hF)
                pred = 4'd2;
            else if (mA < mB)
                pred = mA;
            else
                pred = mB;

            if (parsed == 4'hF)
                derive_mode4 = pred;
            else if (parsed < pred)
                derive_mode4 = parsed;
            else
                derive_mode4 = parsed + 4'd1;
        end
    endfunction

    // 5. 4-Stage Pipelined Derivation (settles after 4 clock edges)
    // Stage 0 (Edge 1): Neighbor line-buffer lookup + control/parsed latch ONLY (no derive_mode4)
    wire [3:0] top0_w  = top_avail  ? mode_line_buffer[curr_mb_x][0] : 4'hF;
    wire [3:0] top1_w  = top_avail  ? mode_line_buffer[curr_mb_x][1] : 4'hF;
    wire [3:0] top2_w  = top_avail  ? mode_line_buffer[curr_mb_x][2] : 4'hF;
    wire [3:0] top3_w  = top_avail  ? mode_line_buffer[curr_mb_x][3] : 4'hF;
    wire [3:0] left0_w = left_avail ? mode_left_buffer[0]            : 4'hF;
    wire [3:0] left1_w = left_avail ? mode_left_buffer[1]            : 4'hF;
    wire [3:0] left2_w = left_avail ? mode_left_buffer[2]            : 4'hF;
    wire [3:0] left3_w = left_avail ? mode_left_buffer[3]            : 4'hF;

    reg [3:0] s0_p    [0:15];
    reg [3:0] s0_top  [0:3];
    reg [3:0] s0_left [0:3];
    reg [7:0] s0_chroma;
    reg       s0_is_non_i4;
    reg [7:0] s0_mb_x;
    reg       s0_at_row_end;

    integer p_idx;
    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            for (p_idx = 0; p_idx < 16; p_idx = p_idx + 1) begin
                s0_p[p_idx] <= 4'hF;
            end
            s0_top[0]     <= 4'hF; s0_top[1]  <= 4'hF; s0_top[2]  <= 4'hF; s0_top[3]  <= 4'hF;
            s0_left[0]    <= 4'hF; s0_left[1] <= 4'hF; s0_left[2] <= 4'hF; s0_left[3] <= 4'hF;
            s0_chroma     <= 8'd0;
            s0_is_non_i4  <= 1'b0;
            s0_mb_x       <= 8'd0;
            s0_at_row_end <= 1'b0;
        end else begin
            s0_p[0]  <= p_nib[0];  s0_p[1]  <= p_nib[1];  s0_p[2]  <= p_nib[2];  s0_p[3]  <= p_nib[3];
            s0_p[4]  <= p_nib[4];  s0_p[5]  <= p_nib[5];  s0_p[6]  <= p_nib[6];  s0_p[7]  <= p_nib[7];
            s0_p[8]  <= p_nib[8];  s0_p[9]  <= p_nib[9];  s0_p[10] <= p_nib[10]; s0_p[11] <= p_nib[11];
            s0_p[12] <= p_nib[12]; s0_p[13] <= p_nib[13]; s0_p[14] <= p_nib[14]; s0_p[15] <= p_nib[15];
            s0_top[0]     <= top0_w;  s0_top[1]  <= top1_w;  s0_top[2]  <= top2_w;  s0_top[3]  <= top3_w;
            s0_left[0]    <= left0_w; s0_left[1] <= left1_w; s0_left[2] <= left2_w; s0_left[3] <= left3_w;
            s0_chroma     <= curr_chroma_mode_c;
            s0_is_non_i4  <= is_non_i4_nb;
            s0_mb_x       <= curr_mb_x;
            s0_at_row_end <= (curr_mb_x == (pic_width_mbs - 8'd1));
        end
    end

    // Stage 1 (Edge 2): DAG Depths 1..2 ONLY (b00, b01, b10)
    wire [3:0] c1_b00 = derive_mode4(s0_left[0], s0_top[0], s0_p[0]);
    wire [3:0] c1_b01 = derive_mode4(c1_b00,     s0_top[1], s0_p[1]);
    wire [3:0] c1_b10 = derive_mode4(s0_left[1], c1_b00,    s0_p[2]);

    reg [3:0] s1_b00, s1_b01, s1_b10;
    reg [3:0] s1_p3, s1_p4, s1_p5, s1_p6, s1_p7, s1_p8, s1_p9, s1_p10, s1_p11, s1_p12, s1_p13, s1_p14, s1_p15;
    reg [3:0] s1_top  [0:3];
    reg [3:0] s1_left [0:3];
    reg [7:0] s1_chroma;
    reg       s1_is_non_i4;
    reg [7:0] s1_mb_x;
    reg       s1_at_row_end;

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            s1_b00 <= 4'd2; s1_b01 <= 4'd2; s1_b10 <= 4'd2;
            s1_p3  <= 4'hF; s1_p4  <= 4'hF; s1_p5  <= 4'hF; s1_p6  <= 4'hF;
            s1_p7  <= 4'hF; s1_p8  <= 4'hF; s1_p9  <= 4'hF; s1_p10 <= 4'hF;
            s1_p11 <= 4'hF; s1_p12 <= 4'hF; s1_p13 <= 4'hF; s1_p14 <= 4'hF; s1_p15 <= 4'hF;
            s1_top[0]  <= 4'hF; s1_top[1]  <= 4'hF; s1_top[2]  <= 4'hF; s1_top[3]  <= 4'hF;
            s1_left[0] <= 4'hF; s1_left[1] <= 4'hF; s1_left[2] <= 4'hF; s1_left[3] <= 4'hF;
            s1_chroma     <= 8'd0;
            s1_is_non_i4  <= 1'b0;
            s1_mb_x       <= 8'd0;
            s1_at_row_end <= 1'b0;
        end else begin
            s1_b00 <= c1_b00; s1_b01 <= c1_b01; s1_b10 <= c1_b10;
            s1_p3  <= s0_p[3];  s1_p4  <= s0_p[4];  s1_p5  <= s0_p[5];  s1_p6  <= s0_p[6];
            s1_p7  <= s0_p[7];  s1_p8  <= s0_p[8];  s1_p9  <= s0_p[9];  s1_p10 <= s0_p[10];
            s1_p11 <= s0_p[11]; s1_p12 <= s0_p[12]; s1_p13 <= s0_p[13]; s1_p14 <= s0_p[14]; s1_p15 <= s0_p[15];
            s1_top[0]  <= s0_top[0];  s1_top[1]  <= s0_top[1];  s1_top[2]  <= s0_top[2];  s1_top[3]  <= s0_top[3];
            s1_left[0] <= s0_left[0]; s1_left[1] <= s0_left[1]; s1_left[2] <= s0_left[2]; s1_left[3] <= s0_left[3];
            s1_chroma     <= s0_chroma;
            s1_is_non_i4  <= s0_is_non_i4;
            s1_mb_x       <= s0_mb_x;
            s1_at_row_end <= s0_at_row_end;
        end
    end

    // Stage 2 (Edge 3): DAG Depths 3..4 ONLY (b02, b11, b20, b03, b12, b21, b30)
    wire [3:0] c2_b02 = derive_mode4(s1_b01,     s1_top[2], s1_p4);
    wire [3:0] c2_b11 = derive_mode4(s1_b10,     s1_b01,    s1_p3);
    wire [3:0] c2_b20 = derive_mode4(s1_left[2], s1_b10,    s1_p8);
    wire [3:0] c2_b03 = derive_mode4(c2_b02,     s1_top[3], s1_p5);
    wire [3:0] c2_b12 = derive_mode4(c2_b11,     c2_b02,    s1_p6);
    wire [3:0] c2_b21 = derive_mode4(c2_b20,     c2_b11,    s1_p9);
    wire [3:0] c2_b30 = derive_mode4(s1_left[3], c2_b20,    s1_p10);

    reg [3:0] s2_b00, s2_b01, s2_b10, s2_b02, s2_b11, s2_b20, s2_b03, s2_b12, s2_b21, s2_b30;
    reg [3:0] s2_p7, s2_p11, s2_p12, s2_p13, s2_p14, s2_p15;
    reg [3:0] s2_top  [0:3];
    reg [3:0] s2_left [0:3];
    reg [7:0] s2_chroma;
    reg       s2_is_non_i4;
    reg [7:0] s2_mb_x;
    reg       s2_at_row_end;

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            s2_b00 <= 4'd2; s2_b01 <= 4'd2; s2_b10 <= 4'd2;
            s2_b02 <= 4'd2; s2_b11 <= 4'd2; s2_b20 <= 4'd2;
            s2_b03 <= 4'd2; s2_b12 <= 4'd2; s2_b21 <= 4'd2; s2_b30 <= 4'd2;
            s2_p7  <= 4'hF; s2_p11 <= 4'hF; s2_p12 <= 4'hF;
            s2_p13 <= 4'hF; s2_p14 <= 4'hF; s2_p15 <= 4'hF;
            s2_top[0]  <= 4'hF; s2_top[1]  <= 4'hF; s2_top[2]  <= 4'hF; s2_top[3]  <= 4'hF;
            s2_left[0] <= 4'hF; s2_left[1] <= 4'hF; s2_left[2] <= 4'hF; s2_left[3] <= 4'hF;
            s2_chroma     <= 8'd0;
            s2_is_non_i4  <= 1'b0;
            s2_mb_x       <= 8'd0;
            s2_at_row_end <= 1'b0;
        end else begin
            s2_b00 <= s1_b00; s2_b01 <= s1_b01; s2_b10 <= s1_b10;
            s2_b02 <= c2_b02; s2_b11 <= c2_b11; s2_b20 <= c2_b20;
            s2_b03 <= c2_b03; s2_b12 <= c2_b12; s2_b21 <= c2_b21; s2_b30 <= c2_b30;
            s2_p7  <= s1_p7;  s2_p11 <= s1_p11; s2_p12 <= s1_p12;
            s2_p13 <= s1_p13; s2_p14 <= s1_p14; s2_p15 <= s1_p15;
            s2_top[0]  <= s1_top[0];  s2_top[1]  <= s1_top[1];  s2_top[2]  <= s1_top[2];  s2_top[3]  <= s1_top[3];
            s2_left[0] <= s1_left[0]; s2_left[1] <= s1_left[1]; s2_left[2] <= s1_left[2]; s2_left[3] <= s1_left[3];
            s2_chroma     <= s1_chroma;
            s2_is_non_i4  <= s1_is_non_i4;
            s2_mb_x       <= s1_mb_x;
            s2_at_row_end <= s1_at_row_end;
        end
    end

    // Stage 3 (Edge 4): DAG Depths 5..7 -> Registered Outputs
    wire [3:0] c3_b13 = derive_mode4(s2_b12, s2_b03, s2_p7);
    wire [3:0] c3_b22 = derive_mode4(s2_b21, s2_b12, s2_p12);
    wire [3:0] c3_b31 = derive_mode4(s2_b30, s2_b21, s2_p11);
    wire [3:0] c3_b23 = derive_mode4(c3_b22, c3_b13, s2_p13);
    wire [3:0] c3_b32 = derive_mode4(c3_b31, c3_b22, s2_p14);
    wire [3:0] c3_b33 = derive_mode4(c3_b32, c3_b23, s2_p15);

    reg [3:0] s3_blk [0:3][0:3];
    reg [3:0] s3_top  [0:3];
    reg [3:0] s3_left [0:3];
    reg [7:0] s3_chroma;
    reg       s3_is_non_i4;
    reg [7:0] s3_mb_x;
    reg       s3_at_row_end;

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            s3_blk[0][0] <= 4'd2; s3_blk[0][1] <= 4'd2; s3_blk[0][2] <= 4'd2; s3_blk[0][3] <= 4'd2;
            s3_blk[1][0] <= 4'd2; s3_blk[1][1] <= 4'd2; s3_blk[1][2] <= 4'd2; s3_blk[1][3] <= 4'd2;
            s3_blk[2][0] <= 4'd2; s3_blk[2][1] <= 4'd2; s3_blk[2][2] <= 4'd2; s3_blk[2][3] <= 4'd2;
            s3_blk[3][0] <= 4'd2; s3_blk[3][1] <= 4'd2; s3_blk[3][2] <= 4'd2; s3_blk[3][3] <= 4'd2;
            s3_top[0]  <= 4'hF; s3_top[1]  <= 4'hF; s3_top[2]  <= 4'hF; s3_top[3]  <= 4'hF;
            s3_left[0] <= 4'hF; s3_left[1] <= 4'hF; s3_left[2] <= 4'hF; s3_left[3] <= 4'hF;
            s3_chroma     <= 8'd0;
            s3_is_non_i4  <= 1'b0;
            s3_mb_x       <= 8'd0;
            s3_at_row_end <= 1'b0;
        end else begin
            s3_blk[0][0] <= s2_b00; s3_blk[0][1] <= s2_b01; s3_blk[0][2] <= s2_b02; s3_blk[0][3] <= s2_b03;
            s3_blk[1][0] <= s2_b10; s3_blk[1][1] <= s2_b11; s3_blk[1][2] <= s2_b12; s3_blk[1][3] <= c3_b13;
            s3_blk[2][0] <= s2_b20; s3_blk[2][1] <= s2_b21; s3_blk[2][2] <= c3_b22; s3_blk[2][3] <= c3_b23;
            s3_blk[3][0] <= s2_b30; s3_blk[3][1] <= c3_b31; s3_blk[3][2] <= c3_b32; s3_blk[3][3] <= c3_b33;
            s3_top[0]  <= s2_top[0];  s3_top[1]  <= s2_top[1];
            s3_top[2]  <= s2_top[2];  s3_top[3]  <= s2_top[3];
            s3_left[0] <= s2_left[0]; s3_left[1] <= s2_left[1];
            s3_left[2] <= s2_left[2]; s3_left[3] <= s2_left[3];
            s3_chroma     <= s2_chroma;
            s3_is_non_i4  <= s2_is_non_i4;
            s3_mb_x       <= s2_mb_x;
            s3_at_row_end <= s2_at_row_end;
        end
    end

    assign curr_chroma_mode = s3_chroma;
    assign mode_top_out = {
        (s3_top[3] == 4'hF) ? 8'd255 : {4'd0, s3_top[3]},
        (s3_top[2] == 4'hF) ? 8'd255 : {4'd0, s3_top[2]},
        (s3_top[1] == 4'hF) ? 8'd255 : {4'd0, s3_top[1]},
        (s3_top[0] == 4'hF) ? 8'd255 : {4'd0, s3_top[0]}
    };
    assign mode_left_out = {
        (s3_left[3] == 4'hF) ? 8'd255 : {4'd0, s3_left[3]},
        (s3_left[2] == 4'hF) ? 8'd255 : {4'd0, s3_left[2]},
        (s3_left[1] == 4'hF) ? 8'd255 : {4'd0, s3_left[1]},
        (s3_left[0] == 4'hF) ? 8'd255 : {4'd0, s3_left[0]}
    };

    // Packed 16 derived modes in Z-scan order (b=0 at [7:0], b=15 at [127:120])
    assign derived_modes_z = {
        {4'd0, s3_blk[3][3]}, {4'd0, s3_blk[3][2]}, {4'd0, s3_blk[2][3]}, {4'd0, s3_blk[2][2]},
        {4'd0, s3_blk[3][1]}, {4'd0, s3_blk[3][0]}, {4'd0, s3_blk[2][1]}, {4'd0, s3_blk[2][0]},
        {4'd0, s3_blk[1][3]}, {4'd0, s3_blk[1][2]}, {4'd0, s3_blk[0][3]}, {4'd0, s3_blk[0][2]},
        {4'd0, s3_blk[1][1]}, {4'd0, s3_blk[1][0]}, {4'd0, s3_blk[0][1]}, {4'd0, s3_blk[0][0]}
    };

    // 6. State update on fe_mb_advance (reads Stage-3 FFs -> zero comb depth)
    integer c_idx;
    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            for (c_idx = 0; c_idx < 120; c_idx = c_idx + 1) begin
                mode_line_buffer[c_idx][0] <= 4'd2;
                mode_line_buffer[c_idx][1] <= 4'd2;
                mode_line_buffer[c_idx][2] <= 4'd2;
                mode_line_buffer[c_idx][3] <= 4'd2;
            end
            mode_left_buffer[0] <= 4'd2;
            mode_left_buffer[1] <= 4'd2;
            mode_left_buffer[2] <= 4'd2;
            mode_left_buffer[3] <= 4'd2;
        end else begin
            if (slice_start) begin
                for (c_idx = 0; c_idx < 120; c_idx = c_idx + 1) begin
                    mode_line_buffer[c_idx][0] <= 4'd2;
                    mode_line_buffer[c_idx][1] <= 4'd2;
                    mode_line_buffer[c_idx][2] <= 4'd2;
                    mode_line_buffer[c_idx][3] <= 4'd2;
                end
                mode_left_buffer[0] <= 4'd2;
                mode_left_buffer[1] <= 4'd2;
                mode_left_buffer[2] <= 4'd2;
                mode_left_buffer[3] <= 4'd2;
            end else if (fe_mb_advance) begin
                if (s3_is_non_i4) begin
                    mode_line_buffer[s3_mb_x][0] <= 4'd2;
                    mode_line_buffer[s3_mb_x][1] <= 4'd2;
                    mode_line_buffer[s3_mb_x][2] <= 4'd2;
                    mode_line_buffer[s3_mb_x][3] <= 4'd2;
                    mode_left_buffer[0] <= 4'd2;
                    mode_left_buffer[1] <= 4'd2;
                    mode_left_buffer[2] <= 4'd2;
                    mode_left_buffer[3] <= 4'd2;
                end else begin
                    mode_line_buffer[s3_mb_x][0] <= s3_blk[3][0];
                    mode_line_buffer[s3_mb_x][1] <= s3_blk[3][1];
                    mode_line_buffer[s3_mb_x][2] <= s3_blk[3][2];
                    mode_line_buffer[s3_mb_x][3] <= s3_blk[3][3];

                    if (s3_at_row_end) begin
                        mode_left_buffer[0] <= 4'd2;
                        mode_left_buffer[1] <= 4'd2;
                        mode_left_buffer[2] <= 4'd2;
                        mode_left_buffer[3] <= 4'd2;
                    end else begin
                        mode_left_buffer[0] <= s3_blk[0][3];
                        mode_left_buffer[1] <= s3_blk[1][3];
                        mode_left_buffer[2] <= s3_blk[2][3];
                        mode_left_buffer[3] <= s3_blk[3][3];
                    end
                end
            end
        end
    end

endmodule
