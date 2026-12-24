`timescale 1ns / 1ps
// =============================================================================
// Full-System Top-Level Physical Integration Wrapper
// Integrates system_bd_wrapper (PS, MIG DDR4, SmartConnect, CDC FIFOs, VTC, Video Out)
// with h264_decoder_top (All 9 HLS Cores: NAL, CAVLC, IQIT, Intra, MC, Recon, Deblock, DPB, OutFmt)
// Target Platform: AMD Zynq UltraScale+ ZCU102 (xczu9eg-ffvb1156-2-e)
// External Pin Count: Strictly Board-Level Physical Pins (~88 Pins <= 328 IOB Limit)
// =============================================================================

module h264_system_top #(
    parameter integer C_M_AXI_DDR4_ADDR_WIDTH = 64,
    parameter integer C_M_AXI_DDR4_DATA_WIDTH = 128,
    parameter integer C_M_AXI_MC_DATA_WIDTH   = 256,
    parameter integer C_S_AXI_DIAG_ADDR_WIDTH = 6,
    parameter integer C_S_AXI_DIAG_DATA_WIDTH = 32
)(
    // -------------------------------------------------------------
    // Board Physical Reset & Clocks
    // -------------------------------------------------------------
    input  wire                                 sys_rst,          // Active-High Physical System Reset
    input  wire                                 user_si570_sysclk_clk_p, // Si570 300 MHz Differential System Clock (+)
    input  wire                                 user_si570_sysclk_clk_n, // Si570 300 MHz Differential System Clock (-)

    // -------------------------------------------------------------
    // Physical PL DDR4 Component Interface (ddr4_sdram_075: Bank 64 @ 1.2V + reset_n AH9 on Bank 65 @ 1.8V)
    // -------------------------------------------------------------
    output wire                                 ddr4_sdram_075_act_n,
    output wire [16:0]                          ddr4_sdram_075_adr,
    output wire [1:0]                           ddr4_sdram_075_ba,
    output wire [0:0]                           ddr4_sdram_075_bg,
    output wire [0:0]                           ddr4_sdram_075_ck_c,
    output wire [0:0]                           ddr4_sdram_075_ck_t,
    output wire [0:0]                           ddr4_sdram_075_cke,
    output wire [0:0]                           ddr4_sdram_075_cs_n,
    inout  wire [1:0]                           ddr4_sdram_075_dm_n,
    inout  wire [15:0]                          ddr4_sdram_075_dq,
    inout  wire [1:0]                           ddr4_sdram_075_dqs_c,
    inout  wire [1:0]                           ddr4_sdram_075_dqs_t,
    output wire [0:0]                           ddr4_sdram_075_odt,
    output wire                                 ddr4_sdram_075_reset_n,

    // -------------------------------------------------------------
    // HDMI TX Physical Interface (ZCU102 J34 / Si5324 / SN65DP159)
    // -------------------------------------------------------------
    input  wire                                 mgtrefclk0_pad_p_in,
    input  wire                                 mgtrefclk0_pad_n_in,
    output wire [2:0]                           phy_txp_out,
    output wire [2:0]                           phy_txn_out,
    output wire                                 tx_tmds_clk_p,
    output wire                                 tx_tmds_clk_n,
    inout  wire                                 hdmi_ctl_iic_scl_io,
    inout  wire                                 hdmi_ctl_iic_sda_io,
    output wire                                 hdmi_tx_en,
    output wire                                 si5324_rst_b,
    input  wire                                 hdmi_tx_hpd,
    input  wire                                 si5324_lol
);

    // =============================================================
    // Internal Interconnect Wires between BD Wrapper and Decoder Top
    // =============================================================
    wire clk_core;
    wire aresetn_core;
    wire clk_mem;
    wire aresetn_mem;
    wire vtc_vsync;

    // Color-Space Converter Output (RGB888 on clk_core -> BD S_AXIS_VIDEO)
    wire [23:0]                                 csc_rgb_tdata;
    wire                                        csc_rgb_tvalid;
    wire                                        csc_rgb_tready;
    wire                                        csc_rgb_tuser;
    wire                                        csc_rgb_tlast;

    // Internal AXI4-Stream Bitstream Ingress (from BD AXI DMA -> h264_decoder_top)
    wire [7:0]                                  bd_axis_bitstream_tdata;
    wire                                        bd_axis_bitstream_tvalid;
    wire                                        bd_axis_bitstream_tready;
    wire                                        bd_axis_bitstream_tlast;

    // AXI4 Memory-Mapped Master Channels (from h264_decoder_top -> system_bd)
    // 1. Deblock Write-Back (128-bit)
    wire [C_M_AXI_DDR4_ADDR_WIDTH-1:0]   m_axi_deblock_awaddr;
    wire [7:0]                           m_axi_deblock_awlen;
    wire [2:0]                           m_axi_deblock_awsize;
    wire [1:0]                           m_axi_deblock_awburst;
    wire [1:0]                           m_axi_deblock_awlock;
    wire [3:0]                           m_axi_deblock_awcache;
    wire [2:0]                           m_axi_deblock_awprot;
    wire [3:0]                           m_axi_deblock_awqos;
    wire [3:0]                           m_axi_deblock_awregion;
    wire                                 m_axi_deblock_awvalid;
    wire                                 m_axi_deblock_awready;
    wire [C_M_AXI_DDR4_DATA_WIDTH-1:0]   m_axi_deblock_wdata;
    wire [(C_M_AXI_DDR4_DATA_WIDTH/8)-1:0] m_axi_deblock_wstrb;
    wire                                 m_axi_deblock_wlast;
    wire                                 m_axi_deblock_wvalid;
    wire                                 m_axi_deblock_wready;
    wire [1:0]                           m_axi_deblock_bresp;
    wire                                 m_axi_deblock_bvalid;
    wire                                 m_axi_deblock_bready;

    // 2. Motion Comp Read (256-bit)
    wire [C_M_AXI_DDR4_ADDR_WIDTH-1:0]   m_axi_mc_araddr;
    wire [7:0]                           m_axi_mc_arlen;
    wire [2:0]                           m_axi_mc_arsize;
    wire [1:0]                           m_axi_mc_arburst;
    wire [1:0]                           m_axi_mc_arlock;
    wire [3:0]                           m_axi_mc_arcache;
    wire [2:0]                           m_axi_mc_arprot;
    wire [3:0]                           m_axi_mc_arqos;
    wire [3:0]                           m_axi_mc_arregion;
    wire                                 m_axi_mc_arvalid;
    wire                                 m_axi_mc_arready;
    wire [C_M_AXI_MC_DATA_WIDTH-1:0]     m_axi_mc_rdata;
    wire [1:0]                           m_axi_mc_rresp;
    wire                                 m_axi_mc_rlast;
    wire                                 m_axi_mc_rvalid;
    wire                                 m_axi_mc_rready;

    // 3. Display Read (128-bit)
    wire [C_M_AXI_DDR4_ADDR_WIDTH-1:0]   m_axi_disp_araddr;
    wire [7:0]                           m_axi_disp_arlen;
    wire [2:0]                           m_axi_disp_arsize;
    wire [1:0]                           m_axi_disp_arburst;
    wire [1:0]                           m_axi_disp_arlock;
    wire [3:0]                           m_axi_disp_arcache;
    wire [2:0]                           m_axi_disp_arprot;
    wire [3:0]                           m_axi_disp_arqos;
    wire [3:0]                           m_axi_disp_arregion;
    wire                                 m_axi_disp_arvalid;
    wire                                 m_axi_disp_arready;
    wire [C_M_AXI_DDR4_DATA_WIDTH-1:0]   m_axi_disp_rdata;
    wire [1:0]                           m_axi_disp_rresp;
    wire                                 m_axi_disp_rlast;
    wire                                 m_axi_disp_rvalid;
    wire                                 m_axi_disp_rready;

    // AXI4-Stream Video Egress (UG934: 24b RGB/4:4:4)
    wire [23:0]                          m_axis_video_tdata;
    wire                                 m_axis_video_tvalid;
    wire                                 m_axis_video_tready;
    wire                                 m_axis_video_tuser;
    wire                                 m_axis_video_tlast;

    // AXI4-Lite PS Diagnostic Register Master (from BD -> h264_decoder_top)
    wire [39:0]                          m_axi_diag_awaddr;
    wire [2:0]                           m_axi_diag_awprot;
    wire                                 m_axi_diag_awvalid;
    wire                                 m_axi_diag_awready;
    wire [31:0]                          m_axi_diag_wdata;
    wire [3:0]                           m_axi_diag_wstrb;
    wire                                 m_axi_diag_wvalid;
    wire                                 m_axi_diag_wready;
    wire [1:0]                           m_axi_diag_bresp;
    wire                                 m_axi_diag_bvalid;
    wire                                 m_axi_diag_bready;
    wire [39:0]                          m_axi_diag_araddr;
    wire [2:0]                           m_axi_diag_arprot;
    wire                                 m_axi_diag_arvalid;
    wire                                 m_axi_diag_arready;
    wire [31:0]                          m_axi_diag_rdata;
    wire [1:0]                           m_axi_diag_rresp;
    wire                                 m_axi_diag_rvalid;
    wire                                 m_axi_diag_rready;

    // =============================================================
    // Instantiation 1: Block Design Top Wrapper (system_bd_wrapper)
    // =============================================================
    system_bd_wrapper u_system_bd_wrapper (
        // Board Physical Interfaces
        .sys_rst(sys_rst),
        .user_si570_sysclk_clk_p(user_si570_sysclk_clk_p),
        .user_si570_sysclk_clk_n(user_si570_sysclk_clk_n),

        .ddr4_sdram_075_act_n(ddr4_sdram_075_act_n),
        .ddr4_sdram_075_adr(ddr4_sdram_075_adr),
        .ddr4_sdram_075_ba(ddr4_sdram_075_ba),
        .ddr4_sdram_075_bg(ddr4_sdram_075_bg),
        .ddr4_sdram_075_ck_c(ddr4_sdram_075_ck_c),
        .ddr4_sdram_075_ck_t(ddr4_sdram_075_ck_t),
        .ddr4_sdram_075_cke(ddr4_sdram_075_cke),
        .ddr4_sdram_075_cs_n(ddr4_sdram_075_cs_n),
        .ddr4_sdram_075_dm_n(ddr4_sdram_075_dm_n),
        .ddr4_sdram_075_dq(ddr4_sdram_075_dq),
        .ddr4_sdram_075_dqs_c(ddr4_sdram_075_dqs_c),
        .ddr4_sdram_075_dqs_t(ddr4_sdram_075_dqs_t),
        .ddr4_sdram_075_odt(ddr4_sdram_075_odt),
        .ddr4_sdram_075_reset_n(ddr4_sdram_075_reset_n),

        // Physical HDMI TX Outputs & Controls
        .mgtrefclk0_pad_p_in(mgtrefclk0_pad_p_in),
        .mgtrefclk0_pad_n_in(mgtrefclk0_pad_n_in),
        .phy_txp_out(phy_txp_out),
        .phy_txn_out(phy_txn_out),
        .tx_tmds_clk_p(tx_tmds_clk_p),
        .tx_tmds_clk_n(tx_tmds_clk_n),
        .hdmi_ctl_iic_scl_io(hdmi_ctl_iic_scl_io),
        .hdmi_ctl_iic_sda_io(hdmi_ctl_iic_sda_io),
        .hdmi_tx_en(hdmi_tx_en),
        .si5324_rst_b(si5324_rst_b),
        .hdmi_tx_hpd(hdmi_tx_hpd),
        .si5324_lol(si5324_lol),

        // Generated Subsystem Clocks & Resets
        .clk_core(clk_core),
        .aresetn_core(aresetn_core),
        .clk_mem(clk_mem),
        .aresetn_mem(aresetn_mem),
        .vtc_vsync(vtc_vsync),

        // AXI4-Stream Video Ingress (RGB888 from csc_ycbcr444_to_rgb888)
        .S_AXIS_VIDEO_tdata(csc_rgb_tdata),
        .S_AXIS_VIDEO_tvalid(csc_rgb_tvalid),
        .S_AXIS_VIDEO_tready(csc_rgb_tready),
        .S_AXIS_VIDEO_tuser(csc_rgb_tuser),
        .S_AXIS_VIDEO_tlast(csc_rgb_tlast),

        // AXI4-Stream Bitstream Master from AXI DMA
        .M_AXIS_BITSTREAM_tdata(bd_axis_bitstream_tdata),
        .M_AXIS_BITSTREAM_tkeep(),
        .M_AXIS_BITSTREAM_tvalid(bd_axis_bitstream_tvalid),
        .M_AXIS_BITSTREAM_tready(bd_axis_bitstream_tready),
        .M_AXIS_BITSTREAM_tlast(bd_axis_bitstream_tlast),

        // AXI4 Slave Ports facing DDR4 SmartConnect CDC FIFOs
        // 1. Deblock Write-Back (S02)
        .S_AXI_DEBLOCK_awaddr(m_axi_deblock_awaddr),
        .S_AXI_DEBLOCK_awlen(m_axi_deblock_awlen),
        .S_AXI_DEBLOCK_awsize(m_axi_deblock_awsize),
        .S_AXI_DEBLOCK_awburst(m_axi_deblock_awburst),
        .S_AXI_DEBLOCK_awlock(m_axi_deblock_awlock),
        .S_AXI_DEBLOCK_awcache(m_axi_deblock_awcache),
        .S_AXI_DEBLOCK_awprot(m_axi_deblock_awprot),
        .S_AXI_DEBLOCK_awqos(m_axi_deblock_awqos),
        .S_AXI_DEBLOCK_awregion(m_axi_deblock_awregion),
        .S_AXI_DEBLOCK_awvalid(m_axi_deblock_awvalid),
        .S_AXI_DEBLOCK_awready(m_axi_deblock_awready),
        .S_AXI_DEBLOCK_wdata(m_axi_deblock_wdata),
        .S_AXI_DEBLOCK_wstrb(m_axi_deblock_wstrb),
        .S_AXI_DEBLOCK_wlast(m_axi_deblock_wlast),
        .S_AXI_DEBLOCK_wvalid(m_axi_deblock_wvalid),
        .S_AXI_DEBLOCK_wready(m_axi_deblock_wready),
        .S_AXI_DEBLOCK_bresp(m_axi_deblock_bresp),
        .S_AXI_DEBLOCK_bvalid(m_axi_deblock_bvalid),
        .S_AXI_DEBLOCK_bready(m_axi_deblock_bready),
        .S_AXI_DEBLOCK_araddr(64'd0),
        .S_AXI_DEBLOCK_arlen(8'd0),
        .S_AXI_DEBLOCK_arsize(3'd0),
        .S_AXI_DEBLOCK_arburst(2'd0),
        .S_AXI_DEBLOCK_arlock(2'd0),
        .S_AXI_DEBLOCK_arcache(4'd0),
        .S_AXI_DEBLOCK_arprot(3'd0),
        .S_AXI_DEBLOCK_arqos(4'd0),
        .S_AXI_DEBLOCK_arregion(4'd0),
        .S_AXI_DEBLOCK_arvalid(1'b0),
        .S_AXI_DEBLOCK_arready(),
        .S_AXI_DEBLOCK_rdata(),
        .S_AXI_DEBLOCK_rresp(),
        .S_AXI_DEBLOCK_rlast(),
        .S_AXI_DEBLOCK_rvalid(),
        .S_AXI_DEBLOCK_rready(1'b0),

        // 2. Motion Comp Read (S01)
        .S_AXI_MC_awaddr(64'd0),
        .S_AXI_MC_awlen(8'd0),
        .S_AXI_MC_awsize(3'd0),
        .S_AXI_MC_awburst(2'd0),
        .S_AXI_MC_awlock(2'd0),
        .S_AXI_MC_awcache(4'd0),
        .S_AXI_MC_awprot(3'd0),
        .S_AXI_MC_awqos(4'd0),
        .S_AXI_MC_awregion(4'd0),
        .S_AXI_MC_awvalid(1'b0),
        .S_AXI_MC_awready(),
        .S_AXI_MC_wdata(256'd0),
        .S_AXI_MC_wstrb(32'd0),
        .S_AXI_MC_wlast(1'b0),
        .S_AXI_MC_wvalid(1'b0),
        .S_AXI_MC_wready(),
        .S_AXI_MC_bresp(),
        .S_AXI_MC_bvalid(),
        .S_AXI_MC_bready(1'b0),
        .S_AXI_MC_araddr(m_axi_mc_araddr),
        .S_AXI_MC_arlen(m_axi_mc_arlen),
        .S_AXI_MC_arsize(m_axi_mc_arsize),
        .S_AXI_MC_arburst(m_axi_mc_arburst),
        .S_AXI_MC_arlock(m_axi_mc_arlock),
        .S_AXI_MC_arcache(m_axi_mc_arcache),
        .S_AXI_MC_arprot(m_axi_mc_arprot),
        .S_AXI_MC_arqos(m_axi_mc_arqos),
        .S_AXI_MC_arregion(m_axi_mc_arregion),
        .S_AXI_MC_arvalid(m_axi_mc_arvalid),
        .S_AXI_MC_arready(m_axi_mc_arready),
        .S_AXI_MC_rdata(m_axi_mc_rdata),
        .S_AXI_MC_rresp(m_axi_mc_rresp),
        .S_AXI_MC_rlast(m_axi_mc_rlast),
        .S_AXI_MC_rvalid(m_axi_mc_rvalid),
        .S_AXI_MC_rready(m_axi_mc_rready),

        // 3. Display Read (S00)
        .S_AXI_DISP_awaddr(64'd0),
        .S_AXI_DISP_awlen(8'd0),
        .S_AXI_DISP_awsize(3'd0),
        .S_AXI_DISP_awburst(2'd0),
        .S_AXI_DISP_awlock(2'd0),
        .S_AXI_DISP_awcache(4'd0),
        .S_AXI_DISP_awprot(3'd0),
        .S_AXI_DISP_awqos(4'd0),
        .S_AXI_DISP_awregion(4'd0),
        .S_AXI_DISP_awvalid(1'b0),
        .S_AXI_DISP_awready(),
        .S_AXI_DISP_wdata(128'd0),
        .S_AXI_DISP_wstrb(16'd0),
        .S_AXI_DISP_wlast(1'b0),
        .S_AXI_DISP_wvalid(1'b0),
        .S_AXI_DISP_wready(),
        .S_AXI_DISP_bresp(),
        .S_AXI_DISP_bvalid(),
        .S_AXI_DISP_bready(1'b0),
        .S_AXI_DISP_araddr(m_axi_disp_araddr),
        .S_AXI_DISP_arlen(m_axi_disp_arlen),
        .S_AXI_DISP_arsize(m_axi_disp_arsize),
        .S_AXI_DISP_arburst(m_axi_disp_arburst),
        .S_AXI_DISP_arlock(m_axi_disp_arlock),
        .S_AXI_DISP_arcache(m_axi_disp_arcache),
        .S_AXI_DISP_arprot(m_axi_disp_arprot),
        .S_AXI_DISP_arqos(m_axi_disp_arqos),
        .S_AXI_DISP_arregion(m_axi_disp_arregion),
        .S_AXI_DISP_arvalid(m_axi_disp_arvalid),
        .S_AXI_DISP_arready(m_axi_disp_arready),
        .S_AXI_DISP_rdata(m_axi_disp_rdata),
        .S_AXI_DISP_rresp(m_axi_disp_rresp),
        .S_AXI_DISP_rlast(m_axi_disp_rlast),
        .S_AXI_DISP_rvalid(m_axi_disp_rvalid),
        .S_AXI_DISP_rready(m_axi_disp_rready),

        // PS Diagnostic Register AXI-Lite Master
        .M_AXI_DIAG_awaddr(m_axi_diag_awaddr),
        .M_AXI_DIAG_awprot(m_axi_diag_awprot),
        .M_AXI_DIAG_awvalid(m_axi_diag_awvalid),
        .M_AXI_DIAG_awready(m_axi_diag_awready),
        .M_AXI_DIAG_wdata(m_axi_diag_wdata),
        .M_AXI_DIAG_wstrb(m_axi_diag_wstrb),
        .M_AXI_DIAG_wvalid(m_axi_diag_wvalid),
        .M_AXI_DIAG_wready(m_axi_diag_wready),
        .M_AXI_DIAG_bresp(m_axi_diag_bresp),
        .M_AXI_DIAG_bvalid(m_axi_diag_bvalid),
        .M_AXI_DIAG_bready(m_axi_diag_bready),
        .M_AXI_DIAG_araddr(m_axi_diag_araddr),
        .M_AXI_DIAG_arprot(m_axi_diag_arprot),
        .M_AXI_DIAG_arvalid(m_axi_diag_arvalid),
        .M_AXI_DIAG_arready(m_axi_diag_arready),
        .M_AXI_DIAG_rdata(m_axi_diag_rdata),
        .M_AXI_DIAG_rresp(m_axi_diag_rresp),
        .M_AXI_DIAG_rvalid(m_axi_diag_rvalid),
        .M_AXI_DIAG_rready(m_axi_diag_rready)
    );

    // =============================================================
    // Instantiation 2: H.264 Full Decoder Core Top (h264_decoder_top)
    // Instantiates ALL 9 HLS Cores (spanning 13 Canonical Modules)
    // =============================================================
    h264_decoder_top #(
        .C_M_AXI_DDR4_ADDR_WIDTH(C_M_AXI_DDR4_ADDR_WIDTH),
        .C_M_AXI_DDR4_DATA_WIDTH(C_M_AXI_DDR4_DATA_WIDTH),
        .C_S_AXI_DIAG_ADDR_WIDTH(C_S_AXI_DIAG_ADDR_WIDTH),
        .C_S_AXI_DIAG_DATA_WIDTH(C_S_AXI_DIAG_DATA_WIDTH)
    ) u_h264_decoder_top (
        // System Clocks & Resets
        .clk_core(clk_core),
        .aresetn_core(aresetn_core),
        .clk_mem(clk_mem),
        .aresetn_mem(aresetn_mem),

        // VSYNC Timing from VTC
        .vtc_vsync(vtc_vsync),

        // Base offset for PL DDR4
        .ddr4_base_addr_offset(64'd0),

        // Internal Bitstream Ingress from BD AXI DMA
        .s_axis_bitstream_tdata(bd_axis_bitstream_tdata),
        .s_axis_bitstream_tvalid(bd_axis_bitstream_tvalid),
        .s_axis_bitstream_tready(bd_axis_bitstream_tready),
        .s_axis_bitstream_tlast(bd_axis_bitstream_tlast),

        // AXI4 Memory-Mapped Master Interfaces (facing CDC FIFOs / SmartConnect)
        // 1. Deblock Write-Back Master
        .m_axi_deblock_awaddr(m_axi_deblock_awaddr),
        .m_axi_deblock_awlen(m_axi_deblock_awlen),
        .m_axi_deblock_awsize(m_axi_deblock_awsize),
        .m_axi_deblock_awburst(m_axi_deblock_awburst),
        .m_axi_deblock_awlock(m_axi_deblock_awlock),
        .m_axi_deblock_awcache(m_axi_deblock_awcache),
        .m_axi_deblock_awprot(m_axi_deblock_awprot),
        .m_axi_deblock_awqos(m_axi_deblock_awqos),
        .m_axi_deblock_awregion(m_axi_deblock_awregion),
        .m_axi_deblock_awvalid(m_axi_deblock_awvalid),
        .m_axi_deblock_awready(m_axi_deblock_awready),
        .m_axi_deblock_wdata(m_axi_deblock_wdata),
        .m_axi_deblock_wstrb(m_axi_deblock_wstrb),
        .m_axi_deblock_wlast(m_axi_deblock_wlast),
        .m_axi_deblock_wvalid(m_axi_deblock_wvalid),
        .m_axi_deblock_wready(m_axi_deblock_wready),
        .m_axi_deblock_bresp(m_axi_deblock_bresp),
        .m_axi_deblock_bvalid(m_axi_deblock_bvalid),
        .m_axi_deblock_bready(m_axi_deblock_bready),

        // 2. Motion Comp Reference Read Master
        .m_axi_mc_araddr(m_axi_mc_araddr),
        .m_axi_mc_arlen(m_axi_mc_arlen),
        .m_axi_mc_arsize(m_axi_mc_arsize),
        .m_axi_mc_arburst(m_axi_mc_arburst),
        .m_axi_mc_arlock(m_axi_mc_arlock),
        .m_axi_mc_arcache(m_axi_mc_arcache),
        .m_axi_mc_arprot(m_axi_mc_arprot),
        .m_axi_mc_arqos(m_axi_mc_arqos),
        .m_axi_mc_arregion(m_axi_mc_arregion),
        .m_axi_mc_arvalid(m_axi_mc_arvalid),
        .m_axi_mc_arready(m_axi_mc_arready),
        .m_axi_mc_rdata(m_axi_mc_rdata),
        .m_axi_mc_rresp(m_axi_mc_rresp),
        .m_axi_mc_rlast(m_axi_mc_rlast),
        .m_axi_mc_rvalid(m_axi_mc_rvalid),
        .m_axi_mc_rready(m_axi_mc_rready),

        // 3. Display Read Master
        .m_axi_disp_araddr(m_axi_disp_araddr),
        .m_axi_disp_arlen(m_axi_disp_arlen),
        .m_axi_disp_arsize(m_axi_disp_arsize),
        .m_axi_disp_arburst(m_axi_disp_arburst),
        .m_axi_disp_arlock(m_axi_disp_arlock),
        .m_axi_disp_arcache(m_axi_disp_arcache),
        .m_axi_disp_arprot(m_axi_disp_arprot),
        .m_axi_disp_arqos(m_axi_disp_arqos),
        .m_axi_disp_arregion(m_axi_disp_arregion),
        .m_axi_disp_arvalid(m_axi_disp_arvalid),
        .m_axi_disp_arready(m_axi_disp_arready),
        .m_axi_disp_rdata(m_axi_disp_rdata),
        .m_axi_disp_rresp(m_axi_disp_rresp),
        .m_axi_disp_rlast(m_axi_disp_rlast),
        .m_axi_disp_rvalid(m_axi_disp_rvalid),
        .m_axi_disp_rready(m_axi_disp_rready),

        // Video Egress to Display Subsystem
        .m_axis_video_tdata(m_axis_video_tdata),
        .m_axis_video_tvalid(m_axis_video_tvalid),
        .m_axis_video_tready(m_axis_video_tready),
        .m_axis_video_tuser(m_axis_video_tuser),
        .m_axis_video_tlast(m_axis_video_tlast),

        // Diagnostic Slave Interface (driven by PS M_AXI_DIAG)
        .s_axi_diag_awaddr(m_axi_diag_awaddr[C_S_AXI_DIAG_ADDR_WIDTH-1:0]),
        .s_axi_diag_awvalid(m_axi_diag_awvalid),
        .s_axi_diag_awready(m_axi_diag_awready),
        .s_axi_diag_wdata(m_axi_diag_wdata),
        .s_axi_diag_wstrb(m_axi_diag_wstrb),
        .s_axi_diag_wvalid(m_axi_diag_wvalid),
        .s_axi_diag_wready(m_axi_diag_wready),
        .s_axi_diag_bresp(m_axi_diag_bresp),
        .s_axi_diag_bvalid(m_axi_diag_bvalid),
        .s_axi_diag_bready(m_axi_diag_bready),
        .s_axi_diag_araddr(m_axi_diag_araddr[C_S_AXI_DIAG_ADDR_WIDTH-1:0]),
        .s_axi_diag_arvalid(m_axi_diag_arvalid),
        .s_axi_diag_arready(m_axi_diag_arready),
        .s_axi_diag_rdata(m_axi_diag_rdata),
        .s_axi_diag_rresp(m_axi_diag_rresp),
        .s_axi_diag_rvalid(m_axi_diag_rvalid),
        .s_axi_diag_rready(m_axi_diag_rready)
    );

    // =============================================================
    // Instantiation 3: ITU-R BT.709 YCbCr 4:4:4 -> RGB888 Color Converter
    // =============================================================
    csc_ycbcr444_to_rgb888 u_csc_ycbcr444_to_rgb888 (
        .aclk          (clk_core),
        .aresetn       (aresetn_core),
        .s_axis_tdata  (m_axis_video_tdata),
        .s_axis_tvalid (m_axis_video_tvalid),
        .s_axis_tready (m_axis_video_tready),
        .s_axis_tuser  (m_axis_video_tuser),
        .s_axis_tlast  (m_axis_video_tlast),
        .m_axis_tdata  (csc_rgb_tdata),
        .m_axis_tvalid (csc_rgb_tvalid),
        .m_axis_tready (csc_rgb_tready),
        .m_axis_tuser  (csc_rgb_tuser),
        .m_axis_tlast  (csc_rgb_tlast)
    );

endmodule
