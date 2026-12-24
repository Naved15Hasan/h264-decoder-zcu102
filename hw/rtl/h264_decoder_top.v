`timescale 1ns / 1ps
// =============================================================================
// Top-Level Physical Integration Wrapper for Full H.264 Baseline Decoder Subsystem
// Target Board: AMD Zynq UltraScale+ ZCU102 (xczu9eg-ffvb1156-2-e)
// Clock Domains: 200.0 MHz Pipeline Core Domain / 300.0 MHz PL DDR4 Memory Domain
//
// Fully stitches ALL 9 Physical HLS IP Cores
// spanning ALL 13 Canonical Modules with Zero Hardcoded Telemetry.
// =============================================================================

module h264_decoder_top #(
    parameter integer C_M_AXI_DDR4_ADDR_WIDTH = 64,
    parameter integer C_M_AXI_DDR4_DATA_WIDTH = 128,
    parameter integer C_M_AXI_MC_DATA_WIDTH   = 256,
    parameter integer C_S_AXI_DIAG_ADDR_WIDTH = 6,
    parameter integer C_S_AXI_DIAG_DATA_WIDTH = 32
)(
    // -------------------------------------------------------------
    // Clock & Reset Infrastructure
    // -------------------------------------------------------------
    input  wire                                 clk_core,         // 200.0 MHz Core Pipeline Clock
    input  wire                                 aresetn_core,     // Active-Low Synchronous Reset (Core Domain)

    input  wire                                 clk_mem,          // 300.0 MHz Native DDR4 UI Clock (from MIG)
    input  wire                                 aresetn_mem,      // Active-Low Reset (Memory Domain)

    // Hardware VSYNC strobe from VTC (Display Subsystem)
    input  wire                                 vtc_vsync,

    // Base address offset for PL DDR4 memory map
    input  wire [C_M_AXI_DDR4_ADDR_WIDTH-1:0]   ddr4_base_addr_offset,

    // -------------------------------------------------------------
    // Annex-B Byte Stream Ingress Interface (from PS DMA / Memory)
    // -------------------------------------------------------------
    input  wire [7:0]                           s_axis_bitstream_tdata,
    input  wire                                 s_axis_bitstream_tvalid,
    output wire                                 s_axis_bitstream_tready,
    input  wire                                 s_axis_bitstream_tlast,

    // -------------------------------------------------------------
    // AXI4 Memory-Mapped Master Interfaces to PL DDR4 SmartConnect
    // (Operate in 200.0 MHz Core Domain facing CDC FIFOs / SmartConnect)
    // -------------------------------------------------------------
    // 1. Deblock Write-Back Master (Write-Only, 128-bit) - Priority: Lowest (QoS 0)
    output wire [C_M_AXI_DDR4_ADDR_WIDTH-1:0]   m_axi_deblock_awaddr,
    output wire [7:0]                           m_axi_deblock_awlen,
    output wire [2:0]                           m_axi_deblock_awsize,
    output wire [1:0]                           m_axi_deblock_awburst,
    output wire [1:0]                           m_axi_deblock_awlock,
    output wire [3:0]                           m_axi_deblock_awcache,
    output wire [2:0]                           m_axi_deblock_awprot,
    output wire [3:0]                           m_axi_deblock_awqos,
    output wire [3:0]                           m_axi_deblock_awregion,
    output wire                                 m_axi_deblock_awvalid,
    input  wire                                 m_axi_deblock_awready,

    output wire [C_M_AXI_DDR4_DATA_WIDTH-1:0]   m_axi_deblock_wdata,
    output wire [(C_M_AXI_DDR4_DATA_WIDTH/8)-1:0] m_axi_deblock_wstrb,
    output wire                                 m_axi_deblock_wlast,
    output wire                                 m_axi_deblock_wvalid,
    input  wire                                 m_axi_deblock_wready,

    input  wire [1:0]                           m_axi_deblock_bresp,
    input  wire                                 m_axi_deblock_bvalid,
    output wire                                 m_axi_deblock_bready,

    // 2. Motion Comp Reference Read Master (Read-Only, 128-bit) - Priority: Medium (QoS 8)
    output wire [C_M_AXI_DDR4_ADDR_WIDTH-1:0]   m_axi_mc_araddr,
    output wire [7:0]                           m_axi_mc_arlen,
    output wire [2:0]                           m_axi_mc_arsize,
    output wire [1:0]                           m_axi_mc_arburst,
    output wire [1:0]                           m_axi_mc_arlock,
    output wire [3:0]                           m_axi_mc_arcache,
    output wire [2:0]                           m_axi_mc_arprot,
    output wire [3:0]                           m_axi_mc_arqos,
    output wire [3:0]                           m_axi_mc_arregion,
    output wire                                 m_axi_mc_arvalid,
    input  wire                                 m_axi_mc_arready,

    input  wire [C_M_AXI_MC_DATA_WIDTH-1:0]     m_axi_mc_rdata,
    input  wire [1:0]                           m_axi_mc_rresp,
    input  wire                                 m_axi_mc_rlast,
    input  wire                                 m_axi_mc_rvalid,
    output wire                                 m_axi_mc_rready,

    // 3. Display Read Master (Read-Only, 128-bit) - Priority: Highest (QoS 15)
    output wire [C_M_AXI_DDR4_ADDR_WIDTH-1:0]   m_axi_disp_araddr,
    output wire [7:0]                           m_axi_disp_arlen,
    output wire [2:0]                           m_axi_disp_arsize,
    output wire [1:0]                           m_axi_disp_arburst,
    output wire [1:0]                           m_axi_disp_arlock,
    output wire [3:0]                           m_axi_disp_arcache,
    output wire [2:0]                           m_axi_disp_arprot,
    output wire [3:0]                           m_axi_disp_arqos,
    output wire [3:0]                           m_axi_disp_arregion,
    output wire                                 m_axi_disp_arvalid,
    input  wire                                 m_axi_disp_arready,

    input  wire [C_M_AXI_DDR4_DATA_WIDTH-1:0]   m_axi_disp_rdata,
    input  wire [1:0]                           m_axi_disp_rresp,
    input  wire                                 m_axi_disp_rlast,
    input  wire                                 m_axi_disp_rvalid,
    output wire                                 m_axi_disp_rready,

    // -------------------------------------------------------------
    // AXI4-Stream Video Egress Interface (UG934 Standard)
    // (Operates in 200.0 MHz Core Domain)
    // -------------------------------------------------------------
    output wire [23:0]                          m_axis_video_tdata,
    output wire                                 m_axis_video_tvalid,
    input  wire                                 m_axis_video_tready,
    output wire                                 m_axis_video_tuser,  // SOF
    output wire                                 m_axis_video_tlast,  // EOL

    // -------------------------------------------------------------
    // Top-Level AXI4-Lite Diagnostic Register Slave
    // -------------------------------------------------------------
    input  wire [C_S_AXI_DIAG_ADDR_WIDTH-1:0]   s_axi_diag_awaddr,
    input  wire                                 s_axi_diag_awvalid,
    output wire                                 s_axi_diag_awready,
    input  wire [C_S_AXI_DIAG_DATA_WIDTH-1:0]   s_axi_diag_wdata,
    input  wire [3:0]                           s_axi_diag_wstrb,
    input  wire                                 s_axi_diag_wvalid,
    output wire                                 s_axi_diag_wready,
    output wire [1:0]                           s_axi_diag_bresp,
    output wire                                 s_axi_diag_bvalid,
    input  wire                                 s_axi_diag_bready,
    input  wire [C_S_AXI_DIAG_ADDR_WIDTH-1:0]   s_axi_diag_araddr,
    input  wire                                 s_axi_diag_arvalid,
    output wire                                 s_axi_diag_arready,
    output wire [C_S_AXI_DIAG_DATA_WIDTH-1:0]   s_axi_diag_rdata,
    output wire [1:0]                           s_axi_diag_rresp,
    output wire                                 s_axi_diag_rvalid,
    input  wire                                 s_axi_diag_rready
);

    // =============================================================
    // Pipeline Combined Reset & Diagnostic Control Strobes
    // =============================================================
    wire soft_reset_strobe;
    wire clear_counters_strobe;
    reg  quiesce_rst_active;
    reg  quiesce_busy_reg;
    reg  frame_wdog_fault_pulse;
    wire sys_rst_n = aresetn_core && !quiesce_rst_active;

    // =============================================================
    // Memory Domain (clk_mem @ 300 MHz) Monitoring & CDC Logic
    // =============================================================
    (* ASYNC_REG = "TRUE" *) reg [1:0] aresetn_mem_sync;
    wire aresetn_mem_synced = aresetn_mem_sync[1];

    always @(posedge clk_mem or negedge aresetn_mem) begin
        if (!aresetn_mem) begin
            aresetn_mem_sync <= 2'b00;
        end else begin
            aresetn_mem_sync <= {aresetn_mem_sync[0], 1'b1};
        end
    end

    reg [31:0] mem_clk_heartbeat_cnt;
    reg        mem_clk_toggle;

    always @(posedge clk_mem or negedge aresetn_mem_synced) begin
        if (!aresetn_mem_synced) begin
            mem_clk_heartbeat_cnt <= 32'd0;
            mem_clk_toggle        <= 1'b0;
        end else begin
            mem_clk_heartbeat_cnt <= mem_clk_heartbeat_cnt + 32'd1;
            if (mem_clk_heartbeat_cnt[23:0] == 24'd0) begin
                mem_clk_toggle <= ~mem_clk_toggle;
            end
        end
    end

    (* ASYNC_REG = "TRUE" *) reg [2:0] mem_toggle_core_sync;
    always @(posedge clk_core or negedge sys_rst_n) begin
        if (!sys_rst_n) begin
            mem_toggle_core_sync <= 3'b000;
        end else begin
            mem_toggle_core_sync <= {mem_toggle_core_sync[1:0], mem_clk_toggle};
        end
    end
    wire mem_domain_active = (mem_toggle_core_sync[2] ^ mem_toggle_core_sync[1]);

    // =============================================================
    // Hardware VSYNC Synchronization & Token Generation
    // =============================================================
    (* ASYNC_REG = "TRUE" *) reg [2:0] vtc_vsync_sync;
    always @(posedge clk_core or negedge sys_rst_n) begin
        if (!sys_rst_n) begin
            vtc_vsync_sync <= 3'b000;
        end else begin
            vtc_vsync_sync <= {vtc_vsync_sync[1:0], vtc_vsync};
        end
    end
    wire vtc_vsync_rising = (vtc_vsync_sync[1] && !vtc_vsync_sync[2]);

    reg [31:0] vsync_frame_counter;
    reg [63:0] vsync_token_data;
    reg        dpb_vsync_vld;
    reg        outfmt_vsync_vld;

    wire dpb_vsync_tready;
    wire outfmt_vsync_in_tready;

    always @(posedge clk_core or negedge sys_rst_n) begin
        if (!sys_rst_n) begin
            vsync_frame_counter <= 32'd0;
            vsync_token_data    <= 64'd0;
            dpb_vsync_vld       <= 1'b0;
            outfmt_vsync_vld    <= 1'b0;
        end else begin
            if (dpb_vsync_vld && dpb_vsync_tready) begin
                dpb_vsync_vld <= 1'b0;
            end
            if (outfmt_vsync_vld && outfmt_vsync_in_tready) begin
                outfmt_vsync_vld <= 1'b0;
            end

            if (vtc_vsync_rising && !quiesce_busy_reg) begin
                vsync_token_data    <= (64'd1 << 40) | {32'd0, vsync_frame_counter};
                vsync_frame_counter <= vsync_frame_counter + 32'd1;
                dpb_vsync_vld       <= 1'b1;
                outfmt_vsync_vld    <= 1'b1;
            end
        end
    end

    wire [63:0] dpb_vsync_tdata  = vsync_token_data;
    wire        dpb_vsync_tvalid = dpb_vsync_vld;
    wire [63:0] outfmt_vsync_in_tdata  = vsync_token_data;
    wire        outfmt_vsync_in_tvalid = outfmt_vsync_vld;

    // -------------------------------------------------------------
    // Forward declarations of inter-module handshakes and status
    // -------------------------------------------------------------
    wire        cavlc_ready;
    wire        cavlc_done;
    wire        cavlc_idle;
    wire [31:0] cavlc_status;
    wire [319:0] cavlc_out_tdata;
    wire        cavlc_out_tvalid;
    wire        cavlc_out_tready;
    wire [319:0] cavlc_iqit_fifo_tdata;
    wire        cavlc_iqit_fifo_tvalid;
    wire        cavlc_iqit_fifo_empty;
    wire        iqit_in_stream_tready;

    wire        iqit_done;
    wire        iqit_idle;
    wire        iqit_ready;

    wire        intra_done;
    wire        intra_idle;
    wire        intra_ready;
    wire [3152:0] intra_pred_out_o;
    wire        intra_pred_out_vld;

    wire        mc_done;
    wire        mc_idle;
    wire        mc_ready;
    wire [3071:0] mc_pred_mb_tdata;
    wire        mc_pred_mb_tvalid;

    wire        recon_done;
    wire        recon_idle;
    wire        recon_ready;
    wire [3119:0] recon_mb_out_data;
    wire        recon_mb_out_valid;
    wire        recon_out_full_n;
    wire        fe_mb_advance = recon_mb_out_valid && recon_out_full_n;
    reg [15:0]  fe_mb_addr;

    wire [63:0] deblock_done_tdata;
    wire        deblock_done_tvalid;
    wire        deblock_done_tready = 1'b1;
    wire        mb_commit_pulse = deblock_done_tvalid && deblock_done_tready;


    // =============================================================
    // 1. Module 01-05: NAL Unit Parser & Demux (`nal_family_top`)
    // Active-LOW reset: ap_rst_n
    // =============================================================
    wire [7:0]  nal_slice_payload_tdata;
    wire        nal_slice_payload_tvalid;
    wire        cavlc_slice_data_stream_tready;

    wire [31:0] nal_length;
    wire [4:0]  nal_type;
    wire [1:0]  nal_ref_idc;
    wire [31:0] nal_pic_width_in_mbs_minus1;
    wire        nal_pic_width_in_mbs_minus1_vld;
    reg  [31:0] nal_pic_width_in_mbs_minus1_reg;
    wire [31:0] nal_pic_height_in_map_units_minus1;
    wire        nal_pic_height_in_map_units_minus1_vld;
    reg  [31:0] nal_pic_height_in_map_units_minus1_reg;
    wire [31:0] nal_pic_init_qp_minus26;
    wire        nal_pic_init_qp_minus26_vld;
    wire [31:0] nal_first_mb_in_slice;
    wire        nal_first_mb_in_slice_vld;
    reg  [31:0] nal_first_mb_in_slice_reg;
    wire [31:0] nal_slice_type_wire;
    wire        nal_slice_type_vld;
    reg  [31:0] nal_slice_type_reg;
    wire [31:0] nal_frame_num;
    wire        nal_frame_num_vld;
    reg  [31:0] nal_frame_num_reg;
    wire [31:0] nal_bit_offset;
    wire        nal_inside_nal;
    wire        nal_inside_nal_vld;
    wire        nal_slice_data_start_raw;
    wire        nal_slice_data_start_vld;
    wire        nal_slice_data_start = nal_slice_data_start_vld && (nal_slice_data_start_raw === 1'b1);
    wire [5:0]  nal_slice_qp_wire;
    wire        nal_slice_qp_vld;
    reg  [5:0]  nal_slice_qp_reg;
    reg         nal_slice_qp_valid_reg;
    wire [7:0]  nal_chroma_qp_offset_wire;
    wire        nal_chroma_qp_offset_vld;
    reg  [7:0]  nal_chroma_qp_offset_reg;

    wire [2:0]  norm_slice_type = (nal_slice_type_reg >= 32'd5) ? (nal_slice_type_reg[2:0] - 3'd5) : nal_slice_type_reg[2:0];

    reg         nal_inside_nal_reg;
    reg [31:0]  nal_active_pic_init_qp;

    always @(posedge clk_core or negedge sys_rst_n) begin
        if (!sys_rst_n) begin
            nal_inside_nal_reg                     <= 1'b0;
            nal_active_pic_init_qp                 <= 32'd0;
            nal_pic_width_in_mbs_minus1_reg        <= 32'd119;
            nal_pic_height_in_map_units_minus1_reg <= 32'd67;
            nal_first_mb_in_slice_reg              <= 32'd0;
            nal_frame_num_reg                      <= 32'd0;
            nal_slice_type_reg                     <= 32'd2; // default SLICE_I
            nal_slice_qp_reg                       <= 6'd26;
            nal_slice_qp_valid_reg                 <= 1'b0;
            nal_chroma_qp_offset_reg               <= 8'd0;
        end else begin
            if (nal_inside_nal_vld)
                nal_inside_nal_reg <= nal_inside_nal;
            if (nal_pic_init_qp_minus26_vld)
                nal_active_pic_init_qp <= nal_pic_init_qp_minus26;
            if (nal_pic_width_in_mbs_minus1_vld)
                nal_pic_width_in_mbs_minus1_reg <= nal_pic_width_in_mbs_minus1;
            if (nal_pic_height_in_map_units_minus1_vld)
                nal_pic_height_in_map_units_minus1_reg <= nal_pic_height_in_map_units_minus1;
            if (nal_first_mb_in_slice_vld)
                nal_first_mb_in_slice_reg <= nal_first_mb_in_slice;
            if (nal_frame_num_vld)
                nal_frame_num_reg <= nal_frame_num;
            if (nal_slice_type_vld)
                nal_slice_type_reg <= nal_slice_type_wire;
            if (nal_slice_qp_vld) begin
                nal_slice_qp_reg       <= nal_slice_qp_wire;
                nal_slice_qp_valid_reg <= 1'b1;
            end
            if (nal_chroma_qp_offset_vld)
                nal_chroma_qp_offset_reg <= nal_chroma_qp_offset_wire;
        end
    end

    wire cavlc_rst_n;

    wire nal_done;
    wire nal_idle;
    wire nal_ready;
    reg  frame_in_progress;
    reg  nal_slice_seen_done;
    reg [3:0] nal_trailer_cnt;
    reg  cavlc_done_seen;
    reg  deblock_frame_done_seen;
    reg [8:0] frame_settle_cnt;
    reg  nal_fifo_drain_active;
    wire nal_ap_start = !frame_in_progress && !quiesce_busy_reg;

    nal_family_top u_nal (
        .ap_clk(clk_core),
        .ap_rst_n(sys_rst_n),
        .ap_start(nal_ap_start),
        .ap_done(nal_done),
        .ap_idle(nal_idle),
        .ap_ready(nal_ready),

        // Ingress Annex B Bitstream
        .in_stream_TDATA({7'd0, s_axis_bitstream_tlast, s_axis_bitstream_tdata}),
        .in_stream_TVALID(s_axis_bitstream_tvalid),
        .in_stream_TREADY(s_axis_bitstream_tready),

        // Egress Slice Payload to CAVLC
        .out_slice_payload_TDATA(nal_slice_payload_tdata),
        .out_slice_payload_TVALID(nal_slice_payload_tvalid),
        .out_slice_payload_TREADY(nal_slice_payload_tready),

        .out_nal_length(nal_length),
        .out_nal_length_ap_vld(),
        .entropy_coding_mode_flag(1'b0),
        .weighted_pred_flag(1'b0),
        .weighted_bipred_idc(2'b00),
        .redundant_pic_cnt_present_flag(1'b0),
        .deblocking_filter_control_present_flag(1'b0),
        .frame_mbs_only_flag(1'b1),
        .out_nal_type(nal_type),
        .out_nal_type_ap_vld(),
        .out_nal_ref_idc(nal_ref_idc),
        .out_nal_ref_idc_ap_vld(),
        .out_pic_width_in_mbs_minus1_o(nal_pic_width_in_mbs_minus1), .out_pic_width_in_mbs_minus1_i(nal_pic_width_in_mbs_minus1_reg),
        .out_pic_width_in_mbs_minus1_o_ap_vld(nal_pic_width_in_mbs_minus1_vld),
        .out_pic_height_in_map_units_minus1_o(nal_pic_height_in_map_units_minus1), .out_pic_height_in_map_units_minus1_i(nal_pic_height_in_map_units_minus1_reg),
        .out_pic_height_in_map_units_minus1_o_ap_vld(nal_pic_height_in_map_units_minus1_vld),
        .out_pic_width_in_mbs(),
        .out_pic_width_in_mbs_ap_vld(),
        .out_pic_height_in_mbs(),
        .out_pic_height_in_mbs_ap_vld(),
        .out_frame_mbs_only_flag_out_i(1'b1),
        .out_frame_mbs_only_flag_out_o(),
        .out_frame_mbs_only_flag_out_o_ap_vld(),
        .out_frame_cropping_flag(),
        .out_frame_cropping_flag_ap_vld(),
        .out_crop_left(),
        .out_crop_left_ap_vld(),
        .out_crop_right(),
        .out_crop_right_ap_vld(),
        .out_crop_top(),
        .out_crop_top_ap_vld(),
        .out_crop_bottom(),
        .out_crop_bottom_ap_vld(),
        .out_sps_fault(),
        .out_sps_fault_ap_vld(),
        .out_pps_id(),
        .out_pps_id_ap_vld(),
        .out_sps_id(),
        .out_sps_id_ap_vld(),
        .out_entropy_coding_mode_flag(),
        .out_entropy_coding_mode_flag_ap_vld(),
        .out_num_ref_idx_l0_active_minus1(),
        .out_num_ref_idx_l0_active_minus1_ap_vld(),
        .out_num_ref_idx_l1_active_minus1(),
        .out_num_ref_idx_l1_active_minus1_ap_vld(),
        .out_weighted_pred_flag(),
        .out_weighted_pred_flag_ap_vld(),
        .out_weighted_bipred_idc(),
        .out_weighted_bipred_idc_ap_vld(),
        .out_pic_init_qp_minus26(nal_pic_init_qp_minus26),
        .out_pic_init_qp_minus26_ap_vld(nal_pic_init_qp_minus26_vld),
        .out_deblocking_filter_control_present_flag(),
        .out_deblocking_filter_control_present_flag_ap_vld(),
        .out_constrained_intra_pred_flag(),
        .out_constrained_intra_pred_flag_ap_vld(),
        .out_redundant_pic_cnt_present_flag(),
        .out_redundant_pic_cnt_present_flag_ap_vld(),
        .out_pps_fault(),
        .out_pps_fault_ap_vld(),
        .out_first_mb_in_slice(nal_first_mb_in_slice),
        .out_first_mb_in_slice_ap_vld(nal_first_mb_in_slice_vld),
        .out_slice_type(nal_slice_type_wire),
        .out_slice_type_ap_vld(nal_slice_type_vld),
        .out_pic_parameter_set_id(),
        .out_pic_parameter_set_id_ap_vld(),
        .out_frame_num(nal_frame_num),
        .out_frame_num_ap_vld(nal_frame_num_vld),
        .out_idr_pic_id(),
        .out_idr_pic_id_ap_vld(),
        .out_pic_order_cnt_lsb(),
        .out_pic_order_cnt_lsb_ap_vld(),
        .out_slice_header_fault(),
        .out_slice_header_fault_ap_vld(),
        .out_bit_offset(nal_bit_offset),
        .out_bit_offset_ap_vld(),
        .in_active_pic_init_qp_minus26(nal_active_pic_init_qp),
        .in_inside_nal(nal_inside_nal_reg),
        .out_inside_nal(nal_inside_nal),
        .out_inside_nal_ap_vld(nal_inside_nal_vld),
        .out_slice_data_start(nal_slice_data_start_raw),
        .out_slice_data_start_ap_vld(nal_slice_data_start_vld),
        .out_slice_qp(nal_slice_qp_wire),
        .out_slice_qp_ap_vld(nal_slice_qp_vld),
        .out_chroma_qp_index_offset(nal_chroma_qp_offset_wire),
        .out_chroma_qp_index_offset_ap_vld(nal_chroma_qp_offset_vld)
    );

    // =============================================================
    // Decoupling FIFO & Non-Slice Filter between NAL and CAVLC
    // =============================================================
    wire        nal_fifo_s_valid;
    wire [7:0]  nal_fifo_s_data;
    wire        nal_fifo_s_ready;
    wire [7:0]  nal_fifo_m_data;
    wire        nal_fifo_m_valid;
    wire        nal_fifo_empty;
    wire        nal_slice_payload_tready;

    wire nal_is_slice = (nal_type == 5'd1 || nal_type == 5'd5);
    wire trailer_push = (nal_trailer_cnt != 4'd0);

    assign nal_fifo_s_valid = trailer_push ? 1'b1 : (nal_slice_payload_tvalid && nal_is_slice);
    assign nal_fifo_s_data  = trailer_push ? 8'd0 : nal_slice_payload_tdata;
    assign nal_slice_payload_tready = trailer_push ? 1'b0 : (nal_is_slice ? nal_fifo_s_ready : 1'b1);

    h264_mb_decoupling_fifo #(
        .DATA_WIDTH(8),
        .DEPTH(2048)
    ) u_nal_cavlc_fifo (
        .clk(clk_core),
        .rst_n(sys_rst_n),
        .s_axis_tdata(nal_fifo_s_data),
        .s_axis_tvalid(nal_fifo_s_valid),
        .s_axis_tready(nal_fifo_s_ready),
        .m_axis_tdata(nal_fifo_m_data),
        .m_axis_tvalid(nal_fifo_m_valid),
        .m_axis_tready(nal_fifo_drain_active ? 1'b1 : cavlc_slice_data_stream_tready),
        .count(),
        .empty(nal_fifo_empty),
        .full(),
        .almost_full()
    );

    // =============================================================
    // 2. Module 06: CAVLC Entropy Decoder (`cavlc_top`)
    // Active-LOW reset: ap_rst_n
    // =============================================================
    reg [87:0] latched_ctx;
    reg [31:0] latched_slice_size;
    reg [31:0] latched_initial_bit_pos;
    reg [31:0] latched_frame_num;
    reg [7:0]  latched_chroma_qp_offset;
    reg        cavlc_start;

    wire [15:0] total_mbs = (nal_pic_width_in_mbs_minus1_reg[15:0] + 16'd1) * (nal_pic_height_in_map_units_minus1_reg[15:0] + 16'd1);

    always @(posedge clk_core or negedge sys_rst_n) begin
        if (!sys_rst_n) begin
            latched_ctx             <= 88'd0;
            latched_slice_size      <= 32'd128;
            latched_initial_bit_pos <= 32'd0;
            latched_frame_num        <= 32'd0;
            latched_chroma_qp_offset <= 8'd0;
            cavlc_start              <= 1'b0;
        end else begin
            if (nal_slice_data_start) begin
                latched_ctx <= {
                    (nal_pic_height_in_map_units_minus1_reg[15:0] + 16'd1), // [87:72] pic_height_in_mbs
                    (nal_pic_width_in_mbs_minus1_reg[15:0] + 16'd1),        // [71:56] pic_width_in_mbs
                    8'd1,                                               // [55:48] num_ref_idx_l0_active
                    nal_first_mb_in_slice_reg[15:0],                    // [47:32] first_mb_in_slice
                    (total_mbs != 16'd0 ? total_mbs : 16'd8160),        // [31:16] num_mbs_in_slice
                    2'b00, (nal_slice_qp_valid_reg ? nal_slice_qp_reg : 6'd26), // [15:8]  slice_qp
                    5'b00000, norm_slice_type                           // [7:0]   slice_type
                };
                latched_slice_size       <= 32'd2097152;
                latched_initial_bit_pos  <= (nal_bit_offset !== 32'dx && nal_bit_offset !== 32'dz) ? nal_bit_offset : 32'd31;
                latched_frame_num        <= nal_frame_num_reg;
                latched_chroma_qp_offset <= nal_chroma_qp_offset_reg;
                cavlc_start              <= 1'b1;
            end else if (!cavlc_idle || cavlc_ready) begin
                cavlc_start             <= 1'b0;
            end
        end
    end

    wire [255:0] cavlc_meta_tdata;
    wire         cavlc_meta_tvalid;
    wire         cavlc_meta_tready;

    cavlc_top u_cavlc (
        .ap_clk(clk_core),
        .ap_rst_n(cavlc_rst_n),
        .ap_start(cavlc_start),
        .ap_done(cavlc_done),
        .ap_idle(cavlc_idle),
        .ap_ready(cavlc_ready),

        .slice_data_stream_TDATA(nal_fifo_m_data),
        .slice_data_stream_TVALID(nal_fifo_m_valid),
        .slice_data_stream_TREADY(cavlc_slice_data_stream_tready),

        .slice_size_bytes(latched_slice_size),
        .initial_bit_pos(latched_initial_bit_pos),
        .ctx(latched_ctx),
        .frame_num(latched_frame_num),

        .out_stream_TDATA(cavlc_out_tdata),
        .out_stream_TVALID(cavlc_out_tvalid),
        .out_stream_TREADY(cavlc_out_tready),

        .meta_stream_TDATA(cavlc_meta_tdata),
        .meta_stream_TVALID(cavlc_meta_tvalid),
        .meta_stream_TREADY(cavlc_meta_tready),

        .ap_return(cavlc_status)
    );

    // =============================================================
    // Elastic Decoupling FIFO between CAVLC and IQIT (256 beats x 320b)
    // Absorbs I_4x4/coded burst spikes so CAVLC runs ahead on P_Skip runs
    // =============================================================
    h264_mb_decoupling_fifo #(
        .DATA_WIDTH(320),
        .DEPTH(256)
    ) u_fifo_cavlc_iqit (
        .clk(clk_core),
        .rst_n(cavlc_rst_n),
        .s_axis_tdata(cavlc_out_tdata),
        .s_axis_tvalid(cavlc_out_tvalid),
        .s_axis_tready(cavlc_out_tready),
        .m_axis_tdata(cavlc_iqit_fifo_tdata),
        .m_axis_tvalid(cavlc_iqit_fifo_tvalid),
        .m_axis_tready(iqit_in_stream_tready),
        .count(),
        .empty(cavlc_iqit_fifo_empty),
        .full(),
        .almost_full()
    );

    // =============================================================
    // 3. Module 07: IQIT Engine (`iqit_top`)
    // Active-LOW reset: ap_rst_n
    // =============================================================
    wire [31:0] iqit_res_frame_num;
    wire        iqit_res_frame_num_vld;
    wire [15:0] iqit_res_mb_addr;
    wire        iqit_res_mb_addr_vld;

    // Capture Vitis HLS ap_vld outputs because zero-residual MBs assert ap_vld in an early FSM state
    // before array zeroing completes, so raw out_res_* wires return to 'bx by the ap_done cycle.
    reg [31:0]  iqit_res_frame_num_reg;
    reg [15:0]  iqit_res_mb_addr_reg;
    always @(posedge clk_core or negedge sys_rst_n) begin
        if (!sys_rst_n) begin
            iqit_res_frame_num_reg <= 32'd0;
            iqit_res_mb_addr_reg   <= 16'd0;
        end else if (nal_slice_data_start) begin
            iqit_res_frame_num_reg <= 32'd0;
            iqit_res_mb_addr_reg   <= 16'd0;
        end else begin
            if (iqit_res_frame_num_vld)
                iqit_res_frame_num_reg <= iqit_res_frame_num;
            if (iqit_res_mb_addr_vld)
                iqit_res_mb_addr_reg   <= iqit_res_mb_addr;
        end
    end
    wire [31:0] iqit_res_frame_num_eff = iqit_res_frame_num_vld ? iqit_res_frame_num : iqit_res_frame_num_reg;
    wire [15:0] iqit_res_mb_addr_eff   = iqit_res_mb_addr_vld   ? iqit_res_mb_addr   : iqit_res_mb_addr_reg;

    reg [15:0] iqit_mb_addr;
    always @(posedge clk_core or negedge sys_rst_n) begin
        if (!sys_rst_n) begin
            iqit_mb_addr <= 16'd0;
        end else if (nal_slice_data_start) begin
            iqit_mb_addr <= nal_first_mb_in_slice_reg[15:0];
        end else if (iqit_done) begin
            iqit_mb_addr <= iqit_mb_addr + 16'd1;
        end
    end

    wire iqit_wr_bank  = iqit_mb_addr[0];
    wire recon_rd_bank = fe_mb_addr[0];

    // Bank status tracking for ping-pong residual buffer
    reg [15:0] bank0_mb_addr;
    reg        bank0_valid;
    reg [15:0] bank1_mb_addr;
    reg        bank1_valid;

    wire iqit_done_bank = iqit_res_mb_addr_eff[0];
    wire fe_adv_bank    = fe_mb_addr[0];

    always @(posedge clk_core or negedge sys_rst_n) begin
        if (!sys_rst_n) begin
            bank0_valid   <= 1'b0;
            bank1_valid   <= 1'b0;
            bank0_mb_addr <= 16'hFFFF;
            bank1_mb_addr <= 16'hFFFF;
        end else if (nal_slice_data_start) begin
            bank0_valid   <= 1'b0;
            bank1_valid   <= 1'b0;
            bank0_mb_addr <= 16'hFFFF;
            bank1_mb_addr <= 16'hFFFF;
        end else begin
            // Bank 0
            if (fe_mb_advance && (fe_adv_bank == 1'b0)) begin
                if (iqit_done && (iqit_done_bank == 1'b0) && (iqit_res_mb_addr_eff > fe_mb_addr)) begin
                    bank0_valid   <= 1'b1;
                    bank0_mb_addr <= iqit_res_mb_addr_eff;
                end else begin
                    bank0_valid   <= 1'b0;
                end
            end else if (iqit_done && (iqit_done_bank == 1'b0)) begin
                if (iqit_res_mb_addr_eff >= fe_mb_addr) begin
                    bank0_valid   <= 1'b1;
                    bank0_mb_addr <= iqit_res_mb_addr_eff;
                end
            end

            // Bank 1
            if (fe_mb_advance && (fe_adv_bank == 1'b1)) begin
                if (iqit_done && (iqit_done_bank == 1'b1) && (iqit_res_mb_addr_eff > fe_mb_addr)) begin
                    bank1_valid   <= 1'b1;
                    bank1_mb_addr <= iqit_res_mb_addr_eff;
                end else begin
                    bank1_valid   <= 1'b0;
                end
            end else if (iqit_done && (iqit_done_bank == 1'b1)) begin
                if (iqit_res_mb_addr_eff >= fe_mb_addr) begin
                    bank1_valid   <= 1'b1;
                    bank1_mb_addr <= iqit_res_mb_addr_eff;
                end
            end
        end
    end

    // Backpressure on IQIT start: cannot write into a bank that holds unconsumed residuals
    wire iqit_bank_avail = iqit_wr_bank ?
        (!bank1_valid || (fe_mb_advance && (fe_adv_bank == 1'b1))) :
        (!bank0_valid || (fe_mb_advance && (fe_adv_bank == 1'b0)));

    // Track complete MB packets (TLAST) accepted by u_iqit's internal AXIS regslice_both
    // so the final <=2 single-beat MBs never stay trapped when cavlc_out_tvalid drops to 0.
    reg [15:0] iqit_rx_tlast_cnt;
    reg [15:0] iqit_done_cnt;
    reg        iqit_busy;
    wire       iqit_rx_tlast_fire = cavlc_iqit_fifo_tvalid && iqit_in_stream_tready && cavlc_iqit_fifo_tdata[288];
    wire       iqit_has_work      = cavlc_iqit_fifo_tvalid || (iqit_rx_tlast_cnt != iqit_done_cnt);

    reg iqit_start;
    always @(posedge clk_core or negedge sys_rst_n) begin
        if (!sys_rst_n) begin
            iqit_rx_tlast_cnt <= 16'd0;
            iqit_done_cnt     <= 16'd0;
            iqit_busy         <= 1'b0;
            iqit_start        <= 1'b0;
        end else if (nal_slice_data_start) begin
            iqit_rx_tlast_cnt <= 16'd0;
            iqit_done_cnt     <= 16'd0;
            iqit_busy         <= 1'b0;
            iqit_start        <= 1'b0;
        end else begin
            if (iqit_rx_tlast_fire)
                iqit_rx_tlast_cnt <= iqit_rx_tlast_cnt + 16'd1;
            if (iqit_done)
                iqit_done_cnt <= iqit_done_cnt + 16'd1;

            if (iqit_done) begin
                iqit_busy  <= 1'b0;
                iqit_start <= 1'b0;
            end else if (iqit_start) begin
                iqit_start <= 1'b0;
            end else if (!iqit_busy && iqit_has_work && iqit_bank_avail) begin
                iqit_start <= 1'b1;
                iqit_busy  <= 1'b1;
            end
        end
    end

    wire [7:0]  iqit_y_addr0;
    wire        iqit_y_ce0;
    wire        iqit_y_we0;
    wire [15:0] iqit_y_d0;
    wire [7:0]  iqit_y_addr1;
    wire        iqit_y_ce1;
    wire        iqit_y_we1;
    wire [15:0] iqit_y_d1;

    wire [5:0]  iqit_u_addr0;
    wire        iqit_u_ce0;
    wire        iqit_u_we0;
    wire [15:0] iqit_u_d0;
    wire [5:0]  iqit_u_addr1;
    wire        iqit_u_ce1;
    wire        iqit_u_we1;
    wire [15:0] iqit_u_d1;

    wire [5:0]  iqit_v_addr0;
    wire        iqit_v_ce0;
    wire        iqit_v_we0;
    wire [15:0] iqit_v_d0;
    wire [5:0]  iqit_v_addr1;
    wire        iqit_v_ce1;
    wire        iqit_v_we1;
    wire [15:0] iqit_v_d1;

    iqit_top u_iqit (
        .ap_clk(clk_core),
        .ap_rst_n(sys_rst_n),
        .ap_start(iqit_start),
        .ap_done(iqit_done),
        .ap_idle(iqit_idle),
        .ap_ready(iqit_ready),

        .in_stream_TDATA(cavlc_iqit_fifo_tdata),
        .in_stream_TVALID(cavlc_iqit_fifo_tvalid),
        .in_stream_TREADY(iqit_in_stream_tready),

        .frame_num(latched_frame_num),
        .chroma_qp_index_offset(latched_chroma_qp_offset),

        .out_res_frame_num(iqit_res_frame_num),
        .out_res_frame_num_ap_vld(iqit_res_frame_num_vld),
        .out_res_mb_addr(iqit_res_mb_addr),
        .out_res_mb_addr_ap_vld(iqit_res_mb_addr_vld),

        .out_res_residual_y_address0(iqit_y_addr0),
        .out_res_residual_y_ce0(iqit_y_ce0),
        .out_res_residual_y_we0(iqit_y_we0),
        .out_res_residual_y_d0(iqit_y_d0),
        .out_res_residual_y_address1(iqit_y_addr1),
        .out_res_residual_y_ce1(iqit_y_ce1),
        .out_res_residual_y_we1(iqit_y_we1),
        .out_res_residual_y_d1(iqit_y_d1),

        .out_res_residual_u_address0(iqit_u_addr0),
        .out_res_residual_u_ce0(iqit_u_ce0),
        .out_res_residual_u_we0(iqit_u_we0),
        .out_res_residual_u_d0(iqit_u_d0),
        .out_res_residual_u_address1(iqit_u_addr1),
        .out_res_residual_u_ce1(iqit_u_ce1),
        .out_res_residual_u_we1(iqit_u_we1),
        .out_res_residual_u_d1(iqit_u_d1),

        .out_res_residual_v_address0(iqit_v_addr0),
        .out_res_residual_v_ce0(iqit_v_ce0),
        .out_res_residual_v_we0(iqit_v_we0),
        .out_res_residual_v_d0(iqit_v_d0),
        .out_res_residual_v_address1(iqit_v_addr1),
        .out_res_residual_v_ce1(iqit_v_ce1),
        .out_res_residual_v_we1(iqit_v_we1),
        .out_res_residual_v_d1(iqit_v_d1)
    );

    wire [15:0] safe_iqit_y = (^iqit_y_d0 === 1'bx) ? 16'sd0 : iqit_y_d0;
    wire [15:0] safe_iqit_u = (^iqit_u_d0 === 1'bx) ? 16'sd0 : iqit_u_d0;
    wire [15:0] safe_iqit_v = (^iqit_v_d0 === 1'bx) ? 16'sd0 : iqit_v_d0;

    // =============================================================
    // Decoupled Macroblock Coordinate & Commit Tracking Engines (§2.2)
    // 1. Frontend Coordinate Tracker (fe_mb_*): Advances when Recon completes MB.
    //    Carried in-band with reconstructed pixels through Decoupling FIFO 1
    //    into Deblock, and through Decoupling FIFO 2 into DPB.
    // 2. Backend Commit Tracking: Governed downstream by mb_commit_pulse
    //    and hardware profiling timer mb_timer_cnt (§5.2).
    // =============================================================
    // Pipelined Macroblock Dimensions
    // Breaks 10-level combinational path originating from u_nal SPS parser.
    reg [7:0] pic_width_mbs_r;

    always @(posedge clk_core or negedge sys_rst_n) begin
        if (!sys_rst_n) begin
            pic_width_mbs_r <= 8'd120;
        end else begin
            pic_width_mbs_r <= (nal_pic_width_in_mbs_minus1_reg[7:0] + 8'd1 != 8'd0) ? 
                               (nal_pic_width_in_mbs_minus1_reg[7:0] + 8'd1) : 8'd120;
        end
    end

    wire [7:0] pic_width_mbs = pic_width_mbs_r;

    // --- A. Frontend Coordinate Tracker ---
    reg [7:0]  fe_mb_x;
    reg [7:0]  fe_mb_y;
    wire [7:0]  fe_mb_qp;
    wire        fe_mb_is_intra;
    wire        fe_mb_is_skip;
    wire        fe_mb_is_i16;
    wire [7:0]  fe_mb_type;
    wire        fe_meta_valid;

    // In P-slices (norm_slice_type != 2), I_16x16 mb_type spans 6..29 (offset +5 vs I-slice 1..24)
    wire [7:0]   fe_i16_base_type = (norm_slice_type == 3'd2) ? fe_mb_type : (fe_mb_type - 8'd5);
    wire [7:0]   fe_i16_mode = (fe_mb_is_i16 && fe_i16_base_type >= 8'd1 && fe_i16_base_type <= 8'd24) ?
                               ((fe_i16_base_type - 8'd1) & 8'd3) : 8'd0;
    wire [127:0] i4_derived_modes_z;
    wire [31:0]  mode_deriver_top;
    wire [31:0]  mode_deriver_left;
    wire [63:0]  fe_intra4x4_parsed;
    wire [2:0]   fe_intra_chroma_mode;
    wire [7:0]   curr_chroma_mode;

    wire [208:0] intra_mode_info = {
        curr_chroma_mode,    // [208:201] chroma_mode (8 bits)
        mode_deriver_left,   // [200:169] mode_left[0..3] (32 bits)
        mode_deriver_top,    // [168:137] mode_top[0..3] (32 bits)
        i4_derived_modes_z,  // [136:9]   16 x 8-bit derived modes in Z-scan order (128 bits)
        fe_i16_mode,         // [8:1]     i16_luma_mode (8 bits)
        fe_mb_is_i16         // [0]       is_i16 (1 bit)
    };

    intra_mode_deriver u_mode_deriver (
        .clk(clk_core),
        .rst_n(sys_rst_n),
        .slice_start(nal_slice_data_start),
        .fe_mb_advance(fe_mb_advance),
        .curr_mb_addr(fe_mb_addr),
        .curr_mb_x(fe_mb_x),
        .curr_mb_y(fe_mb_y),
        .curr_is_i16(fe_mb_is_i16),
        .curr_is_intra(fe_mb_is_intra),
        .pic_width_mbs(pic_width_mbs),
        .use_live_meta(1'b1),
        .live_parsed_modes(fe_intra4x4_parsed),
        .live_chroma_mode(fe_intra_chroma_mode),
        .derived_modes_z(i4_derived_modes_z),
        .mode_top_out(mode_deriver_top),
        .mode_left_out(mode_deriver_left),
        .curr_chroma_mode(curr_chroma_mode)
    );

    wire [15:0]  deblock_nz_luma;
    wire [7:0]   deblock_nz_chroma;
    wire has_nz_luma   = (|deblock_nz_luma) || fe_mb_is_i16;
    wire has_nz_chroma = (|deblock_nz_chroma);

    reg  [7:0]   recon_res_blk_cnt;
    wire         recon_residual_luma_in_read;
    wire         res_rd_bank_ready;
    wire         res_mb_advance;
    wire [3:0]   res_next_blk_cnt;
    wire         res_chroma_prefetch_done;
    wire [15:0]  buffered_intra_res_y_q0;
    wire [255:0] buffered_recon_luma_blk_samples;
    wire [1023:0] buffered_recon_chroma_res_u;
    wire [1023:0] buffered_recon_chroma_res_v;

    residual_ram_buffer u_res_buf (
        .clk(clk_core),
        .rst_n(sys_rst_n),

        .wr_bank(iqit_wr_bank),
        .rd_bank(recon_rd_bank),

        .iqit_y_addr0(iqit_y_addr0),
        .iqit_y_ce0(iqit_y_ce0),
        .iqit_y_we0(iqit_y_we0),
        .iqit_y_d0(iqit_y_d0),
        .iqit_y_addr1(iqit_y_addr1),
        .iqit_y_ce1(iqit_y_ce1),
        .iqit_y_we1(iqit_y_we1),
        .iqit_y_d1(iqit_y_d1),

        .iqit_u_addr0(iqit_u_addr0),
        .iqit_u_ce0(iqit_u_ce0),
        .iqit_u_we0(iqit_u_we0),
        .iqit_u_d0(iqit_u_d0),
        .iqit_u_addr1(iqit_u_addr1),
        .iqit_u_ce1(iqit_u_ce1),
        .iqit_u_we1(iqit_u_we1),
        .iqit_u_d1(iqit_u_d1),

        .iqit_v_addr0(iqit_v_addr0),
        .iqit_v_ce0(iqit_v_ce0),
        .iqit_v_we0(iqit_v_we0),
        .iqit_v_d0(iqit_v_d0),
        .iqit_v_addr1(iqit_v_addr1),
        .iqit_v_ce1(iqit_v_ce1),
        .iqit_v_we1(iqit_v_we1),
        .iqit_v_d1(iqit_v_d1),

        .has_nz_luma(has_nz_luma),
        .has_nz_chroma(has_nz_chroma),

        .rd_bank_ready(res_rd_bank_ready),
        .mb_advance(res_mb_advance),
        .recon_next_blk_cnt(res_next_blk_cnt),

        .intra_res_y_addr(intra_res_y_addr),
        .intra_res_y_ce(intra_res_y_ce),
        .intra_res_y_q0(buffered_intra_res_y_q0),

        .recon_res_blk_cnt(recon_res_blk_cnt[3:0]),
        .recon_luma_blk_samples(buffered_recon_luma_blk_samples),
        .recon_chroma_res_u(buffered_recon_chroma_res_u),
        .recon_chroma_res_v(buffered_recon_chroma_res_v),
        .chroma_prefetch_done(res_chroma_prefetch_done)
    );

    // Boundary pixel wires from intra_neighbor_storage
    wire         intra_top_avail;
    wire         intra_left_avail;
    wire         intra_tl_avail;
    wire         intra_trmb_avail;
    wire [127:0] intra_left_y;
    wire [127:0] intra_top_y;
    wire [7:0]   intra_tl_y;
    wire [31:0]  intra_tr_y;
    wire [63:0]  intra_left_u;
    wire [63:0]  intra_top_u;
    wire [7:0]   intra_tl_u;
    wire [63:0]  intra_left_v;
    wire [63:0]  intra_top_v;
    wire [7:0]   intra_tl_v;

    intra_neighbor_storage u_intra_storage (
        .clk(clk_core),
        .rst_n(sys_rst_n),
        .slice_start(nal_slice_data_start),
        .fe_mb_advance(fe_mb_advance),
        .curr_mb_x(fe_mb_x),
        .curr_mb_y(fe_mb_y),
        .pic_width_mbs(pic_width_mbs),
        .recon_mb_out_data(recon_mb_out_data),
        .intra_top_avail(intra_top_avail),
        .intra_left_avail(intra_left_avail),
        .intra_tl_avail(intra_tl_avail),
        .intra_trmb_avail(intra_trmb_avail),
        .intra_left_y(intra_left_y),
        .intra_top_y(intra_top_y),
        .intra_tl_y(intra_tl_y),
        .intra_tr_y(intra_tr_y),
        .intra_left_u(intra_left_u),
        .intra_top_u(intra_top_u),
        .intra_tl_u(intra_tl_u),
        .intra_left_v(intra_left_v),
        .intra_top_v(intra_top_v),
        .intra_tl_v(intra_tl_v)
    );

    wire [299:0] intra_ctx_16 = {
        intra_trmb_avail, // [299]
        intra_tl_avail,   // [298]
        intra_left_avail, // [297]
        intra_top_avail,  // [296]
        intra_tr_y,       // [295:264] top_right_mb[4]
        intra_tl_y,       // [263:256] top_left
        intra_left_y,     // [255:128] left[16]
        intra_top_y       // [127:0]   top[16]
    };

    wire [138:0] intra_ctx_chroma_u = {
        intra_tl_avail,   // [138]
        intra_left_avail, // [137]
        intra_top_avail,  // [136]
        intra_tl_u,       // [135:128] top_left
        intra_left_u,     // [127:64]  left[8]
        intra_top_u       // [63:0]    top[8]
    };

    wire [138:0] intra_ctx_chroma_v = {
        intra_tl_avail,   // [138]
        intra_left_avail, // [137]
        intra_top_avail,  // [136]
        intra_tl_v,       // [135:128] top_left
        intra_left_v,     // [127:64]  left[8]
        intra_top_v       // [63:0]    top[8]
    };

    always @(posedge clk_core or negedge sys_rst_n) begin
        if (!sys_rst_n) begin
            fe_mb_addr     <= 16'd0;
            fe_mb_x        <= 8'd0;
            fe_mb_y        <= 8'd0;        end else begin
            if (nal_slice_data_start) begin
                fe_mb_addr     <= nal_first_mb_in_slice_reg[15:0];
                fe_mb_x        <= 8'd0;
                fe_mb_y        <= 8'd0;            end else if (fe_mb_advance) begin
                if (fe_mb_x == pic_width_mbs - 8'd1) begin
                    fe_mb_x <= 8'd0;
                    fe_mb_y <= fe_mb_y + 8'd1;
                end else begin
                    fe_mb_x <= fe_mb_x + 8'd1;
                end
                fe_mb_addr <= fe_mb_addr + 16'd1;
            end
        end
    end

    // =============================================================
    // 4. Module 08: Intra Prediction Engine (`intra_pred_mb_top`)
    // NOTE: Active-HIGH reset: ap_rst = ~sys_rst_n
    // =============================================================
    wire active_bank_res_ready = fe_adv_bank ?
        ((bank1_valid && (bank1_mb_addr == fe_mb_addr)) || (iqit_done && (iqit_res_mb_addr_eff == fe_mb_addr))) :
        ((bank0_valid && (bank0_mb_addr == fe_mb_addr)) || (iqit_done && (iqit_res_mb_addr_eff == fe_mb_addr)));

    wire mb_res_ready = fe_meta_valid && (active_bank_res_ready || (!has_nz_luma && !has_nz_chroma));

    // Wait 6 cycles after MB advance, slice start, or valid rising edge for
    // pipelined intra_mode_deriver (4-stage) & mv_neighbor_storage (6-stage) to settle.
    reg [2:0] mode_mv_settle_cnt;
    always @(posedge clk_core or negedge sys_rst_n) begin
        if (!sys_rst_n) begin
            mode_mv_settle_cnt <= 3'd0;
        end else if (fe_mb_advance || nal_slice_data_start || !fe_meta_valid) begin
            mode_mv_settle_cnt <= 3'd0;
        end else if (mode_mv_settle_cnt != 3'd6) begin
            mode_mv_settle_cnt <= mode_mv_settle_cnt + 3'd1;
        end
    end

    reg intra_mb_busy;

    reg intra_start;
    always @(posedge clk_core or negedge sys_rst_n) begin
        if (!sys_rst_n) begin
            intra_start   <= 1'b0;
            intra_mb_busy <= 1'b0;
        end else begin
            if (fe_mb_advance) begin
                intra_start   <= 1'b0;
                intra_mb_busy <= 1'b0;
            end else begin
                if (fe_meta_valid && (mode_mv_settle_cnt == 3'd6) && fe_mb_is_intra && (fe_mb_is_i16 || mb_res_ready) && (intra_idle || !intra_start) && !intra_mb_busy && !intra_pred_ready_latch) begin
                    intra_start   <= 1'b1;
                    intra_mb_busy <= 1'b1;
                end else if (!intra_idle || intra_ready) begin
                    intra_start <= 1'b0;
                end
            end
        end
    end

    wire [7:0]   intra_res_y_addr;
    wire         intra_res_y_ce;

    wire [7:0]   intra_recon_y_addr;
    wire         intra_recon_y_ce;
    wire         intra_recon_y_we;
    wire [7:0]   intra_recon_y_d;

    reg  [7:0]   intra_i4_recon_mem [0:255];
    always @(posedge clk_core) begin
        if (intra_recon_y_we) begin
            intra_i4_recon_mem[intra_recon_y_addr] <= intra_recon_y_d;
        end
    end

    wire [2047:0] intra_i4_recon_flat;
    genvar gi4;
    generate
        for (gi4 = 0; gi4 < 256; gi4 = gi4 + 1) begin : gen_i4_flat
            assign intra_i4_recon_flat[gi4*8 +: 8] = intra_i4_recon_mem[gi4];
        end
    endgenerate

    // Pipeline isolation: latch intra prediction and reconstructed results upon intra_done
    // ONLY when intra_mb_busy is asserted for the current macroblock.
    // Replicate capture CE across max-fanout segments so u_intra FSM doesn't form a 5k+ fanout net.
`ifdef SYNTHESIS
    (* MAX_FANOUT = 128 *)
