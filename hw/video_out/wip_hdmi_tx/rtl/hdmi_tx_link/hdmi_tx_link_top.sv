// hdmi_tx_link_top.sv - Link-Layer Top Module (DVI-Style TMDS / Tier 1 HDMI TX)
// Integrates three DVI 1.0 TMDS encoders, a period state machine, and a 20-bit gearbox with CDC FIFO.
// Connects upstream video raster streams (148.5 MHz) to physical transceivers (74.25 MHz).
`timescale 1ns / 1ps

module hdmi_tx_link_top (
    // -------------------------------------------------------------------------
    // Upstream Video Stream Interface (tx_video_clk domain, 148.500 MHz)
    // -------------------------------------------------------------------------
    input  wire        tx_video_clk,       // 148.5 MHz fabric pixel clock
    input  wire        tx_video_rst_n,     // Active-low synchronous reset
    input  wire [23:0] vid_data,           // Native RGB pixel data {R[7:0], G[7:0], B[7:0]}
    input  wire        vid_de,             // Active-high Video Data Enable
    input  wire        vid_hsync,          // Active-high Horizontal Synchronization pulse
    input  wire        vid_vsync,          // Active-high Vertical Synchronization pulse

    // -------------------------------------------------------------------------
    // Downstream Physical Layer Interface (txoutclk domain, 74.250 MHz)
    // -------------------------------------------------------------------------
    input  wire        txoutclk,           // 74.25 MHz transceiver user clock
    input  wire        txoutclk_rst_n,     // Active-low synchronous reset
    output wire [19:0] phy_txdata_ch0,     // Channel 0 (Blue / Sync) parallel word to GTH
    output wire [19:0] phy_txdata_ch1,     // Channel 1 (Green) parallel word to GTH
    output wire [19:0] phy_txdata_ch2,     // Channel 2 (Red) parallel word to GTH

    // -------------------------------------------------------------------------
    // Telemetry & Status Flags
    // -------------------------------------------------------------------------
    output wire        link_ready,         // High when CDC FIFO is primed and actively transmitting
    output wire        fifo_overflow,      // CDC FIFO overflow error flag
    output wire        fifo_underflow,     // CDC FIFO underflow error flag
    output logic [2:0] link_state          // Period State Machine telemetry
);

    // =========================================================================
    // 1. Period State Machine (tx_video_clk domain)
    // =========================================================================
    // Tracks current transmission period: Control (Blanking) vs Active Video.
    // Contains explicit state definitions for Tier 2 extensibility (Preamble, Guard Band, Data Island).

    localparam [2:0] STATE_CONTROL     = 3'b000;
    localparam [2:0] STATE_VIDEO       = 3'b001;
    localparam [2:0] STATE_PREAMBLE    = 3'b010; // Reserved for Tier 2 HDMI InfoFrames
    localparam [2:0] STATE_GUARD_BAND  = 3'b011; // Reserved for Tier 2 HDMI Guard Bands
    localparam [2:0] STATE_DATA_ISLAND = 3'b100; // Reserved for Tier 2 HDMI Audio Packets

    logic [2:0] current_state;

    always_ff @(posedge tx_video_clk) begin
        if (!tx_video_rst_n) begin
            current_state <= STATE_CONTROL;
        end else begin
            case (current_state)
                STATE_CONTROL: begin
                    if (vid_de) current_state <= STATE_VIDEO;
                end
                STATE_VIDEO: begin
                    if (!vid_de) current_state <= STATE_CONTROL;
                end
                default: begin
                    current_state <= STATE_CONTROL;
                end
            endcase
        end
    end

    assign link_state = current_state;

    // =========================================================================
    // 2. DVI 1.0 TMDS Encoders (3 Channels)
    // =========================================================================
    // Channel 0 (Blue) : Transmits {vsync, hsync} during blanking
    // Channel 1 (Green): Fixed (0, 0) control during blanking
    // Channel 2 (Red)  : Fixed (0, 0) control during blanking

    wire [9:0] tmds_sym_ch0;
    wire [9:0] tmds_sym_ch1;
    wire [9:0] tmds_sym_ch2;

    // Channel 0: Blue (Data[7:0]), C0 = vid_hsync, C1 = vid_vsync
    tmds_encoder u_tmds_ch0 (
        .clk     (tx_video_clk),
        .rst_n   (tx_video_rst_n),
        .data_in (vid_data[7:0]),
        .c0      (vid_hsync),
        .c1      (vid_vsync),
        .de      (vid_de),
        .tmds_out(tmds_sym_ch0)
    );

    // Channel 1: Green (Data[15:8]), C0 = 0, C1 = 0
    tmds_encoder u_tmds_ch1 (
        .clk     (tx_video_clk),
        .rst_n   (tx_video_rst_n),
        .data_in (vid_data[15:8]),
        .c0      (1'b0),
        .c1      (1'b0),
        .de      (vid_de),
        .tmds_out(tmds_sym_ch1)
    );

    // Channel 2: Red (Data[23:16]), C0 = 0, C1 = 0
    tmds_encoder u_tmds_ch2 (
        .clk     (tx_video_clk),
        .rst_n   (tx_video_rst_n),
        .data_in (vid_data[23:16]),
        .c0      (1'b0),
        .c1      (1'b0),
        .de      (vid_de),
        .tmds_out(tmds_sym_ch2)
    );

    // =========================================================================
    // 3. Gearbox and Asynchronous Dual-Clock CDC FIFO
    // =========================================================================
    // Packs 10-bit symbols into 20-bit parallel words per lane and transfers
    // across the asynchronous boundary to txoutclk.

    link_gearbox_cdc #(
        .FIFO_DEPTH(16),
        .ADDR_WIDTH(4)
    ) u_gearbox_cdc (
        .tx_video_clk  (tx_video_clk),
        .tx_video_rst_n(tx_video_rst_n),
        .sym_ch0       (tmds_sym_ch0),
        .sym_ch1       (tmds_sym_ch1),
        .sym_ch2       (tmds_sym_ch2),

        .txoutclk      (txoutclk),
        .txoutclk_rst_n(txoutclk_rst_n),
        .phy_txdata_ch0(phy_txdata_ch0),
        .phy_txdata_ch1(phy_txdata_ch1),
        .phy_txdata_ch2(phy_txdata_ch2),
        .link_ready    (link_ready),

        .fifo_overflow (fifo_overflow),
        .fifo_underflow(fifo_underflow)
    );

endmodule
