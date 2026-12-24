`timescale 1ns / 1ps
// =============================================================================
// Module: intra_neighbor_storage
// Tracks reconstructed boundary pixels for Intra Prediction (Luma & Chroma).
// Provides left[16], top[16], top_left for Luma, and
// left[8], top[8], top_left for Chroma U and V.
// =============================================================================

module intra_neighbor_storage (
    input  wire         clk,
    input  wire         rst_n,
    input  wire         slice_start,
    input  wire         fe_mb_advance,

    input  wire [7:0]   curr_mb_x,
    input  wire [7:0]   curr_mb_y,
    input  wire [7:0]   pic_width_mbs,

    // Reconstructed Macroblock Stream from recon_adder_top (Module 10)
    input  wire [3119:0] recon_mb_out_data,

    // Availability flags
    output wire         intra_top_avail,
    output wire         intra_left_avail,
    output wire         intra_tl_avail,
    output wire         intra_trmb_avail,

    // Boundary pixel contexts for intra_pred_mb_top
    output wire [127:0] intra_left_y,       // [127:0] = {left[15], ..., left[0]}
    output wire [127:0] intra_top_y,        // [127:0] = {top[15], ..., top[0]}
    output wire [7:0]   intra_tl_y,
    output wire [31:0]  intra_tr_y,         // [31:0]  = top_right_mb[4]

    output wire [63:0]  intra_left_u,       // [63:0]  = {left[7], ..., left[0]}
    output wire [63:0]  intra_top_u,        // [63:0]  = {top[7], ..., top[0]}
    output wire [7:0]   intra_tl_u,

    output wire [63:0]  intra_left_v,       // [63:0]  = {left[7], ..., left[0]}
    output wire [63:0]  intra_top_v,        // [63:0]  = {top[7], ..., top[0]}
    output wire [7:0]   intra_tl_v
);

    // 1. Geometric Availability Flags
    assign intra_top_avail  = (curr_mb_y > 8'd0);
    assign intra_left_avail = (curr_mb_x > 8'd0);
    assign intra_tl_avail   = (curr_mb_y > 8'd0) && (curr_mb_x > 8'd0);
    assign intra_trmb_avail = (curr_mb_y > 8'd0) && (curr_mb_x < pic_width_mbs - 8'd1);

    // 2. Storage Buffers
    // Immediate left MB boundary samples
    reg [127:0] left_y_reg;
    reg [63:0]  left_u_reg;
    reg [63:0]  left_v_reg;

    // Top MB line buffers inferred as Block RAM (depth 128)
    (* ram_style = "block" *) reg [127:0] top_y_linebuf [0:127];
    (* ram_style = "block" *) reg [63:0]  top_u_linebuf [0:127];
    (* ram_style = "block" *) reg [63:0]  top_v_linebuf [0:127];

    integer init_k;
    initial begin
        for (init_k = 0; init_k < 128; init_k = init_k + 1) begin
            top_y_linebuf[init_k] = {16{8'h80}};
            top_u_linebuf[init_k] = {8{8'h80}};
            top_v_linebuf[init_k] = {8{8'h80}};
        end
    end

    // Synchronous BRAM read data registers
    reg [127:0] top_y_q;
    reg [63:0]  top_u_q;
    reg [63:0]  top_v_q;
    reg [127:0] tr_mb_top_y_q;

    // Bottom-right sample of MBs stored for diagonal top-left lookups
    reg [7:0]   tl_y_reg;
    reg [7:0]   tl_u_reg;
    reg [7:0]   tl_v_reg;

    // Synchronous Read from Line Buffers
    always @(posedge clk) begin
        top_y_q       <= top_y_linebuf[curr_mb_x];
        top_u_q       <= top_u_linebuf[curr_mb_x];
        top_v_q       <= top_v_linebuf[curr_mb_x];
        tr_mb_top_y_q <= top_y_linebuf[curr_mb_x + 8'd1];
    end

    // 3. Output Assignments
    // When left is available, output left_reg; otherwise default to 128 (flat DC)
    assign intra_left_y = intra_left_avail ? left_y_reg : {16{8'h80}};
    assign intra_left_u = intra_left_avail ? left_u_reg : {8{8'h80}};
    assign intra_left_v = intra_left_avail ? left_v_reg : {8{8'h80}};

    // When top is available, output registered line buffer; otherwise default to 128
    assign intra_top_y  = intra_top_avail ? top_y_q : {16{8'h80}};
    assign intra_top_u  = intra_top_avail ? top_u_q : {8{8'h80}};
    assign intra_top_v  = intra_top_avail ? top_v_q : {8{8'h80}};

    // Top-left pixel: bottom-right corner of MB (x-1, y-1)
    assign intra_tl_y   = intra_tl_avail ? tl_y_reg : 8'h80;
    assign intra_tl_u   = intra_tl_avail ? tl_u_reg : 8'h80;
    assign intra_tl_v   = intra_tl_avail ? tl_v_reg : 8'h80;

    // Top-right MB pixel: bottom row, left 4 samples of MB (x+1, y-1)
    assign intra_tr_y   = intra_trmb_avail ? tr_mb_top_y_q[31:0] : 32'd0;

    // 4. Extraction of Committed Reconstructed Samples
    // Luma Right Column: left[y] = recon_y[y][15]
    wire [127:0] curr_recon_right_col_y = {
        recon_mb_out_data[2095:2088], // y = 15
        recon_mb_out_data[1967:1960], // y = 14
        recon_mb_out_data[1839:1832], // y = 13
        recon_mb_out_data[1711:1704], // y = 12
        recon_mb_out_data[1583:1576], // y = 11
        recon_mb_out_data[1455:1448], // y = 10
        recon_mb_out_data[1327:1320], // y = 9
        recon_mb_out_data[1199:1192], // y = 8
        recon_mb_out_data[1071:1064], // y = 7
        recon_mb_out_data[943:936],   // y = 6
        recon_mb_out_data[815:808],   // y = 5
        recon_mb_out_data[687:680],   // y = 4
        recon_mb_out_data[559:552],   // y = 3
        recon_mb_out_data[431:424],   // y = 2
        recon_mb_out_data[303:296],   // y = 1
        recon_mb_out_data[175:168]    // y = 0
    };

    // Luma Bottom Row: top[x] = recon_y[15][x]
    wire [127:0] curr_recon_bottom_row_y = {
        recon_mb_out_data[2095:2088], // x = 15
        recon_mb_out_data[2087:2080], // x = 14
        recon_mb_out_data[2079:2072], // x = 13
        recon_mb_out_data[2071:2064], // x = 12
        recon_mb_out_data[2063:2056], // x = 11
        recon_mb_out_data[2055:2048], // x = 10
        recon_mb_out_data[2047:2040], // x = 9
        recon_mb_out_data[2039:2032], // x = 8
        recon_mb_out_data[2031:2024], // x = 7
        recon_mb_out_data[2023:2016], // x = 6
        recon_mb_out_data[2015:2008], // x = 5
        recon_mb_out_data[2007:2000], // x = 4
        recon_mb_out_data[1999:1992], // x = 3
        recon_mb_out_data[1991:1984], // x = 2
        recon_mb_out_data[1983:1976], // x = 1
        recon_mb_out_data[1975:1968]  // x = 0
    };

    // Chroma U Right Column: left[y] = recon_u[y][7]
    wire [63:0] curr_recon_right_col_u = {
        recon_mb_out_data[2607:2600], // y = 7
        recon_mb_out_data[2543:2536], // y = 6
        recon_mb_out_data[2479:2472], // y = 5
        recon_mb_out_data[2415:2408], // y = 4
        recon_mb_out_data[2351:2344], // y = 3
        recon_mb_out_data[2287:2280], // y = 2
        recon_mb_out_data[2223:2216], // y = 1
        recon_mb_out_data[2159:2152]  // y = 0
    };

    // Chroma U Bottom Row: top[x] = recon_u[7][x]
    wire [63:0] curr_recon_bottom_row_u = {
        recon_mb_out_data[2607:2600], // x = 7
        recon_mb_out_data[2599:2592], // x = 6
        recon_mb_out_data[2591:2584], // x = 5
        recon_mb_out_data[2583:2576], // x = 4
        recon_mb_out_data[2575:2568], // x = 3
        recon_mb_out_data[2567:2560], // x = 2
        recon_mb_out_data[2559:2552], // x = 1
        recon_mb_out_data[2551:2544]  // x = 0
    };

    // Chroma V Right Column: left[y] = recon_v[y][7]
    wire [63:0] curr_recon_right_col_v = {
        recon_mb_out_data[3119:3112], // y = 7
        recon_mb_out_data[3055:3048], // y = 6
        recon_mb_out_data[2991:2984], // y = 5
        recon_mb_out_data[2927:2920], // y = 4
        recon_mb_out_data[2863:2856], // y = 3
        recon_mb_out_data[2799:2792], // y = 2
        recon_mb_out_data[2735:2728], // y = 1
        recon_mb_out_data[2671:2664]  // y = 0
    };

    // Chroma V Bottom Row: top[x] = recon_v[7][x]
    wire [63:0] curr_recon_bottom_row_v = {
        recon_mb_out_data[3119:3112], // x = 7
        recon_mb_out_data[3111:3104], // x = 6
        recon_mb_out_data[3103:3096], // x = 5
        recon_mb_out_data[3095:3088], // x = 4
        recon_mb_out_data[3087:3080], // x = 3
        recon_mb_out_data[3079:3072], // x = 2
        recon_mb_out_data[3071:3064], // x = 1
        recon_mb_out_data[3063:3056]  // x = 0
    };

    // 5. Update Storage Buffers on Macroblock Advance
    always @(posedge clk) begin
        if (!rst_n || slice_start) begin
            left_y_reg <= {16{8'h80}};
            left_u_reg <= {8{8'h80}};
            left_v_reg <= {8{8'h80}};
            tl_y_reg   <= 8'h80;
            tl_u_reg   <= 8'h80;
            tl_v_reg   <= 8'h80;
        end else if (fe_mb_advance) begin
            // Update left register and top-left register (cleared at start of row)
            if (curr_mb_x == pic_width_mbs - 8'd1) begin
                left_y_reg <= {16{8'h80}};
                left_u_reg <= {8{8'h80}};
                left_v_reg <= {8{8'h80}};
                tl_y_reg   <= 8'h80;
                tl_u_reg   <= 8'h80;
                tl_v_reg   <= 8'h80;
            end else begin
                left_y_reg <= curr_recon_right_col_y;
                left_u_reg <= curr_recon_right_col_u;
                left_v_reg <= curr_recon_right_col_v;
                tl_y_reg   <= top_y_q[127:120];
                tl_u_reg   <= top_u_q[63:56];
                tl_v_reg   <= top_v_q[63:56];
            end

            // Synchronous Write into Block RAM Line Buffers
            top_y_linebuf[curr_mb_x] <= curr_recon_bottom_row_y;
            top_u_linebuf[curr_mb_x] <= curr_recon_bottom_row_u;
            top_v_linebuf[curr_mb_x] <= curr_recon_bottom_row_v;
        end
    end

endmodule