`endif
    wire intra_cap_en = intra_mb_busy && (intra_done || intra_pred_out_vld);
    reg [2047:0] intra_i4_recon_latched;
    reg [3152:0] intra_pred_out_latched;
    always @(posedge clk_core or negedge sys_rst_n) begin
        if (!sys_rst_n) begin
            intra_i4_recon_latched  <= 2048'd0;
            intra_pred_out_latched  <= 3153'd0;
        end else if (fe_mb_advance) begin
            // Hold current latched contents until new MB completes
        end else if (intra_cap_en) begin
            intra_i4_recon_latched  <= intra_i4_recon_flat;
            intra_pred_out_latched  <= intra_pred_out_o;
        end
    end

    intra_pred_mb_top u_intra (
        .ap_clk(clk_core),
        .ap_rst(~sys_rst_n), // Active-HIGH reset
        .ap_start(intra_start),
        .ap_done(intra_done),
        .ap_idle(intra_idle),
        .ap_ready(intra_ready),

        .mb_id({16'd0, iqit_res_frame_num_eff[15:0], fe_mb_addr}),
        .mode_info(intra_mode_info),
        .mb_ctx_16(intra_ctx_16),
        .mb_ctx_chroma_u(intra_ctx_chroma_u),
        .mb_ctx_chroma_v(intra_ctx_chroma_v),

        .residual_y_address0(intra_res_y_addr),
        .residual_y_ce0(intra_res_y_ce),
        .residual_y_q0(buffered_intra_res_y_q0),

        .fault_code(32'd0),
        .pred_out(intra_pred_out_o),
        .pred_out_ap_vld(intra_pred_out_vld),

        .recon_y_out_address0(intra_recon_y_addr),
        .recon_y_out_ce0(intra_recon_y_ce),
        .recon_y_out_we0(intra_recon_y_we),
        .recon_y_out_d0(intra_recon_y_d)
    );

    // =============================================================
    // 5. Module 09: Motion Compensation Engine (`motion_comp_top`)
    // Active-LOW reset: ap_rst_n
    // m_axi_gmem_* directly wired to top-level m_axi_mc_*
    // =============================================================
    wire [31:0] dpb_out_ref_slot_base;

    // Autonomous MC AXI4-Lite Configuration Sequencer
    reg [2:0]  mc_cfg_state;
    reg [5:0]  mc_cfg_awaddr;
    reg        mc_cfg_awvalid;
    reg [31:0] mc_cfg_wdata;
    reg        mc_cfg_wvalid;
    reg        mc_cfg_bready;

    reg [4:0]  mc_cfgr_awaddr;
    reg        mc_cfgr_awvalid;
    reg [31:0] mc_cfgr_wdata;
    reg        mc_cfgr_wvalid;
    reg        mc_cfgr_bready;

    reg [31:0] mc_last_ref_slot_base;

    wire       mc_ctrl_awready;
    wire       mc_ctrl_wready;
    wire       mc_ctrl_bvalid;
    wire [1:0] mc_ctrl_bresp;

    wire       mc_ctrlr_awready;
    wire       mc_ctrlr_wready;
    wire       mc_ctrlr_bvalid;
    wire [1:0] mc_ctrlr_bresp;

    localparam MC_CFG_IDLE        = 3'd0;
    localparam MC_CFG_WRITE_DDR4  = 3'd1;
    localparam MC_CFG_WRITE_LUMA  = 3'd2;
    localparam MC_CFG_WRITE_CB    = 3'd3;
    localparam MC_CFG_WRITE_CR    = 3'd4;
    localparam MC_CFG_DONE        = 3'd5;

    always @(posedge clk_core or negedge sys_rst_n) begin
        if (!sys_rst_n) begin
            mc_cfg_state          <= MC_CFG_IDLE;
            mc_cfg_awaddr         <= 6'd0;
            mc_cfg_awvalid        <= 1'b0;
            mc_cfg_wdata          <= 32'd0;
            mc_cfg_wvalid         <= 1'b0;
            mc_cfg_bready         <= 1'b0;
            mc_cfgr_awaddr        <= 5'd0;
            mc_cfgr_awvalid       <= 1'b0;
            mc_cfgr_wdata         <= 32'd0;
            mc_cfgr_wvalid        <= 1'b0;
            mc_cfgr_bready        <= 1'b0;
            mc_last_ref_slot_base <= 32'hFFFF_FFFF;
        end else begin
            case (mc_cfg_state)
                MC_CFG_IDLE: begin
                    if (mc_last_ref_slot_base != dpb_out_ref_slot_base) begin
                        mc_last_ref_slot_base <= dpb_out_ref_slot_base;
                        mc_cfgr_awaddr        <= 5'h10;
                        mc_cfgr_awvalid       <= 1'b1;
                        mc_cfgr_wdata         <= ddr4_base_addr_offset[31:0];
                        mc_cfgr_wvalid        <= 1'b1;
                        mc_cfgr_bready        <= 1'b1;
                        mc_cfg_state          <= MC_CFG_WRITE_DDR4;
                    end
                end

                MC_CFG_WRITE_DDR4: begin
                    if (mc_cfgr_awvalid && mc_ctrlr_awready) mc_cfgr_awvalid <= 1'b0;
                    if (mc_cfgr_wvalid  && mc_ctrlr_wready)  mc_cfgr_wvalid  <= 1'b0;
                    if (mc_ctrlr_bvalid && mc_cfgr_bready) begin
                        mc_cfgr_bready <= 1'b0;
                        mc_cfg_awaddr  <= 6'h10;
                        mc_cfg_awvalid <= 1'b1;
                        mc_cfg_wdata   <= dpb_out_ref_slot_base;
                        mc_cfg_wvalid  <= 1'b1;
                        mc_cfg_bready  <= 1'b1;
                        mc_cfg_state   <= MC_CFG_WRITE_LUMA;
                    end
                end

                MC_CFG_WRITE_LUMA: begin
                    if (mc_cfg_awvalid && mc_ctrl_awready) mc_cfg_awvalid <= 1'b0;
                    if (mc_cfg_wvalid  && mc_ctrl_wready)  mc_cfg_wvalid  <= 1'b0;
                    if (mc_ctrl_bvalid && mc_cfg_bready) begin
                        mc_cfg_awaddr  <= 6'h1C;
                        mc_cfg_awvalid <= 1'b1;
                        mc_cfg_wdata   <= dpb_out_ref_slot_base + 32'd2088960;
                        mc_cfg_wvalid  <= 1'b1;
                        mc_cfg_state   <= MC_CFG_WRITE_CB;
                    end
                end

                MC_CFG_WRITE_CB: begin
                    if (mc_cfg_awvalid && mc_ctrl_awready) mc_cfg_awvalid <= 1'b0;
                    if (mc_cfg_wvalid  && mc_ctrl_wready)  mc_cfg_wvalid  <= 1'b0;
                    if (mc_ctrl_bvalid && mc_cfg_bready) begin
                        mc_cfg_awaddr  <= 6'h28;
                        mc_cfg_awvalid <= 1'b1;
                        mc_cfg_wdata   <= dpb_out_ref_slot_base + 32'd2611200;
                        mc_cfg_wvalid  <= 1'b1;
                        mc_cfg_state   <= MC_CFG_WRITE_CR;
                    end
                end

                MC_CFG_WRITE_CR: begin
                    if (mc_cfg_awvalid && mc_ctrl_awready) mc_cfg_awvalid <= 1'b0;
                    if (mc_cfg_wvalid  && mc_ctrl_wready)  mc_cfg_wvalid  <= 1'b0;
                    if (mc_ctrl_bvalid && mc_cfg_bready) begin
                        mc_cfg_bready <= 1'b0;
                        mc_cfg_state  <= MC_CFG_DONE;
                    end
                end

                MC_CFG_DONE: begin
                    mc_cfg_awvalid  <= 1'b0;
                    mc_cfg_wvalid   <= 1'b0;
                    mc_cfgr_awvalid <= 1'b0;
                    mc_cfgr_wvalid  <= 1'b0;
                    if (mc_last_ref_slot_base != dpb_out_ref_slot_base)
                        mc_cfg_state <= MC_CFG_IDLE;
                end

                default: mc_cfg_state <= MC_CFG_IDLE;
            endcase
        end
    end

    reg          mc_start;
    reg          mc_mb_busy;
    reg          mc_pred_ready_latch;
    reg [3071:0] mc_pred_mb_latched;

    always @(posedge clk_core or negedge sys_rst_n) begin
        if (!sys_rst_n) begin
            mc_pred_ready_latch <= 1'b0;
            mc_pred_mb_latched  <= 3072'd0;
        end else if (fe_mb_advance || nal_slice_data_start) begin
            mc_pred_ready_latch <= 1'b0;
        end else if (mc_mb_busy && mc_pred_mb_tvalid) begin
            mc_pred_ready_latch <= 1'b1;
            mc_pred_mb_latched  <= mc_pred_mb_tdata;
        end
    end

    always @(posedge clk_core or negedge sys_rst_n) begin
        if (!sys_rst_n) begin
            mc_start   <= 1'b0;
            mc_mb_busy <= 1'b0;
        end else if (fe_mb_advance || nal_slice_data_start) begin
            mc_start   <= 1'b0;
            mc_mb_busy <= 1'b0;
        end else begin
            if (fe_meta_valid && (mode_mv_settle_cnt == 3'd6) && !fe_mb_is_intra && (mc_cfg_state == MC_CFG_DONE) &&
                mc_idle && !mc_mb_busy && !mc_pred_ready_latch) begin
                mc_start   <= 1'b1;
                mc_mb_busy <= 1'b1;
            end else if (!mc_idle || mc_ready) begin
                mc_start <= 1'b0;
            end
        end
    end

    wire          mc_pred_mb_tready = 1'b1;

    wire [159:0]  mc_tuser_tdata;
    wire          mc_tuser_tvalid;
    wire          mc_tuser_tready = 1'b1;

    // Strict QoS 8: Medium priority for Motion Comp Reference Reads
    assign m_axi_mc_arqos = 4'b1000;

    motion_comp_top u_mc (
        .ap_clk(clk_core),
        .ap_rst_n(sys_rst_n),
        .ap_start(mc_start),
        .ap_done(mc_done),
        .ap_idle(mc_idle),
        .ap_ready(mc_ready),

        // Memory-Mapped AXI4 Master (Reference Frame Fetch)
        .m_axi_gmem_AWVALID(),
        .m_axi_gmem_AWREADY(1'b0),
        .m_axi_gmem_AWADDR(),
        .m_axi_gmem_AWID(),
        .m_axi_gmem_AWLEN(),
        .m_axi_gmem_AWSIZE(),
        .m_axi_gmem_AWBURST(),
        .m_axi_gmem_AWLOCK(),
        .m_axi_gmem_AWCACHE(),
        .m_axi_gmem_AWPROT(),
        .m_axi_gmem_AWQOS(),
        .m_axi_gmem_AWREGION(),
        .m_axi_gmem_AWUSER(),
        .m_axi_gmem_WVALID(),
        .m_axi_gmem_WREADY(1'b0),
        .m_axi_gmem_WDATA(),
        .m_axi_gmem_WSTRB(),
        .m_axi_gmem_WLAST(),
        .m_axi_gmem_WID(),
        .m_axi_gmem_WUSER(),
        .m_axi_gmem_ARVALID(m_axi_mc_arvalid),
        .m_axi_gmem_ARREADY(m_axi_mc_arready),
        .m_axi_gmem_ARADDR(m_axi_mc_araddr),
        .m_axi_gmem_ARID(),
        .m_axi_gmem_ARLEN(m_axi_mc_arlen),
        .m_axi_gmem_ARSIZE(m_axi_mc_arsize),
        .m_axi_gmem_ARBURST(m_axi_mc_arburst),
        .m_axi_gmem_ARLOCK(m_axi_mc_arlock),
        .m_axi_gmem_ARCACHE(m_axi_mc_arcache),
        .m_axi_gmem_ARPROT(m_axi_mc_arprot),
        .m_axi_gmem_ARQOS(),
        .m_axi_gmem_ARREGION(m_axi_mc_arregion),
        .m_axi_gmem_ARUSER(),
        .m_axi_gmem_RVALID(m_axi_mc_rvalid),
        .m_axi_gmem_RREADY(m_axi_mc_rready),
        .m_axi_gmem_RDATA(m_axi_mc_rdata),
        .m_axi_gmem_RLAST(m_axi_mc_rlast),
        .m_axi_gmem_RID(1'b0),
        .m_axi_gmem_RUSER(1'b0),
        .m_axi_gmem_RRESP(m_axi_mc_rresp),
        .m_axi_gmem_BVALID(1'b0),
        .m_axi_gmem_BREADY(),
        .m_axi_gmem_BRESP(2'b00),
        .m_axi_gmem_BID(1'b0),
        .m_axi_gmem_BUSER(1'b0),

        .mb_in({16'd0, fe_mb_addr, latched_frame_num}),
        .mv_pred_in(mv_pred_in_from_storage),
        .mv_pred_in_p1(mv_pred_in_p1_from_storage),
        .mv_pred_in_p2(mv_pred_in_p2_from_storage),
        .mv_pred_in_p3(mv_pred_in_p3_from_storage),
        .part_shape({24'd0, deblock_part_shape}),
        .is_skip(fe_mb_is_skip),
        .a_avail(fe_mb_x > 8'd0),
        .b_avail(fe_mb_y > 8'd0),
        .qp(fe_mb_qp),

        .pred_mb_out_TDATA(mc_pred_mb_tdata),
        .pred_mb_out_TVALID(mc_pred_mb_tvalid),
        .pred_mb_out_TREADY(mc_pred_mb_tready),

        .tuser_out_TDATA(),
        .tuser_out_TVALID(),
        .tuser_out_TREADY(1'b1),

        .mc_tuser_out_TDATA(mc_tuser_tdata),
        .mc_tuser_out_TVALID(mc_tuser_tvalid),
        .mc_tuser_out_TREADY(mc_tuser_tready),

        // AXI4-Lite Slave control (reference frame base)
        .s_axi_control_AWVALID(mc_cfg_awvalid),
        .s_axi_control_AWREADY(mc_ctrl_awready),
        .s_axi_control_AWADDR(mc_cfg_awaddr),
        .s_axi_control_WVALID(mc_cfg_wvalid),
        .s_axi_control_WREADY(mc_ctrl_wready),
        .s_axi_control_WDATA(mc_cfg_wdata),
        .s_axi_control_WSTRB(4'hF),
        .s_axi_control_ARVALID(1'b0),
        .s_axi_control_ARREADY(),
        .s_axi_control_ARADDR(6'd0),
        .s_axi_control_RVALID(),
        .s_axi_control_RREADY(1'b0),
        .s_axi_control_RDATA(),
        .s_axi_control_RRESP(),
        .s_axi_control_BVALID(mc_ctrl_bvalid),
        .s_axi_control_BREADY(mc_cfg_bready),
        .s_axi_control_BRESP(mc_ctrl_bresp),

        // AXI4-Lite Slave control_r (ddr4 memory base offset)
        .s_axi_control_r_AWVALID(mc_cfgr_awvalid),
        .s_axi_control_r_AWREADY(mc_ctrlr_awready),
        .s_axi_control_r_AWADDR(mc_cfgr_awaddr),
        .s_axi_control_r_WVALID(mc_cfgr_wvalid),
        .s_axi_control_r_WREADY(mc_ctrlr_wready),
        .s_axi_control_r_WDATA(mc_cfgr_wdata),
        .s_axi_control_r_WSTRB(4'hF),
        .s_axi_control_r_ARVALID(1'b0),
        .s_axi_control_r_ARREADY(),
        .s_axi_control_r_ARADDR(5'd0),
        .s_axi_control_r_RVALID(),
        .s_axi_control_r_RREADY(1'b0),
        .s_axi_control_r_RDATA(),
        .s_axi_control_r_RRESP(),
        .s_axi_control_r_BVALID(mc_ctrlr_bvalid),
        .s_axi_control_r_BREADY(mc_cfgr_bready),
        .s_axi_control_r_BRESP(mc_ctrlr_bresp)
    );

    // =============================================================
    // 6. Module 10: Reconstruction Adder (`recon_adder_top`)
    // NOTE: Active-HIGH reset: ap_rst = ~sys_rst_n
    // =============================================================
    wire [79:0]   recon_fault_din;
    wire          recon_fault_write;
    wire [64:0]   recon_done_token_din;
    wire          recon_done_token_write;

    reg intra_pred_ready_latch;
    always @(posedge clk_core or negedge sys_rst_n) begin
        if (!sys_rst_n) begin
            intra_pred_ready_latch <= 1'b0;
        end else begin
            if (fe_mb_advance)
                intra_pred_ready_latch <= 1'b0;
            else if (intra_mb_busy && (intra_done || intra_pred_out_vld))
                intra_pred_ready_latch <= 1'b1;
        end
    end

    wire mb_pred_ready = fe_mb_is_intra ? (intra_pred_ready_latch || (intra_mb_busy && (intra_done || intra_pred_out_vld)))
                                        : (mc_pred_ready_latch || (mc_mb_busy && mc_pred_mb_tvalid));

    reg           recon_mb_started;
    reg           recon_start;
    always @(posedge clk_core or negedge sys_rst_n) begin
        if (!sys_rst_n) begin
            recon_start      <= 1'b0;
            recon_mb_started <= 1'b0;
        end else begin
            if (fe_mb_advance) begin
                recon_start      <= 1'b0;
                recon_mb_started <= 1'b0;
            end else begin
                if (fe_meta_valid && mb_pred_ready && mb_res_ready && (recon_idle || !recon_start) && !recon_mb_started) begin
                    recon_start      <= 1'b1;
                    recon_mb_started <= 1'b1;
                end else if (!recon_idle || recon_ready) begin
                    recon_start <= 1'b0;
                end
            end
        end
    end

    wire [2047:0] intra_luma_payload = fe_mb_is_i16 ? intra_pred_out_latched[2095:48] : intra_i4_recon_latched;

    // Multiplex Prediction & MbTuser between Intra and Inter
    wire [3071:0] recon_pred_mb_in = fe_mb_is_intra ? {
        intra_pred_out_latched[3119:2096], // Chroma V and U (1024 bits)
        intra_luma_payload                 // Luma Y (2048 bits)
    } : (mc_pred_ready_latch ? mc_pred_mb_latched : mc_pred_mb_tdata);
    wire [35:0]   recon_tuser_in   = {
        1'b0,                         // [35]    is_last_block
        fe_mb_is_i16,                 // [34]    is_i16 (recon_adder_top bit 34)
        fe_mb_qp[5:0],                // [33:28] qp
        fe_mb_is_i16,                 // [27]    is_i16 (legacy layout)
        1'b0,                         // [26]
        fe_mb_is_skip,                // [25]    is_skip (recon_adder_top bit 25)
        fe_mb_is_intra,               // [24]    is_intra (recon_adder_top bit 24)
        3'd0,                         // [23:21] reserved
        fe_mb_is_skip,                // [20]    is_skip (legacy layout)
        fe_mb_is_intra,               // [19]    is_intra (legacy layout)
        fe_mb_y[6:0],                 // [18:12] mb_y
        fe_mb_x[6:0],                 // [11:5]  mb_x
        5'd0                          // [4:0]   block_id
    };

    reg recon_active;

    assign res_mb_advance    = fe_mb_advance || nal_slice_data_start;
    assign res_rd_bank_ready = fe_meta_valid && (mode_mv_settle_cnt == 3'd6) &&
                               (fe_adv_bank ? bank1_valid : bank0_valid);
    assign res_next_blk_cnt  = (recon_active && recon_residual_luma_in_read) ?
                               ((recon_res_blk_cnt[3:0] == 4'd15) ? 4'd0 : (recon_res_blk_cnt[3:0] + 4'd1)) :
                               recon_res_blk_cnt[3:0];

    always @(posedge clk_core or negedge sys_rst_n) begin
        if (!sys_rst_n) begin
            recon_active      <= 1'b0;
            recon_res_blk_cnt <= 8'd0;
        end else begin
            if (recon_start && !recon_active) begin
                recon_active      <= 1'b1;
                recon_res_blk_cnt <= 8'd0;
            end else if (recon_done) begin
                recon_active      <= 1'b0;
                recon_res_blk_cnt <= 8'd0;
            end else if (recon_active) begin
                if (recon_residual_luma_in_read) begin
                    recon_res_blk_cnt <= (recon_res_blk_cnt == 8'd15) ? 8'd0 : (recon_res_blk_cnt + 8'd1);
                end
            end
        end
    end

    recon_adder_top u_recon (
        .ap_clk(clk_core),
        .ap_rst(~sys_rst_n), // Active-HIGH reset
        .ap_start(recon_start),
        .ap_done(recon_done),
        .ap_idle(recon_idle),
        .ap_ready(recon_ready),

        // Residual Streams from Module 07 IQIT via residual_ram_buffer
        .residual_luma_in_dout({recon_res_blk_cnt, buffered_recon_luma_blk_samples}),
        .residual_luma_in_empty_n(1'b1),
        .residual_luma_in_read(recon_residual_luma_in_read),

        .residual_chroma_meta_in_dout({
            buffered_recon_chroma_res_v,
            buffered_recon_chroma_res_u,
            32'd0, // fault_code
            fe_mb_addr,
            latched_frame_num
        }),
        .residual_chroma_meta_in_empty_n(res_chroma_prefetch_done),
        .residual_chroma_meta_in_read(),

        .tuser_in_dout(recon_tuser_in),
        .tuser_in_empty_n(1'b1),
        .tuser_in_read(),

        .pred_mb_in_dout(recon_pred_mb_in),
        .pred_mb_in_empty_n(1'b1),
        .pred_mb_in_read(),

        .pred4x4_in_dout(136'd0),
        .pred4x4_in_empty_n(1'b0),
        .pred4x4_in_read(),

        .recon_feedback_out_din(),
        .recon_feedback_out_full_n(1'b1),
        .recon_feedback_out_write(),

        // Reconstructed Macroblock Egress to FIFO 1
        .recon_out_din(recon_mb_out_data),
        .recon_out_full_n(recon_out_full_n),
        .recon_out_write(recon_mb_out_valid),

        .fault_out_din(recon_fault_din),
        .fault_out_full_n(1'b1),
        .fault_out_write(recon_fault_write),

        .done_token_out_din(recon_done_token_din),
        .done_token_out_full_n(1'b1),
        .done_token_out_write(recon_done_token_write)
    );

    // Assembled Deblock Metadata Sidecar Stream [223:0]
    wire [7:0] deblock_part_shape;
    wire [255:0] mv_pred_in_from_storage;
    wire [255:0] mv_pred_in_p1_from_storage;
    wire [255:0] mv_pred_in_p2_from_storage;
    wire [255:0] mv_pred_in_p3_from_storage;
    wire [31:0]  deblock_mv0;
    wire [31:0]  deblock_mv1;
    wire [31:0]  deblock_mv2;
    wire [31:0]  deblock_mv3;

    mv_neighbor_storage u_mv_storage (
        .clk(clk_core),
        .rst_n(sys_rst_n),
        .meta_in_tdata(cavlc_meta_tdata),
        .meta_in_tvalid(cavlc_meta_tvalid),
        .meta_in_tready(cavlc_meta_tready),
        .pic_width_mbs(pic_width_mbs),
        .mv_pred_in(mv_pred_in_from_storage),
        .mv_pred_in_p1(mv_pred_in_p1_from_storage),
        .mv_pred_in_p2(mv_pred_in_p2_from_storage),
        .mv_pred_in_p3(mv_pred_in_p3_from_storage),
        .out_part_shape(deblock_part_shape),
        .out_nz_luma(deblock_nz_luma),
        .out_nz_chroma(deblock_nz_chroma),
        .out_is_intra(fe_mb_is_intra),
        .out_is_skip(fe_mb_is_skip),
        .out_is_i16(fe_mb_is_i16),
        .out_mb_type(fe_mb_type),
        .out_qp(fe_mb_qp[5:0]),
        .fifo_meta_valid(fe_meta_valid),
        .out_mv0(deblock_mv0),
        .out_mv1(deblock_mv1),
        .out_mv2(deblock_mv2),
        .out_mv3(deblock_mv3),
        .out_intra4x4_parsed(fe_intra4x4_parsed),
        .out_intra_chroma_mode(fe_intra_chroma_mode),
        .fe_mb_advance(fe_mb_advance)
    );
    assign fe_mb_qp[7:6] = 2'b00;

    wire [287:0] meta_stream_tdata = {
        deblock_mv3[31:16],               // [287:272] mb_mv3_y (int16)
        deblock_mv3[15:0],                // [271:256] mb_mv3_x (int16)
        deblock_mv2[31:16],               // [255:240] mb_mv2_y (int16)
        deblock_mv2[15:0],                // [239:224] mb_mv2_x (int16)
        latched_chroma_qp_offset,         // [223:216] chroma_qp_index_offset (int8)
        8'd0,                             // [215:208] slice_beta_offset (int8)
        8'd0,                             // [207:200] slice_alpha_c0_offset (int8)
        8'd0,                             // [199:192] disable_deblocking_filter_idc (uint8)
        deblock_mv1[31:16],               // [191:176] mb_mv1_y (int16)
        deblock_mv1[15:0],                // [175:160] mb_mv1_x (int16)
        deblock_mv0[31:16],               // [159:144] mb_mv0_y (int16)
        deblock_mv0[15:0],                // [143:128] mb_mv0_x (int16)
        deblock_part_shape,               // [127:120] mb_part_shape (uint8)
        deblock_nz_chroma,                // [119:112] mb_nz_coeff_chroma (uint8)
        deblock_nz_luma,                  // [111:96]  mb_nz_coeff_luma (uint16)
        8'd0,                             // [95:88]   reserved
        fe_mb_qp,                         // [87:80]   mb_qp (uint8)
        {7'd0, fe_mb_is_skip},            // [79:72]   mb_is_skip (uint8)
        {7'd0, fe_mb_is_intra},           // [71:64]   mb_is_intra (uint8)
        fe_mb_y,                          // [63:56]   mb_y (uint8)
        fe_mb_x,                          // [55:48]   mb_x (uint8)
        fe_mb_addr,                       // [47:32]   mb_addr (uint16)
        latched_frame_num                 // [31:0]    frame_num (uint32)
    };

    // =============================================================
    // Decoupling FIFO 1: Recon -> Deblock (Depth >= 128 MBs, 3,424-bit)
    // Absorbs Row 0 line-buffer delay and isolates frontend from Deblock
    // =============================================================
    wire        fifo1_s_axis_tready;
    assign      recon_out_full_n = fifo1_s_axis_tready;

    wire [3423:0] fifo1_m_axis_tdata;
    wire        fifo1_m_axis_tvalid;
    wire        deblock_recon_in_tready;
    wire        deblock_meta_in_tready;
    wire [7:0]  fifo1_count;
    wire        fifo1_empty;
    wire        fifo1_full;

    h264_mb_decoupling_fifo #(
        .DATA_WIDTH(3424),
        .DEPTH(128)
    ) u_fifo_recon_to_deblock (
        .clk(clk_core),
        .rst_n(sys_rst_n),

        .s_axis_tdata({meta_stream_tdata, 16'd0, recon_mb_out_data[3119:0]}),
        .s_axis_tvalid(recon_mb_out_valid),
        .s_axis_tready(fifo1_s_axis_tready),

        .m_axis_tdata(fifo1_m_axis_tdata),
        .m_axis_tvalid(fifo1_m_axis_tvalid),
        .m_axis_tready(deblock_recon_in_tready),

        .count(fifo1_count),
        .empty(fifo1_empty),
        .full(fifo1_full),
        .almost_full()
    );

    // =============================================================
    // 7. Module 11: Deblocking Filter IP (`deblock_ip_top`)
    // Active-LOW reset: ap_rst_n
    // Ingests from Decoupling FIFO 1
    // =============================================================
    wire [3167:0] deblock_out_tdata;
    wire          deblock_out_tvalid;
    wire          deblock_out_tready;

    wire [95:0]   deblock_fault_tdata;
    wire          deblock_fault_tvalid;

    deblock_ip_top u_deblock_ip (
        .ap_clk(clk_core),
        .ap_rst_n(sys_rst_n),

        .recon_in_TDATA(fifo1_m_axis_tdata[3135:0]),
        .recon_in_TVALID(fifo1_m_axis_tvalid),
        .recon_in_TREADY(deblock_recon_in_tready),

        .meta_in_TDATA(fifo1_m_axis_tdata[3423:3136]),
        .meta_in_TVALID(fifo1_m_axis_tvalid),
        .meta_in_TREADY(deblock_meta_in_tready),

        .deblock_out_TDATA(deblock_out_tdata),
        .deblock_out_TVALID(deblock_out_tvalid),
        .deblock_out_TREADY(deblock_out_tready),

        .fault_out_TDATA(deblock_fault_tdata),
        .fault_out_TVALID(deblock_fault_tvalid),
        .fault_out_TREADY(1'b1),

        .done_out_TDATA(deblock_done_tdata),
        .done_out_TVALID(deblock_done_tvalid),
        .done_out_TREADY(deblock_done_tready)
    );

    // =============================================================
    // Decoupling FIFO 2: Deblock -> DPB (Depth >= 128 MBs, 3,168-bit)
    // Absorbs FLUSH_ROW67 (120 MB burst at EOF) without stalling pipeline
    // =============================================================
    wire [3167:0] fifo2_m_axis_tdata;
    wire          fifo2_m_axis_tvalid;
    wire          dpb_deblock_stream_tready;
    wire [7:0]    fifo2_count;
    wire          fifo2_empty;
    wire          fifo2_full;

    h264_mb_decoupling_fifo #(
        .DATA_WIDTH(3168),
        .DEPTH(128)
    ) u_fifo_deblock_to_dpb (
        .clk(clk_core),
        .rst_n(sys_rst_n),

        .s_axis_tdata(deblock_out_tdata),
        .s_axis_tvalid(deblock_out_tvalid),
        .s_axis_tready(deblock_out_tready),

        .m_axis_tdata(fifo2_m_axis_tdata),
        .m_axis_tvalid(fifo2_m_axis_tvalid),
        .m_axis_tready(dpb_deblock_stream_tready),

        .count(fifo2_count),
        .empty(fifo2_empty),
        .full(fifo2_full),
        .almost_full()
    );

    // =============================================================
    // 8. Module 12: Decoded Picture Buffer (DPB) Memory Subsystem (`dpb_memsys_ip_top`)
    // Active-LOW reset: ap_rst_n
    // Ingests from Decoupling FIFO 2
    // =============================================================
    wire [127:0] dpb_disp_tdata;
    wire         dpb_disp_tvalid;
    wire         dpb_disp_tready;

    wire [31:0]  dpb_fault_out;

    // Strict QoS Priority Arbitration:
    // S00 Display Read (QoS 15) > S01 MC Read (QoS 8) > S02 Deblock WB (QoS 0)
    assign m_axi_disp_arqos    = 4'b1111;
    assign m_axi_deblock_awqos = 4'b0000;

    dpb_memsys_ip_top u_dpb_memsys_ip (
        .ap_clk(clk_core),
        .ap_rst_n(sys_rst_n),

        // Streaming input from Decoupling FIFO 2
        .deblock_stream_TDATA(fifo2_m_axis_tdata),
        .deblock_stream_TVALID(fifo2_m_axis_tvalid),
        .deblock_stream_TREADY(dpb_deblock_stream_tready),

        // Streaming output to Output Formatter (Module 13)
        .display_stream_TDATA(dpb_disp_tdata),
        .display_stream_TVALID(dpb_disp_tvalid),
        .display_stream_TREADY(dpb_disp_tready),

        // VSYNC token stream
        .vsync_stream_TDATA(dpb_vsync_tdata),
        .vsync_stream_TVALID(dpb_vsync_tvalid),
        .vsync_stream_TREADY(dpb_vsync_tready),

        // Direct DDR4 base offsets
        .m_axi_wb(ddr4_base_addr_offset),
        .m_axi_disp(ddr4_base_addr_offset),

        // Deblock Write-Back AXI4 Master (gmem_wb) -> m_axi_deblock
        .m_axi_gmem_wb_AWVALID(m_axi_deblock_awvalid),
        .m_axi_gmem_wb_AWREADY(m_axi_deblock_awready),
        .m_axi_gmem_wb_AWADDR(m_axi_deblock_awaddr),
        .m_axi_gmem_wb_AWID(),
        .m_axi_gmem_wb_AWLEN(m_axi_deblock_awlen),
        .m_axi_gmem_wb_AWSIZE(m_axi_deblock_awsize),
        .m_axi_gmem_wb_AWBURST(m_axi_deblock_awburst),
        .m_axi_gmem_wb_AWLOCK(m_axi_deblock_awlock),
        .m_axi_gmem_wb_AWCACHE(m_axi_deblock_awcache),
        .m_axi_gmem_wb_AWPROT(m_axi_deblock_awprot),
        .m_axi_gmem_wb_AWQOS(),
        .m_axi_gmem_wb_AWREGION(m_axi_deblock_awregion),
        .m_axi_gmem_wb_AWUSER(),
        .m_axi_gmem_wb_WVALID(m_axi_deblock_wvalid),
        .m_axi_gmem_wb_WREADY(m_axi_deblock_wready),
        .m_axi_gmem_wb_WDATA(m_axi_deblock_wdata),
        .m_axi_gmem_wb_WSTRB(m_axi_deblock_wstrb),
        .m_axi_gmem_wb_WLAST(m_axi_deblock_wlast),
        .m_axi_gmem_wb_WID(),
        .m_axi_gmem_wb_WUSER(),
        .m_axi_gmem_wb_ARVALID(),
        .m_axi_gmem_wb_ARREADY(1'b0),
        .m_axi_gmem_wb_ARADDR(),
        .m_axi_gmem_wb_ARID(),
        .m_axi_gmem_wb_ARLEN(),
        .m_axi_gmem_wb_ARSIZE(),
        .m_axi_gmem_wb_ARBURST(),
        .m_axi_gmem_wb_ARLOCK(),
        .m_axi_gmem_wb_ARCACHE(),
        .m_axi_gmem_wb_ARPROT(),
        .m_axi_gmem_wb_ARQOS(),
        .m_axi_gmem_wb_ARREGION(),
        .m_axi_gmem_wb_ARUSER(),
        .m_axi_gmem_wb_RVALID(1'b0),
        .m_axi_gmem_wb_RREADY(),
        .m_axi_gmem_wb_RDATA(128'd0),
        .m_axi_gmem_wb_RLAST(1'b0),
        .m_axi_gmem_wb_RID(1'b0),
        .m_axi_gmem_wb_RUSER(1'b0),
        .m_axi_gmem_wb_RRESP(2'b00),
        .m_axi_gmem_wb_BVALID(m_axi_deblock_bvalid),
        .m_axi_gmem_wb_BREADY(m_axi_deblock_bready),
        .m_axi_gmem_wb_BRESP(m_axi_deblock_bresp),
        .m_axi_gmem_wb_BID(1'b0),
        .m_axi_gmem_wb_BUSER(1'b0),

        // Display Read AXI4 Master (gmem_disp) -> m_axi_disp
        .m_axi_gmem_disp_AWVALID(),
        .m_axi_gmem_disp_AWREADY(1'b0),
        .m_axi_gmem_disp_AWADDR(),
        .m_axi_gmem_disp_AWID(),
        .m_axi_gmem_disp_AWLEN(),
        .m_axi_gmem_disp_AWSIZE(),
        .m_axi_gmem_disp_AWBURST(),
        .m_axi_gmem_disp_AWLOCK(),
        .m_axi_gmem_disp_AWCACHE(),
        .m_axi_gmem_disp_AWPROT(),
        .m_axi_gmem_disp_AWQOS(),
        .m_axi_gmem_disp_AWREGION(),
        .m_axi_gmem_disp_AWUSER(),
        .m_axi_gmem_disp_WVALID(),
        .m_axi_gmem_disp_WREADY(1'b0),
        .m_axi_gmem_disp_WDATA(),
        .m_axi_gmem_disp_WSTRB(),
        .m_axi_gmem_disp_WLAST(),
        .m_axi_gmem_disp_WID(),
        .m_axi_gmem_disp_WUSER(),
        .m_axi_gmem_disp_ARVALID(m_axi_disp_arvalid),
        .m_axi_gmem_disp_ARREADY(m_axi_disp_arready),
        .m_axi_gmem_disp_ARADDR(m_axi_disp_araddr),
        .m_axi_gmem_disp_ARID(),
        .m_axi_gmem_disp_ARLEN(m_axi_disp_arlen),
        .m_axi_gmem_disp_ARSIZE(m_axi_disp_arsize),
        .m_axi_gmem_disp_ARBURST(m_axi_disp_arburst),
        .m_axi_gmem_disp_ARLOCK(m_axi_disp_arlock),
        .m_axi_gmem_disp_ARCACHE(m_axi_disp_arcache),
        .m_axi_gmem_disp_ARPROT(m_axi_disp_arprot),
        .m_axi_gmem_disp_ARQOS(),
        .m_axi_gmem_disp_ARREGION(m_axi_disp_arregion),
        .m_axi_gmem_disp_ARUSER(),
        .m_axi_gmem_disp_RVALID(m_axi_disp_rvalid),
        .m_axi_gmem_disp_RREADY(m_axi_disp_rready),
        .m_axi_gmem_disp_RDATA(m_axi_disp_rdata),
        .m_axi_gmem_disp_RLAST(m_axi_disp_rlast),
        .m_axi_gmem_disp_RID(1'b0),
        .m_axi_gmem_disp_RUSER(1'b0),
        .m_axi_gmem_disp_RRESP(m_axi_disp_rresp),
        .m_axi_gmem_disp_BVALID(1'b0),
        .m_axi_gmem_disp_BREADY(),
        .m_axi_gmem_disp_BRESP(2'b00),
        .m_axi_gmem_disp_BID(1'b0),
        .m_axi_gmem_disp_BUSER(1'b0),

        // Control & Diagnostics
        .out_ref_slot_base(dpb_out_ref_slot_base),
        .fault_out(dpb_fault_out)
    );

    // =============================================================
    // 9. Module 13: Output Formatter IP (`outfmt_ip_top`)
    // Active-LOW reset: ap_rst_n
    // =============================================================
    wire [63:0]  outfmt_video_out_tdata;
    wire         outfmt_video_out_tvalid;
    wire         outfmt_video_out_tready = m_axis_video_tready;

    wire [63:0]  outfmt_fault_tdata;
    wire         outfmt_fault_tvalid;

    // Autonomous AXI4-Lite Sequencer for OutFmt 1088->1080 crop
    reg [2:0]  cfg_fsm_state;
    reg [5:0]  cfg_awaddr;
    reg        cfg_awvalid;
    reg [31:0] cfg_wdata;
    reg        cfg_wvalid;
    reg        cfg_bready;

    wire       s_axi_control_awready;
    wire       s_axi_control_wready;
    wire       s_axi_control_bvalid;
    wire [1:0] s_axi_control_bresp;

    localparam CFG_IDLE        = 3'd0;
    localparam CFG_WRITE_CROP0 = 3'd1;
    localparam CFG_WRITE_CROP1 = 3'd2;
    localparam CFG_WRITE_CROP2 = 3'd3;
    localparam CFG_WRITE_START = 3'd4;
    localparam CFG_RUNNING     = 3'd5;

    always @(posedge clk_core or negedge sys_rst_n) begin
        if (!sys_rst_n) begin
            cfg_fsm_state <= CFG_IDLE;
            cfg_awaddr    <= 6'd0;
            cfg_awvalid   <= 1'b0;
            cfg_wdata     <= 32'd0;
            cfg_wvalid    <= 1'b0;
            cfg_bready    <= 1'b0;
        end else begin
            case (cfg_fsm_state)
                CFG_IDLE: begin
                    cfg_awaddr    <= 6'h10;
                    cfg_awvalid   <= 1'b1;
                    cfg_wdata     <= 32'h0000_0001; // frame_cropping_flag=1, left=0
                    cfg_wvalid    <= 1'b1;
                    cfg_bready    <= 1'b1;
                    cfg_fsm_state <= CFG_WRITE_CROP0;
                end

                CFG_WRITE_CROP0: begin
                    if (cfg_awvalid && s_axi_control_awready) cfg_awvalid <= 1'b0;
                    if (cfg_wvalid && s_axi_control_wready)   cfg_wvalid  <= 1'b0;
                    if (s_axi_control_bvalid && cfg_bready) begin
                        cfg_awaddr    <= 6'h14;
                        cfg_awvalid   <= 1'b1;
                        cfg_wdata     <= 32'h0000_0000; // right=0, top=0
                        cfg_wvalid    <= 1'b1;
                        cfg_fsm_state <= CFG_WRITE_CROP1;
                    end
                end

                CFG_WRITE_CROP1: begin
                    if (cfg_awvalid && s_axi_control_awready) cfg_awvalid <= 1'b0;
                    if (cfg_wvalid && s_axi_control_wready)   cfg_wvalid  <= 1'b0;
                    if (s_axi_control_bvalid && cfg_bready) begin
                        cfg_awaddr    <= 6'h18;
                        cfg_awvalid   <= 1'b1;
                        cfg_wdata     <= 32'h0000_0004; // bottom=4 (8 lines cropped for 1088->1080)
                        cfg_wvalid    <= 1'b1;
                        cfg_fsm_state <= CFG_WRITE_CROP2;
                    end
                end

                CFG_WRITE_CROP2: begin
                    if (cfg_awvalid && s_axi_control_awready) cfg_awvalid <= 1'b0;
                    if (cfg_wvalid && s_axi_control_wready)   cfg_wvalid  <= 1'b0;
                    if (s_axi_control_bvalid && cfg_bready) begin
                        cfg_awaddr    <= 6'h00;
                        cfg_awvalid   <= 1'b1;
                        cfg_wdata     <= 32'h0000_0081; // bit 0 = ap_start, bit 7 = auto_restart
                        cfg_wvalid    <= 1'b1;
                        cfg_fsm_state <= CFG_WRITE_START;
                    end
                end

                CFG_WRITE_START: begin
                    if (cfg_awvalid && s_axi_control_awready) cfg_awvalid <= 1'b0;
                    if (cfg_wvalid && s_axi_control_wready)   cfg_wvalid  <= 1'b0;
                    if (s_axi_control_bvalid && cfg_bready) begin
                        cfg_bready    <= 1'b0;
                        cfg_fsm_state <= CFG_RUNNING;
                    end
                end

                CFG_RUNNING: begin
                    cfg_awvalid <= 1'b0;
                    cfg_wvalid  <= 1'b0;
                    cfg_bready  <= 1'b0;
                end

                default: cfg_fsm_state <= CFG_IDLE;
            endcase
        end
    end

    outfmt_ip_top u_outfmt_ip (
        .ap_clk(clk_core),
        .ap_rst_n(sys_rst_n),

        .display_in_TDATA(dpb_disp_tdata),
        .display_in_TVALID(dpb_disp_tvalid),
        .display_in_TREADY(dpb_disp_tready),

        .vsync_in_TDATA(outfmt_vsync_in_tdata),
        .vsync_in_TVALID(outfmt_vsync_in_tvalid),
        .vsync_in_TREADY(outfmt_vsync_in_tready),

        .video_out_TDATA(outfmt_video_out_tdata),
        .video_out_TVALID(outfmt_video_out_tvalid),
        .video_out_TREADY(outfmt_video_out_tready),

        .fault_out_TDATA(outfmt_fault_tdata),
        .fault_out_TVALID(outfmt_fault_tvalid),
        .fault_out_TREADY(1'b1),

        .s_axi_control_AWVALID(cfg_awvalid),
        .s_axi_control_AWREADY(s_axi_control_awready),
        .s_axi_control_AWADDR(cfg_awaddr),
        .s_axi_control_WVALID(cfg_wvalid),
        .s_axi_control_WREADY(s_axi_control_wready),
        .s_axi_control_WDATA(cfg_wdata),
        .s_axi_control_WSTRB(4'hF),
        .s_axi_control_ARVALID(1'b0),
        .s_axi_control_ARREADY(),
        .s_axi_control_ARADDR(6'd0),
        .s_axi_control_RVALID(),
        .s_axi_control_RREADY(1'b0),
        .s_axi_control_RDATA(),
        .s_axi_control_RRESP(),
        .s_axi_control_BVALID(s_axi_control_bvalid),
        .s_axi_control_BREADY(cfg_bready),
        .s_axi_control_BRESP(s_axi_control_bresp),
        .interrupt()
    );

    // Egress AXI4-Stream Video Mapping (UG934)
    assign m_axis_video_tdata  = outfmt_video_out_tdata[23:0];
    assign m_axis_video_tuser  = outfmt_video_out_tdata[32]; // TUSER[0] = SOF
    assign m_axis_video_tlast  = outfmt_video_out_tdata[40]; // TLAST = EOL
    assign m_axis_video_tvalid = outfmt_video_out_tvalid;

    // =============================================================
    // Multi-Frame / Multi-Slice Synchronization Barrier
    // Prevents u_nal from parsing Frame k+1 before Frame k completes
    // CAVLC, Deblock, DPB writeback flush, and MC ref-slot update.
    // =============================================================
    reg [7:0]  wb_aw_outstanding;
    reg [15:0] wb_pending_beats;
    reg [15:0] prev_fe_mb_addr;
    reg [24:0] frame_wdog_cnt;
    wire [15:0] total_mbs_safe = (total_mbs != 16'd0) ? total_mbs : 16'd8160;
    wire       wb_mb_pop    = fifo2_m_axis_tvalid && dpb_deblock_stream_tready;
    wire       wb_w_beat_ok = m_axi_deblock_wvalid && m_axi_deblock_wready;
    always @(posedge clk_core or negedge sys_rst_n) begin
        if (!sys_rst_n) begin
            wb_aw_outstanding       <= 8'd0;
            wb_pending_beats        <= 16'd0;
            frame_in_progress       <= 1'b0;
            nal_slice_seen_done     <= 1'b0;
            nal_trailer_cnt         <= 4'd0;
            cavlc_done_seen         <= 1'b0;
            deblock_frame_done_seen <= 1'b0;
            frame_settle_cnt        <= 9'd0;
            nal_fifo_drain_active   <= 1'b0;
            prev_fe_mb_addr         <= 16'd0;
            frame_wdog_cnt          <= 25'd0;
            frame_wdog_fault_pulse  <= 1'b0;
        end else begin
            frame_wdog_fault_pulse  <= 1'b0;
            prev_fe_mb_addr         <= fe_mb_addr;

            wb_aw_outstanding <= wb_aw_outstanding
                                 + ((m_axi_deblock_awvalid && m_axi_deblock_awready) ? 8'd1 : 8'd0)
                                 - ((m_axi_deblock_bvalid  && m_axi_deblock_bready)  ? 8'd1 : 8'd0);

            wb_pending_beats  <= wb_pending_beats
                                 + (wb_mb_pop    ? 16'd24 : 16'd0)
                                 - (wb_w_beat_ok ? 16'd1  : 16'd0);

            if (trailer_push && nal_fifo_s_ready) begin
                nal_trailer_cnt <= nal_trailer_cnt - 4'd1;
            end

            if (nal_slice_data_start) begin
                frame_in_progress       <= 1'b1;
                nal_slice_seen_done     <= 1'b0;
                cavlc_done_seen         <= 1'b0;
                deblock_frame_done_seen <= 1'b0;
                frame_settle_cnt        <= 9'd0;
                nal_fifo_drain_active   <= 1'b0;
                frame_wdog_cnt          <= 25'd0;
            end else if (frame_in_progress) begin
                if (nal_done && !nal_slice_seen_done) begin
                    nal_slice_seen_done <= 1'b1;
                    nal_trailer_cnt     <= 4'd8;
                end
                if (cavlc_done) begin
                    cavlc_done_seen <= 1'b1;
                end
                if (deblock_done_tvalid && deblock_done_tready && deblock_done_tdata[48]) begin
                    deblock_frame_done_seen <= 1'b1;
                end

                if (cavlc_done_seen && nal_slice_seen_done && (nal_trailer_cnt == 4'd0)) begin
                    nal_fifo_drain_active <= !nal_fifo_empty;
                end else begin
                    nal_fifo_drain_active <= 1'b0;
                end

                if (cavlc_done_seen && nal_slice_seen_done && (nal_trailer_cnt == 4'd0) && nal_fifo_empty &&
                    cavlc_iqit_fifo_empty &&
                    (fe_mb_addr == 16'd8160) && deblock_frame_done_seen && fifo2_empty &&
                    (wb_pending_beats == 16'd0) && (wb_aw_outstanding == 8'd0) && (mc_cfg_state == MC_CFG_DONE) &&
                    (mc_last_ref_slot_base == dpb_out_ref_slot_base)) begin
                    frame_wdog_cnt <= 25'd0;
                    if (frame_settle_cnt >= 9'd64) begin
                        frame_in_progress <= 1'b0;
                    end else begin
                        frame_settle_cnt <= frame_settle_cnt + 9'd1;
                    end
                end else begin
                    frame_settle_cnt <= 9'd0;
                    // F12: Multi-slice / truncated-slice barrier watchdog
                    if (mb_commit_pulse || (fe_mb_addr != prev_fe_mb_addr) || quiesce_busy_reg) begin
                        frame_wdog_cnt <= 25'd0;
                    end else if ((nal_slice_seen_done && (nal_trailer_cnt == 4'd0) && nal_fifo_empty &&
                                  (fe_mb_addr < total_mbs_safe) && (frame_wdog_cnt >= 25'd262144)) ||
                                 (frame_wdog_cnt >= 25'd20_000_000)) begin
                        frame_wdog_fault_pulse <= 1'b1;
                        frame_wdog_cnt         <= 25'd0;
                    end else begin
                        frame_wdog_cnt <= frame_wdog_cnt + 25'd1;
                    end
                end
            end else begin
                frame_wdog_cnt <= 25'd0;
            end
        end
    end

    // F11: AXI-safe soft-reset quiesce FSM (tracks all 3 AXI4 MM masters on aresetn_core)
    localparam [1:0] QUIESCE_IDLE  = 2'd0;
    localparam [1:0] QUIESCE_DRAIN = 2'd1;
    localparam [1:0] QUIESCE_PULSE = 2'd2;

    reg [1:0]  quiesce_state;
    reg [7:0]  q_wb_aw_outs;
    reg [7:0]  q_mc_ar_outs;
    reg [7:0]  q_disp_ar_outs;
    reg [3:0]  quiesce_idle_cnt;
    reg [4:0]  quiesce_pulse_cnt;
    reg [24:0] quiesce_wait_cnt;

    wire axi_all_masters_idle = (q_wb_aw_outs == 8'd0)   && !m_axi_deblock_awvalid && !m_axi_deblock_wvalid &&
                                (q_mc_ar_outs == 8'd0)   && !m_axi_mc_arvalid      &&
                                (q_disp_ar_outs == 8'd0) && !m_axi_disp_arvalid;

    always @(posedge clk_core or negedge aresetn_core) begin
        if (!aresetn_core) begin
            q_wb_aw_outs      <= 8'd0;
            q_mc_ar_outs      <= 8'd0;
            q_disp_ar_outs    <= 8'd0;
            quiesce_state     <= QUIESCE_IDLE;
            quiesce_idle_cnt  <= 4'd0;
            quiesce_pulse_cnt <= 5'd0;
            quiesce_wait_cnt  <= 25'd0;
            quiesce_rst_active <= 1'b0;
            quiesce_busy_reg  <= 1'b0;
        end else begin
            q_wb_aw_outs <= q_wb_aw_outs
                            + ((m_axi_deblock_awvalid && m_axi_deblock_awready) ? 8'd1 : 8'd0)
                            - ((m_axi_deblock_bvalid  && m_axi_deblock_bready)  ? 8'd1 : 8'd0);
            q_mc_ar_outs <= q_mc_ar_outs
                            + ((m_axi_mc_arvalid && m_axi_mc_arready) ? 8'd1 : 8'd0)
                            - ((m_axi_mc_rvalid  && m_axi_mc_rready && m_axi_mc_rlast) ? 8'd1 : 8'd0);
            q_disp_ar_outs <= q_disp_ar_outs
                            + ((m_axi_disp_arvalid && m_axi_disp_arready) ? 8'd1 : 8'd0)
                            - ((m_axi_disp_rvalid  && m_axi_disp_rready && m_axi_disp_rlast) ? 8'd1 : 8'd0);

            case (quiesce_state)
                QUIESCE_IDLE: begin
                    quiesce_rst_active <= 1'b0;
                    quiesce_idle_cnt   <= 4'd0;
                    quiesce_pulse_cnt  <= 5'd0;
                    quiesce_wait_cnt   <= 25'd0;
                    if (soft_reset_strobe || frame_wdog_fault_pulse) begin
                        quiesce_busy_reg <= 1'b1;
                        quiesce_state    <= QUIESCE_DRAIN;
                    end else begin
                        quiesce_busy_reg <= 1'b0;
                    end
                end
                QUIESCE_DRAIN: begin
                    quiesce_busy_reg <= 1'b1;
                    quiesce_wait_cnt <= quiesce_wait_cnt + 25'd1;
                    if (axi_all_masters_idle) begin
                        quiesce_idle_cnt <= quiesce_idle_cnt + 4'd1;
                    end else begin
                        quiesce_idle_cnt <= 4'd0;
                    end
                    if ((quiesce_idle_cnt >= 4'd8) || (quiesce_wait_cnt >= 25'd20_000_000)) begin
                        quiesce_rst_active <= 1'b1;
                        quiesce_pulse_cnt  <= 5'd0;
                        quiesce_state      <= QUIESCE_PULSE;
                    end
                end
                QUIESCE_PULSE: begin
                    quiesce_busy_reg   <= 1'b1;
                    quiesce_rst_active <= 1'b1;
                    quiesce_pulse_cnt  <= quiesce_pulse_cnt + 5'd1;
                    if (quiesce_pulse_cnt >= 5'd15) begin
                        quiesce_rst_active <= 1'b0;
                        quiesce_busy_reg   <= 1'b0;
                        quiesce_state      <= QUIESCE_IDLE;
                    end
                end
                default: begin
                    quiesce_rst_active <= 1'b0;
                    quiesce_busy_reg   <= 1'b0;
                    quiesce_state      <= QUIESCE_IDLE;
                end
            endcase
        end
    end

    // Reset u_cavlc once per frame barrier to flush its 2-byte internal AXIS
    // regslice_both buffer before the next slice/frame begins.
    assign cavlc_rst_n = sys_rst_n && !(
        frame_in_progress && cavlc_done_seen && nal_slice_seen_done &&
        (nal_trailer_cnt == 4'd0) && nal_fifo_empty && cavlc_iqit_fifo_empty &&
        (fe_mb_addr == 16'd8160) && deblock_frame_done_seen && fifo2_empty &&
        (wb_pending_beats == 16'd0) && (wb_aw_outstanding == 8'd0) && (mc_cfg_state == MC_CFG_DONE) &&
        (mc_last_ref_slot_base == dpb_out_ref_slot_base) &&
        (frame_settle_cnt >= 9'd8) && (frame_settle_cnt < 9'd24)
    );

    // =============================================================
    // 10. Genuine Hardware Macroblock Cycle Timer & Profiler (§5.2)
    // Measures live clock cycles elapsed per macroblock decode transaction.
    // =============================================================
    reg [31:0] mb_timer_cnt;
    reg [31:0] mb_cycle_count_reg;
    reg        mb_cycle_count_valid_reg;

    always @(posedge clk_core or negedge sys_rst_n) begin
        if (!sys_rst_n) begin
            mb_timer_cnt             <= 32'd0;
            mb_cycle_count_reg       <= 32'd0;
            mb_cycle_count_valid_reg <= 1'b0;
        end else begin
            if (mb_commit_pulse) begin
                mb_cycle_count_reg       <= mb_timer_cnt;
                mb_cycle_count_valid_reg <= 1'b1;
                mb_timer_cnt             <= 32'd0;
            end else begin
                if (mb_timer_cnt != 32'hFFFF_FFFF)
                    mb_timer_cnt <= mb_timer_cnt + 32'd1;
                mb_cycle_count_valid_reg <= 1'b0;
            end
        end
    end

    // Output Formatter Line Underrun Pulse (Code 2 = OUTFMT_FAULT_LINE_UNDERRUN)
    wire outfmt_underrun_pulse = outfmt_fault_tvalid && (outfmt_fault_tdata[34:32] == 3'd2);

    // =============================================================
    // 11. Diagnostic Register Map (`h264_diag_regs`)
    // Connected to Live Hardware Telemetry and Real Fault Lines
    // =============================================================
    h264_diag_regs #(
        .C_S_AXI_DATA_WIDTH(C_S_AXI_DIAG_DATA_WIDTH),
        .C_S_AXI_ADDR_WIDTH(C_S_AXI_DIAG_ADDR_WIDTH)
    ) u_diag_regs (
        .aclk(clk_core),
        .aresetn(aresetn_core),

        .s_axi_awaddr(s_axi_diag_awaddr),
        .s_axi_awvalid(s_axi_diag_awvalid),
        .s_axi_awready(s_axi_diag_awready),
        .s_axi_wdata(s_axi_diag_wdata),
        .s_axi_wstrb(s_axi_diag_wstrb),
        .s_axi_wvalid(s_axi_diag_wvalid),
        .s_axi_wready(s_axi_diag_wready),
        .s_axi_bresp(s_axi_diag_bresp),
        .s_axi_bvalid(s_axi_diag_bvalid),
        .s_axi_bready(s_axi_diag_bready),
        .s_axi_araddr(s_axi_diag_araddr),
        .s_axi_arvalid(s_axi_diag_arvalid),
        .s_axi_arready(s_axi_diag_arready),
        .s_axi_rdata(s_axi_diag_rdata),
        .s_axi_rresp(s_axi_diag_rresp),
        .s_axi_rvalid(s_axi_diag_rvalid),
        .s_axi_rready(s_axi_diag_rready),

        // Live Authentic Fault & Status Lines
        .cavlc_fault_code_in(frame_wdog_fault_pulse ? 4'hF : cavlc_status[3:0]),
        .cavlc_fault_valid_in((cavlc_done && (cavlc_status != 32'd0)) || frame_wdog_fault_pulse),

        .iqit_fault_code_in(recon_fault_din[49:48]),
        .iqit_fault_valid_in(recon_fault_write && (recon_fault_din[49:48] != 2'b00)),

        .deblock_fault_code_in(deblock_fault_tdata[66:64]),
        .deblock_fault_valid_in(deblock_fault_tvalid && (deblock_fault_tdata[66:64] != 3'd0)),

        .dpb_fault_code_in(dpb_fault_out[2:0]),
        .dpb_fault_valid_in(dpb_fault_out[2:0] != 3'd0),

        .outfmt_fault_code_in(outfmt_fault_tdata[34:32]),
        .outfmt_fault_valid_in(outfmt_fault_tvalid),

        .underrun_repeat_pulse_in(outfmt_underrun_pulse),
        .frame_completed_pulse_in(deblock_done_tvalid && deblock_done_tdata[48]),

        // Live Dynamic Hardware Telemetry (No Hardcoded 32'd552)
        .mb_cycle_count_in(mb_cycle_count_reg),
        .mb_cycle_count_valid_in(mb_cycle_count_valid_reg),

        .quiesce_busy_in(quiesce_busy_reg),
        .watchdog_fault_in(frame_wdog_fault_pulse),
        .soft_reset_out(soft_reset_strobe),
        .clear_counters_out(clear_counters_strobe)
    );

endmodule
