`timescale 1ns / 1ps
// =============================================================================
// Module: res_buf_tdp_bram_16x16
// True Dual-Port 16x16b synchronous Block RAM helper for residual_ram_buffer.
// Port A supports mutually exclusive write (we_a) or synchronous read (q_a).
// Port B provides the second IQIT write channel (we_b).
// =============================================================================
/* verilator lint_off DECLFILENAME */
module res_buf_tdp_bram_16x16 (
    input  wire        clk,
    input  wire        we_a,
    input  wire [3:0]  addr_a,
    input  wire [15:0] din_a,
    output reg  [15:0] q_a,
    input  wire        we_b,
    input  wire [3:0]  addr_b,
    input  wire [15:0] din_b
);
    (* ram_style = "block" *) reg [15:0] mem [0:15];

    integer init_i;
    initial begin
        for (init_i = 0; init_i < 16; init_i = init_i + 1) begin
            mem[init_i] = 16'sd0;
        end
        q_a = 16'sd0;
    end

    always @(posedge clk) begin
        if (we_a) begin
            mem[addr_a] <= din_a;
        end else begin
            q_a <= mem[addr_a];
        end
    end

    always @(posedge clk) begin
        if (we_b) begin
            mem[addr_b] <= din_b;
        end
    end
endmodule
/* verilator lint_on DECLFILENAME */

// =============================================================================
// Module: residual_ram_buffer
// BRAM-backed ping-pong residual storage (256 Y, 64 U, 64 V words per bank).
// Eliminates combinational 512:1 muxes and massive FF arrays in favor of:
//   - Luma Y: 2 banks x 16 sub-lanes {y[1:0], x[1:0]} x 16x16 TDP BRAMs
//             (1-cycle synchronous read for both u_intra and u_recon lookahead)
//   - Chroma U/V: 2 banks x 4 sub-lanes addr[1:0] x 16x16 TDP BRAMs
//                 + 17-cycle hardware prefetch into a single shared 1024-bit
//                 U/V shadow register per active recon macroblock.
// =============================================================================
module residual_ram_buffer (
    input  wire          clk,
    input  wire          rst_n,

    // Ping-Pong Bank Select:
    // wr_bank: Bank written by Module 07 IQIT (0 or 1)
    // rd_bank: Bank read by Module 08 Intra and Module 10 Recon (0 or 1)
    input  wire          wr_bank,
    input  wire          rd_bank,

    // IQIT Write Ports (Dual port per plane)
    input  wire [7:0]    iqit_y_addr0,
    input  wire          iqit_y_ce0,
    input  wire          iqit_y_we0,
    input  wire [15:0]   iqit_y_d0,
    input  wire [7:0]    iqit_y_addr1,
    input  wire          iqit_y_ce1,
    input  wire          iqit_y_we1,
    input  wire [15:0]   iqit_y_d1,

    input  wire [5:0]    iqit_u_addr0,
    input  wire          iqit_u_ce0,
    input  wire          iqit_u_we0,
    input  wire [15:0]   iqit_u_d0,
    input  wire [5:0]    iqit_u_addr1,
    input  wire          iqit_u_ce1,
    input  wire          iqit_u_we1,
    input  wire [15:0]   iqit_u_d1,

    input  wire [5:0]    iqit_v_addr0,
    input  wire          iqit_v_ce0,
    input  wire          iqit_v_we0,
    input  wire [15:0]   iqit_v_d0,
    input  wire [5:0]    iqit_v_addr1,
    input  wire          iqit_v_ce1,
    input  wire          iqit_v_we1,
    input  wire [15:0]   iqit_v_d1,

    // Gating signals from CAVLC non-zero coefficient counts
    input  wire          has_nz_luma,
    input  wire          has_nz_chroma,

    // Prefetch & 1-cycle synchronous BRAM lookahead controls
    input  wire          rd_bank_ready,
    input  wire          mb_advance,
    input  wire [3:0]    recon_next_blk_cnt,

    // Consumer 1: Module 08 u_intra (Luma, 1-cycle synchronous read latency)
    input  wire [7:0]    intra_res_y_addr,
    input  wire          intra_res_y_ce,
    output wire [15:0]   intra_res_y_q0,

    // Consumer 2: Module 10 u_recon (Chroma vectors & Luma block extraction)
    input  wire [3:0]    recon_res_blk_cnt,
    output wire [255:0]  recon_luma_blk_samples,
    output wire [1023:0] recon_chroma_res_u,
    output wire [1023:0] recon_chroma_res_v,
    output wire          chroma_prefetch_done
);

    // Unused legacy port kept for interface continuity; next-block lookahead
    // drives the synchronous BRAM read address 1 cycle ahead of consumption.
    wire [3:0] unused_curr_blk_cnt = recon_res_blk_cnt;

    // -------------------------------------------------------------------------
    // X-sanitization (preserves exact cosim semantics without hurting synthesis)
    // -------------------------------------------------------------------------
`ifdef SYNTHESIS
    wire [15:0] y_d0_clean = iqit_y_d0;
    wire [15:0] y_d1_clean = iqit_y_d1;
    wire [15:0] u_d0_clean = iqit_u_d0;
    wire [15:0] u_d1_clean = iqit_u_d1;
    wire [15:0] v_d0_clean = iqit_v_d0;
    wire [15:0] v_d1_clean = iqit_v_d1;
