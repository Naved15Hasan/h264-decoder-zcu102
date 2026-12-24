// link_gearbox_cdc.sv - TMDS 10-to-20-bit Gearbox and Asynchronous CDC FIFO
// Packs two consecutive 10-bit symbols per channel into 20-bit words and transfers
// them across the asynchronous boundary from tx_video_clk (148.5 MHz) to txoutclk (74.25 MHz).
// Compliant with DVI 1.0 bit transmission ordering and UG576 serializer packing.
`timescale 1ns / 1ps

module link_gearbox_cdc #(
    parameter int FIFO_DEPTH = 16, // Depth must be power of 2
    parameter int ADDR_WIDTH = 4   // log2(16)
) (
    // Write Domain: tx_video_clk (148.500 MHz)
    input  wire        tx_video_clk,
    input  wire        tx_video_rst_n,
    input  wire [9:0]  sym_ch0,       // 10-bit TMDS symbol Blue/Sync
    input  wire [9:0]  sym_ch1,       // 10-bit TMDS symbol Green
    input  wire [9:0]  sym_ch2,       // 10-bit TMDS symbol Red

    // Read Domain: txoutclk (74.250 MHz)
    input  wire        txoutclk,
    input  wire        txoutclk_rst_n,
    output logic [19:0] phy_txdata_ch0, // 20-bit parallel word to GTH Channel 0
    output logic [19:0] phy_txdata_ch1, // 20-bit parallel word to GTH Channel 1
    output logic [19:0] phy_txdata_ch2, // 20-bit parallel word to GTH Channel 2
    output logic       link_ready,     // High when CDC FIFO is primed and producing valid words

    // Diagnostics / Error Status
    output logic       fifo_overflow,  // Sticky overflow in write domain
    output logic       fifo_underflow  // Sticky underflow in read domain
);

    // =========================================================================
    // 1. Gearbox: 10-bit to 20-bit Packing (tx_video_clk domain)
    // =========================================================================
    // Packs Symbol N (clock 2T) into [9:0] and Symbol N+1 (clock 2T+1) into [19:10].
    // GTH transmits TXDATA[0] first (Symbol N bit 0), complying with DVI 1.0.

    logic        gearbox_phase; // 0: capture Symbol N, 1: write 20-bit word
    logic [9:0]  hold_sym0;
    logic [9:0]  hold_sym1;
    logic [9:0]  hold_sym2;

    logic [19:0] pack_word0;
    logic [19:0] pack_word1;
    logic [19:0] pack_word2;
    logic        fifo_wr_en;

    always_ff @(posedge tx_video_clk) begin
        if (!tx_video_rst_n) begin
            gearbox_phase <= 1'b0;
            hold_sym0     <= 10'd0;
            hold_sym1     <= 10'd0;
            hold_sym2     <= 10'd0;
            pack_word0    <= 20'd0;
            pack_word1    <= 20'd0;
            pack_word2    <= 20'd0;
            fifo_wr_en    <= 1'b0;
        end else begin
            if (gearbox_phase == 1'b0) begin
                // Phase 0: Latch Symbol N (First in time)
                hold_sym0     <= sym_ch0;
                hold_sym1     <= sym_ch1;
                hold_sym2     <= sym_ch2;
                fifo_wr_en    <= 1'b0;
                gearbox_phase <= 1'b1;
            end else begin
                // Phase 1: Assemble 20-bit word with Symbol N in [9:0] and Symbol N+1 in [19:10]
                pack_word0    <= {sym_ch0, hold_sym0};
                pack_word1    <= {sym_ch1, hold_sym1};
                pack_word2    <= {sym_ch2, hold_sym2};
                fifo_wr_en    <= 1'b1;
                gearbox_phase <= 1'b0;
            end
        end
    end

    // 60-bit payload written into CDC FIFO
    wire [59:0] fifo_wdata = {pack_word2, pack_word1, pack_word0};

    // =========================================================================
    // 2. Asynchronous Dual-Clock CDC FIFO (60-bit width, 16 depth)
    // =========================================================================

    // Memory array (Distributed RAM in UltraScale+)
    (* ram_style = "distributed" *) logic [59:0] mem [0:FIFO_DEPTH-1];

    // Write pointers (tx_video_clk domain)
    logic [ADDR_WIDTH:0] wptr_bin;
    logic [ADDR_WIDTH:0] wptr_gray;

    // Read pointers (txoutclk domain)
    logic [ADDR_WIDTH:0] rptr_bin;
    logic [ADDR_WIDTH:0] rptr_gray;

    // Synchronizers: Write pointer -> Read domain
    (* ASYNC_REG = "TRUE" *) logic [ADDR_WIDTH:0] wptr_gray_sync1;
    (* ASYNC_REG = "TRUE" *) logic [ADDR_WIDTH:0] wptr_gray_sync2;

    // Synchronizers: Read pointer -> Write domain
    (* ASYNC_REG = "TRUE" *) logic [ADDR_WIDTH:0] rptr_gray_sync1;
    (* ASYNC_REG = "TRUE" *) logic [ADDR_WIDTH:0] rptr_gray_sync2;

    // Gray to Binary conversion function (5-bit)
    function automatic [ADDR_WIDTH:0] gray2bin(input [ADDR_WIDTH:0] g);
        gray2bin[4] = g[4];
        gray2bin[3] = g[4] ^ g[3];
        gray2bin[2] = g[4] ^ g[3] ^ g[2];
        gray2bin[1] = g[4] ^ g[3] ^ g[2] ^ g[1];
        gray2bin[0] = g[4] ^ g[3] ^ g[2] ^ g[1] ^ g[0];
    endfunction

    // -------------------------------------------------------------------------
    // Write Domain Logic (tx_video_clk)
    // -------------------------------------------------------------------------
    wire [ADDR_WIDTH:0] rptr_bin_wr_dom = gray2bin(rptr_gray_sync2);
    wire [ADDR_WIDTH:0] fifo_occ_wr_dom = wptr_bin - rptr_bin_wr_dom;
    wire fifo_full_wr_dom = (fifo_occ_wr_dom >= FIFO_DEPTH);

    always_ff @(posedge tx_video_clk) begin
        if (!tx_video_rst_n) begin
            wptr_bin      <= '0;
            wptr_gray     <= '0;
            fifo_overflow <= 1'b0;
        end else begin
            if (fifo_wr_en) begin
                if (fifo_full_wr_dom) begin
                    fifo_overflow <= 1'b1; // Sticky overflow indicator
                end else begin
                    mem[wptr_bin[ADDR_WIDTH-1:0]] <= fifo_wdata;
                    wptr_bin  <= wptr_bin + 1'b1;
                    wptr_gray <= ((wptr_bin + 1'b1) >> 1) ^ (wptr_bin + 1'b1);
                end
            end
        end
    end

    // Synchronize Read Pointer into Write Domain
    always_ff @(posedge tx_video_clk) begin
        if (!tx_video_rst_n) begin
            rptr_gray_sync1 <= '0;
            rptr_gray_sync2 <= '0;
        end else begin
            rptr_gray_sync1 <= rptr_gray;
            rptr_gray_sync2 <= rptr_gray_sync1;
        end
    end

    // -------------------------------------------------------------------------
    // Read Domain Logic (txoutclk)
    // -------------------------------------------------------------------------

    // Synchronize Write Pointer into Read Domain
    always_ff @(posedge txoutclk) begin
        if (!txoutclk_rst_n) begin
            wptr_gray_sync1 <= '0;
            wptr_gray_sync2 <= '0;
        end else begin
            wptr_gray_sync1 <= wptr_gray;
            wptr_gray_sync2 <= wptr_gray_sync1;
        end
    end

    wire [ADDR_WIDTH:0] wptr_bin_rd_dom = gray2bin(wptr_gray_sync2);
    wire [ADDR_WIDTH:0] fifo_occ_rd_dom = wptr_bin_rd_dom - rptr_bin;

    logic        primed;
    logic [59:0] fifo_rdata;

    always_ff @(posedge txoutclk) begin
        if (!txoutclk_rst_n) begin
            rptr_bin       <= '0;
            rptr_gray      <= '0;
            primed         <= 1'b0;
            link_ready     <= 1'b0;
            fifo_underflow <= 1'b0;
            fifo_rdata     <= 60'd0;
            phy_txdata_ch0 <= 20'd0;
            phy_txdata_ch1 <= 20'd0;
            phy_txdata_ch2 <= 20'd0;
        end else begin
            // Priming condition: Wait for FIFO occupancy to reach half-full (8 words)
            if (!primed) begin
                if (fifo_occ_rd_dom >= (FIFO_DEPTH / 2)) begin
                    primed     <= 1'b1;
                    link_ready <= 1'b1;
                end
            end else begin
                // Continuous reading once primed
                if (fifo_occ_rd_dom == 0) begin
                    fifo_underflow <= 1'b1; // Sticky underflow indicator
                end else begin
                    fifo_rdata     <= mem[rptr_bin[ADDR_WIDTH-1:0]];
                    rptr_bin       <= rptr_bin + 1'b1;
                    rptr_gray      <= ((rptr_bin + 1'b1) >> 1) ^ (rptr_bin + 1'b1);
                end
            end

            // Registered output bus to physical layer
            phy_txdata_ch0 <= fifo_rdata[19:0];
            phy_txdata_ch1 <= fifo_rdata[39:20];
            phy_txdata_ch2 <= fifo_rdata[59:40];
        end
    end

endmodule
