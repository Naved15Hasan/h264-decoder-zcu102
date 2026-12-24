// hdmi_tx_pipeline.v - Integrated 1080p60 Video & TMDS Link Pipeline (Verilog 2001 Wrapper)
// Connects vtiming_top to hdmi_tx_link_top and adapts to Video PHY AXI4-Stream format.
// Formatted as standard Verilog for Vivado IP Integrator Block Design Module Reference.
`timescale 1ns / 1ps

module hdmi_tx_pipeline (
    // Clock & Reset: Video Domain (148.500 MHz)
    (* X_INTERFACE_INFO = "xilinx.com:signal:clock:1.0 tx_video_clk CLK" *)
    (* X_INTERFACE_PARAMETER = "ASSOCIATED_RESET tx_video_rst_n" *)
    input  wire        tx_video_clk,
    (* X_INTERFACE_INFO = "xilinx.com:signal:reset:1.0 tx_video_rst_n RST" *)
    (* X_INTERFACE_PARAMETER = "POLARITY ACTIVE_LOW" *)
    input  wire        tx_video_rst_n,

    // Clock & Reset: PHY Domain (74.250 MHz)
    (* X_INTERFACE_INFO = "xilinx.com:signal:clock:1.0 txoutclk CLK" *)
    (* X_INTERFACE_PARAMETER = "ASSOCIATED_BUSIF ch0:ch1:ch2, ASSOCIATED_RESET txoutclk_rst_n" *)
    input  wire        txoutclk,
    (* X_INTERFACE_INFO = "xilinx.com:signal:reset:1.0 txoutclk_rst_n RST" *)
    (* X_INTERFACE_PARAMETER = "POLARITY ACTIVE_LOW" *)
    input  wire        txoutclk_rst_n,

    // Pattern & Source Configuration
    input  wire        ext_src_sel,   // 0: Internal TPG (vtiming_top), 1: Live External RGB888
    input  wire [1:0]  pattern_mode,  // 00: Color bars, 01: Box, 10: Cycle, 11: Grid
    input  wire        vid_out_locked, // 1: v_axi4s_vid_out locked; 0 in live mode falls back to black 1080p60 sync

    // Live External RGB888 Native Video Interface (tx_video_clk domain, 148.500 MHz)
    input  wire [23:0] ext_vid_data,  // {R[23:16], G[15:8], B[7:0]}
    input  wire        ext_vid_de,
    input  wire        ext_vid_hsync,
    input  wire        ext_vid_vsync,

    // Video PHY Controller TX AXI4-Stream Interface (Channel 0: Blue / Sync)
    output wire [39:0] ch0_tdata,
    output wire [0:0]  ch0_tuser,
    output wire        ch0_tvalid,
    input  wire        ch0_tready,

    // Video PHY Controller TX AXI4-Stream Interface (Channel 1: Green)
    output wire [39:0] ch1_tdata,
    output wire [0:0]  ch1_tuser,
    output wire        ch1_tvalid,
    input  wire        ch1_tready,

    // Video PHY Controller TX AXI4-Stream Interface (Channel 2: Red)
    output wire [39:0] ch2_tdata,
    output wire [0:0]  ch2_tuser,
    output wire        ch2_tvalid,
    input  wire        ch2_tready,

    // Status & Telemetry
    output wire        link_ready,
    output wire        fifo_overflow,
    output wire        fifo_underflow,
    output wire [2:0]  link_state
);

    // Internal Native Video Stream (148.5 MHz)
    wire        vid_de;
    wire        vid_hsync;
    wire        vid_vsync;
    wire [23:0] vid_data;
    wire        line_start;
    wire        frame_start;

    // 1. W3: Video Timing and Pattern Generator (CTA-861-G Format 16)
    (* ASYNC_REG = "TRUE" *) reg       ext_src_sel_sync_meta;
    (* ASYNC_REG = "TRUE" *) reg       ext_src_sel_sync;
    (* ASYNC_REG = "TRUE" *) reg [1:0] pattern_mode_sync_meta;
    (* ASYNC_REG = "TRUE" *) reg [1:0] pattern_mode_sync;
    (* ASYNC_REG = "TRUE" *) reg       vid_out_locked_sync_meta;
    (* ASYNC_REG = "TRUE" *) reg       vid_out_locked_sync;
    reg  init_done;
    wire tpg_rst_n = tx_video_rst_n & init_done;
    wire want_ext_src = ext_src_sel_sync && vid_out_locked_sync;

    vtiming_top #(
        .H_ACTIVE(1920),
        .H_FRONT (88),
        .H_SYNC  (44),
        .H_BACK  (148),
        .H_TOTAL (2200),
        .V_ACTIVE(1080),
        .V_FRONT (4),
        .V_SYNC  (5),
        .V_BACK  (36),
        .V_TOTAL (1125)
    ) u_vtiming_top (
        .clk         (tx_video_clk),
        .rst_n       (tpg_rst_n),
        .pattern_mode(pattern_mode_sync),
        .vid_de      (vid_de),
        .vid_hsync   (vid_hsync),
        .vid_vsync   (vid_vsync),
        .vid_data    (vid_data),
        .line_start  (line_start),
        .frame_start (frame_start)
    );

    // 1b. Registered 2:1 Frame-Safe Video Source Mux (tx_video_clk domain)
    reg [1:0]  init_cnt;
    reg        active_src_sel;
    reg        blank_wait_target;
    reg        tpg_vsync_d;
    reg        ext_vsync_d;
    reg [16:0] ext_idle_cnt;

    reg [23:0] mux_vid_data;
    reg        mux_vid_de;
    reg        mux_vid_hsync;
    reg        mux_vid_vsync;

    wire tpg_vsync_rise    = vid_vsync     && !tpg_vsync_d;
    wire ext_vsync_rise    = ext_vid_vsync && !ext_vsync_d;
    wire ext_idle_timeout  = (ext_idle_cnt >= 17'd100000);
    wire target_vsync_rise = want_ext_src ? ext_vsync_rise : tpg_vsync_rise;

    always @(posedge tx_video_clk) begin
        if (!tx_video_rst_n) begin
            ext_src_sel_sync_meta    <= 1'b0;
            ext_src_sel_sync         <= 1'b0;
            pattern_mode_sync_meta   <= 2'b00;
            pattern_mode_sync        <= 2'b00;
            vid_out_locked_sync_meta <= 1'b0;
            vid_out_locked_sync      <= 1'b0;
            init_done                <= 1'b0;
            init_cnt                 <= 2'd0;
            active_src_sel           <= 1'b0;
            blank_wait_target        <= 1'b0;
            tpg_vsync_d              <= 1'b0;
            ext_vsync_d              <= 1'b0;
            ext_idle_cnt             <= 17'd0;
            mux_vid_data             <= 24'd0;
            mux_vid_de               <= 1'b0;
            mux_vid_hsync            <= 1'b0;
            mux_vid_vsync            <= 1'b0;
        end else begin
            ext_src_sel_sync_meta    <= ext_src_sel;
            ext_src_sel_sync         <= ext_src_sel_sync_meta;
            pattern_mode_sync_meta   <= pattern_mode;
            pattern_mode_sync        <= pattern_mode_sync_meta;
            vid_out_locked_sync_meta <= vid_out_locked;
            vid_out_locked_sync      <= vid_out_locked_sync_meta;

            tpg_vsync_d <= vid_vsync;
            ext_vsync_d <= ext_vid_vsync;

            if (ext_vid_de || ext_vid_vsync) begin
                ext_idle_cnt <= 17'd0;
            end else if (!ext_idle_timeout) begin
                ext_idle_cnt <= ext_idle_cnt + 17'd1;
            end

            if (!init_done) begin
                // Wait 2 cycles for 2-FF sync to capture static ext_src_sel/locked on reset release
                if (init_cnt == 2'd2) begin
                    init_done      <= 1'b1;
                    active_src_sel <= want_ext_src;
                end else begin
                    init_cnt <= init_cnt + 2'd1;
                end
                mux_vid_data  <= 24'd0;
                mux_vid_de    <= 1'b0;
                mux_vid_hsync <= 1'b0;
                mux_vid_vsync <= 1'b0;
            end else if (blank_wait_target) begin
                mux_vid_data <= 24'd0;
                mux_vid_de   <= 1'b0;
                if (target_vsync_rise) begin
                    active_src_sel    <= want_ext_src;
                    blank_wait_target <= 1'b0;
                    mux_vid_hsync     <= want_ext_src ? ext_vid_hsync : vid_hsync;
                    mux_vid_vsync     <= want_ext_src ? ext_vid_vsync : vid_vsync;
                end else begin
                    mux_vid_hsync     <= active_src_sel ? ext_vid_hsync : vid_hsync;
                    mux_vid_vsync     <= active_src_sel ? ext_vid_vsync : vid_vsync;
                end
            end else begin
                mux_vid_de    <= active_src_sel ? ext_vid_de    : vid_de;
                mux_vid_hsync <= active_src_sel ? ext_vid_hsync : vid_hsync;
                mux_vid_vsync <= active_src_sel ? ext_vid_vsync : vid_vsync;
                mux_vid_data  <= active_src_sel
                                 ? (ext_vid_de ? ext_vid_data : 24'd0)
                                 : ((!ext_src_sel_sync && vid_de) ? vid_data : 24'd0);

                if (want_ext_src != active_src_sel) begin
                    if ((active_src_sel == 1'b0 && tpg_vsync_rise) ||
                        (active_src_sel == 1'b1 && (!vid_out_locked_sync || ext_vsync_rise || ext_idle_timeout))) begin
                        if (target_vsync_rise) begin
                            active_src_sel    <= want_ext_src;
                            blank_wait_target <= 1'b0;
                        end else begin
                            blank_wait_target <= 1'b1;
                        end
                    end
                end
            end
        end
    end

    // 2. W2: DVI 1.0 TMDS Link Layer, Gearbox, and CDC FIFO
    wire [19:0] phy_txdata_ch0;
    wire [19:0] phy_txdata_ch1;
    wire [19:0] phy_txdata_ch2;
    wire [2:0]  link_state_raw;

    (* DONT_TOUCH = "TRUE" *) reg [2:0] link_state_cdc_reg;
    always @(posedge tx_video_clk) begin
        if (!tx_video_rst_n) begin
            link_state_cdc_reg <= 3'b000;
        end else begin
            link_state_cdc_reg <= link_state_raw;
        end
    end
    assign link_state = link_state_cdc_reg;

    hdmi_tx_link_top u_hdmi_tx_link_top (
        .tx_video_clk   (tx_video_clk),
        .tx_video_rst_n (tx_video_rst_n),
        .vid_data       (mux_vid_data),
        .vid_de         (mux_vid_de),
        .vid_hsync      (mux_vid_hsync),
        .vid_vsync      (mux_vid_vsync),

        .txoutclk       (txoutclk),
        .txoutclk_rst_n (txoutclk_rst_n),
        .phy_txdata_ch0 (phy_txdata_ch0),
        .phy_txdata_ch1 (phy_txdata_ch1),
        .phy_txdata_ch2 (phy_txdata_ch2),
        .link_ready     (link_ready),
        .fifo_overflow  (fifo_overflow),
        .fifo_underflow (fifo_underflow),
        .link_state     (link_state_raw)
    );

    // 3. Adapt 20-bit TMDS parallel words to Video PHY 40-bit AXI4-Stream bus
    // In 2-byte mode (Transceiver_Width = 2):
    // Active 20-bit word is placed on [19:0]; upper bits [39:20] are zero.
    assign ch0_tdata  = {20'd0, phy_txdata_ch0};
    assign ch0_tuser  = 1'b0;
    assign ch0_tvalid = 1'b1;

    assign ch1_tdata  = {20'd0, phy_txdata_ch1};
    assign ch1_tuser  = 1'b0;
    assign ch1_tvalid = 1'b1;

    assign ch2_tdata  = {20'd0, phy_txdata_ch2};
    assign ch2_tuser  = 1'b0;
    assign ch2_tvalid = 1'b1;

endmodule