`elsif VERILATOR
    wire [15:0] y_d0_clean = iqit_y_d0;
    wire [15:0] y_d1_clean = iqit_y_d1;
    wire [15:0] u_d0_clean = iqit_u_d0;
    wire [15:0] u_d1_clean = iqit_u_d1;
    wire [15:0] v_d0_clean = iqit_v_d0;
    wire [15:0] v_d1_clean = iqit_v_d1;
`else
    wire [15:0] y_d0_clean = (^iqit_y_d0 === 1'bx) ? 16'sd0 : iqit_y_d0;
    wire [15:0] y_d1_clean = (^iqit_y_d1 === 1'bx) ? 16'sd0 : iqit_y_d1;
    wire [15:0] u_d0_clean = (^iqit_u_d0 === 1'bx) ? 16'sd0 : iqit_u_d0;
    wire [15:0] u_d1_clean = (^iqit_u_d1 === 1'bx) ? 16'sd0 : iqit_u_d1;
    wire [15:0] v_d0_clean = (^iqit_v_d0 === 1'bx) ? 16'sd0 : iqit_v_d0;
    wire [15:0] v_d1_clean = (^iqit_v_d1 === 1'bx) ? 16'sd0 : iqit_v_d1;
`endif

    // -------------------------------------------------------------------------
    // 1. Luma Residual Storage (2 banks x 16 sub-lanes x 16 words)
    // Address layout: linear = {row[3:2], row[1:0], col[3:2], col[1:0]}
    //   lane = {row[1:0], col[1:0]} = {addr[5:4], addr[1:0]} (0..15)
    //   word = {row[3:2], col[3:2]} = {addr[7:6], addr[3:2]} (0..15)
    // -------------------------------------------------------------------------
    wire [3:0] y_wr_lane0 = {iqit_y_addr0[5:4], iqit_y_addr0[1:0]};
    wire [3:0] y_wr_word0 = {iqit_y_addr0[7:6], iqit_y_addr0[3:2]};
    wire [3:0] y_wr_lane1 = {iqit_y_addr1[5:4], iqit_y_addr1[1:0]};
    wire [3:0] y_wr_word1 = {iqit_y_addr1[7:6], iqit_y_addr1[3:2]};

    wire [3:0] intra_y_word = {intra_res_y_addr[7:6], intra_res_y_addr[3:2]};
    wire [3:0] intra_y_lane = {intra_res_y_addr[5:4], intra_res_y_addr[1:0]};
    wire [3:0] recon_y_word = {
        recon_next_blk_cnt[3],
        recon_next_blk_cnt[1],
        recon_next_blk_cnt[2],
        recon_next_blk_cnt[0]
    };

    wire [3:0] y_rd_word = intra_res_y_ce ? intra_y_word : recon_y_word;

    wire [15:0] y_b0_q [0:15];
    wire [15:0] y_b1_q [0:15];

    genvar gs;
    generate
        for (gs = 0; gs < 16; gs = gs + 1) begin : gen_y_lanes
            wire y_we0_b0 = (wr_bank == 1'b0) && iqit_y_ce0 && iqit_y_we0 && (y_wr_lane0 == gs[3:0]);
            wire y_we1_b0 = (wr_bank == 1'b0) && iqit_y_ce1 && iqit_y_we1 && (y_wr_lane1 == gs[3:0]);
            wire y_we0_b1 = (wr_bank == 1'b1) && iqit_y_ce0 && iqit_y_we0 && (y_wr_lane0 == gs[3:0]);
            wire y_we1_b1 = (wr_bank == 1'b1) && iqit_y_ce1 && iqit_y_we1 && (y_wr_lane1 == gs[3:0]);

            res_buf_tdp_bram_16x16 u_y_bank0 (
                .clk    (clk),
                .we_a   (y_we0_b0),
                .addr_a (y_we0_b0 ? y_wr_word0 : y_rd_word),
                .din_a  (y_d0_clean),
                .q_a    (y_b0_q[gs]),
                .we_b   (y_we1_b0),
                .addr_b (y_wr_word1),
                .din_b  (y_d1_clean)
            );

            res_buf_tdp_bram_16x16 u_y_bank1 (
                .clk    (clk),
                .we_a   (y_we0_b1),
                .addr_a (y_we0_b1 ? y_wr_word0 : y_rd_word),
                .din_a  (y_d0_clean),
                .q_a    (y_b1_q[gs]),
                .we_b   (y_we1_b1),
                .addr_b (y_wr_word1),
                .din_b  (y_d1_clean)
            );
        end
    endgenerate

    // -------------------------------------------------------------------------
    // 2. Consumer 1: u_intra 1-cycle synchronous read with hold register
    // -------------------------------------------------------------------------
    reg        intra_ce_d1;
    reg [3:0]  intra_lane_d1;
    reg        intra_bank_d1;
    reg        intra_nz_d1;
    reg [15:0] intra_hold_q;

    wire [15:0] intra_live_q = intra_bank_d1 ? y_b1_q[intra_lane_d1] : y_b0_q[intra_lane_d1];

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            intra_ce_d1   <= 1'b0;
            intra_lane_d1 <= 4'd0;
            intra_bank_d1 <= 1'b0;
            intra_nz_d1   <= 1'b0;
            intra_hold_q  <= 16'sd0;
        end else begin
            intra_ce_d1 <= intra_res_y_ce;
            if (intra_res_y_ce) begin
                intra_lane_d1 <= intra_y_lane;
                intra_bank_d1 <= rd_bank;
                intra_nz_d1   <= has_nz_luma;
            end
            if (intra_ce_d1) begin
                intra_hold_q <= intra_nz_d1 ? intra_live_q : 16'sd0;
            end
        end
    end

    assign intra_res_y_q0 = intra_hold_q;

    // -------------------------------------------------------------------------
    // 3. Consumer 2: u_recon Luma 4x4 block vector (registered in BRAM DOA)
    // Note: Keep 1-cycle delayed rd_bank for clean BRAM DOA alignment even on
    // bank transitions; lookahead already drove rd_bank/recon_y_word at T-1.
    // -------------------------------------------------------------------------
    reg luma_rd_bank_d1;
    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            luma_rd_bank_d1 <= 1'b0;
        end else begin
            luma_rd_bank_d1 <= rd_bank;
        end
    end

    generate
        for (gs = 0; gs < 16; gs = gs + 1) begin : gen_recon_y_pack
            assign recon_luma_blk_samples[gs*16 +: 16] =
                has_nz_luma ? (luma_rd_bank_d1 ? y_b1_q[gs] : y_b0_q[gs]) : 16'sd0;
        end
    endgenerate

    // -------------------------------------------------------------------------
    // 4. Chroma U & V Storage (2 banks x 4 sub-lanes x 16 words)
    // Address layout: lane = addr[1:0], word = addr[5:2]
    // -------------------------------------------------------------------------
    wire [1:0] u_wr_lane0 = iqit_u_addr0[1:0];
    wire [3:0] u_wr_word0 = iqit_u_addr0[5:2];
    wire [1:0] u_wr_lane1 = iqit_u_addr1[1:0];
    wire [3:0] u_wr_word1 = iqit_u_addr1[5:2];

    wire [1:0] v_wr_lane0 = iqit_v_addr0[1:0];
    wire [3:0] v_wr_word0 = iqit_v_addr0[5:2];
    wire [1:0] v_wr_lane1 = iqit_v_addr1[1:0];
    wire [3:0] v_wr_word1 = iqit_v_addr1[5:2];

    reg        pf_active;
    reg        pf_issue;
    reg [3:0]  pf_word_idx;
    reg        pf_pipe_valid;
    reg [3:0]  pf_pipe_idx;
    reg        pf_done;
    reg        pf_bank_d1;

    wire [15:0] u_b0_q [0:3];
    wire [15:0] u_b1_q [0:3];
    wire [15:0] v_b0_q [0:3];
    wire [15:0] v_b1_q [0:3];

    genvar gc;
    generate
        for (gc = 0; gc < 4; gc = gc + 1) begin : gen_uv_lanes
            wire u_we0_b0 = (wr_bank == 1'b0) && iqit_u_ce0 && iqit_u_we0 && (u_wr_lane0 == gc[1:0]);
            wire u_we1_b0 = (wr_bank == 1'b0) && iqit_u_ce1 && iqit_u_we1 && (u_wr_lane1 == gc[1:0]);
            wire u_we0_b1 = (wr_bank == 1'b1) && iqit_u_ce0 && iqit_u_we0 && (u_wr_lane0 == gc[1:0]);
            wire u_we1_b1 = (wr_bank == 1'b1) && iqit_u_ce1 && iqit_u_we1 && (u_wr_lane1 == gc[1:0]);

            wire v_we0_b0 = (wr_bank == 1'b0) && iqit_v_ce0 && iqit_v_we0 && (v_wr_lane0 == gc[1:0]);
            wire v_we1_b0 = (wr_bank == 1'b0) && iqit_v_ce1 && iqit_v_we1 && (v_wr_lane1 == gc[1:0]);
            wire v_we0_b1 = (wr_bank == 1'b1) && iqit_v_ce0 && iqit_v_we0 && (v_wr_lane0 == gc[1:0]);
            wire v_we1_b1 = (wr_bank == 1'b1) && iqit_v_ce1 && iqit_v_we1 && (v_wr_lane1 == gc[1:0]);

            res_buf_tdp_bram_16x16 u_u_bank0 (
                .clk    (clk),
                .we_a   (u_we0_b0),
                .addr_a (u_we0_b0 ? u_wr_word0 : pf_word_idx),
                .din_a  (u_d0_clean),
                .q_a    (u_b0_q[gc]),
                .we_b   (u_we1_b0),
                .addr_b (u_wr_word1),
                .din_b  (u_d1_clean)
            );

            res_buf_tdp_bram_16x16 u_u_bank1 (
                .clk    (clk),
                .we_a   (u_we0_b1),
                .addr_a (u_we0_b1 ? u_wr_word0 : pf_word_idx),
                .din_a  (u_d0_clean),
                .q_a    (u_b1_q[gc]),
                .we_b   (u_we1_b1),
                .addr_b (u_wr_word1),
                .din_b  (u_d1_clean)
            );

            res_buf_tdp_bram_16x16 u_v_bank0 (
                .clk    (clk),
                .we_a   (v_we0_b0),
                .addr_a (v_we0_b0 ? v_wr_word0 : pf_word_idx),
                .din_a  (v_d0_clean),
                .q_a    (v_b0_q[gc]),
                .we_b   (v_we1_b0),
                .addr_b (v_wr_word1),
                .din_b  (v_d1_clean)
            );

            res_buf_tdp_bram_16x16 u_v_bank1 (
                .clk    (clk),
                .we_a   (v_we0_b1),
                .addr_a (v_we0_b1 ? v_wr_word0 : pf_word_idx),
                .din_a  (v_d0_clean),
                .q_a    (v_b1_q[gc]),
                .we_b   (v_we1_b1),
                .addr_b (v_wr_word1),
                .din_b  (v_d1_clean)
            );
        end
    endgenerate

    // -------------------------------------------------------------------------
    // 5. Chroma 17-Cycle Prefetch FSM into Shared Single-Bank Shadow Registers
    // -------------------------------------------------------------------------
    reg [1023:0] chroma_u_shadow;
    reg [1023:0] chroma_v_shadow;

    initial begin
        chroma_u_shadow = 1024'd0;
        chroma_v_shadow = 1024'd0;
    end

    wire [63:0] pf_u_beat = {
        (pf_bank_d1 ? u_b1_q[3] : u_b0_q[3]),
        (pf_bank_d1 ? u_b1_q[2] : u_b0_q[2]),
        (pf_bank_d1 ? u_b1_q[1] : u_b0_q[1]),
        (pf_bank_d1 ? u_b1_q[0] : u_b0_q[0])
    };
    wire [63:0] pf_v_beat = {
        (pf_bank_d1 ? v_b1_q[3] : v_b0_q[3]),
        (pf_bank_d1 ? v_b1_q[2] : v_b0_q[2]),
        (pf_bank_d1 ? v_b1_q[1] : v_b0_q[1]),
        (pf_bank_d1 ? v_b1_q[0] : v_b0_q[0])
    };

    // Synchronous reset/clear allows Vivado to absorb reset into FDRE.R (0 output mux LUTs)
    /* verilator lint_off SYNCASYNCNET */
    always @(posedge clk) begin
        if (!rst_n || mb_advance) begin
            chroma_u_shadow <= 1024'd0;
            chroma_v_shadow <= 1024'd0;
        end else if (pf_active && pf_pipe_valid) begin
            chroma_u_shadow[pf_pipe_idx * 64 +: 64] <= pf_u_beat;
            chroma_v_shadow[pf_pipe_idx * 64 +: 64] <= pf_v_beat;
        end
    end
    /* verilator lint_on SYNCASYNCNET */

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            pf_active       <= 1'b0;
            pf_issue        <= 1'b0;
            pf_word_idx     <= 4'd0;
            pf_pipe_valid   <= 1'b0;
            pf_pipe_idx     <= 4'd0;
            pf_done         <= 1'b0;
            pf_bank_d1      <= 1'b0;
        end else if (mb_advance) begin
            pf_active     <= 1'b0;
            pf_issue      <= 1'b0;
            pf_word_idx   <= 4'd0;
            pf_pipe_valid <= 1'b0;
            pf_pipe_idx   <= 4'd0;
            pf_done       <= 1'b0;
        end else begin
            if (!pf_active && !pf_done && rd_bank_ready && has_nz_chroma) begin
                pf_active     <= 1'b1;
                pf_issue      <= 1'b1;
                pf_word_idx   <= 4'd0;
                pf_pipe_valid <= 1'b0;
            end else if (pf_active) begin
                if (pf_issue) begin
                    pf_bank_d1    <= rd_bank;
                    pf_pipe_valid <= 1'b1;
                    pf_pipe_idx   <= pf_word_idx;
                    if (pf_word_idx == 4'd15) begin
                        pf_issue <= 1'b0;
                    end else begin
                        pf_word_idx <= pf_word_idx + 4'd1;
                    end
                end else begin
                    pf_pipe_valid <= 1'b0;
                end

                if (pf_pipe_valid && (pf_pipe_idx == 4'd15)) begin
                    pf_done   <= 1'b1;
                    pf_active <= 1'b0;
                end
            end
        end
    end

    assign recon_chroma_res_u   = chroma_u_shadow;
    assign recon_chroma_res_v   = chroma_v_shadow;
    assign chroma_prefetch_done = !has_nz_chroma || pf_done;

endmodule
