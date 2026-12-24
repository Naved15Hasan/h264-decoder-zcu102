`timescale 1ns/1ps
// =============================================================================
// Full-System End-to-End Verification: H.264 Bitstream -> DDR4 -> OutFmt ->
// BT.709 CSC -> Async V_AXI4S_VID_OUT Bridge -> HDMI TX Pipeline -> TMDS Decode
// Target: Stream 1 (1920x1080) verified against golden stream1_exp_rgb888_1080p.bin
// =============================================================================
module tb_full_h264_to_tmds;

    localparam int H_ACTIVE     = 1920;
    localparam int H_FRONT      = 88;
    localparam int H_SYNC       = 44;
    localparam int H_BACK       = 148;
    localparam int H_TOTAL      = 2200;

    localparam int V_ACTIVE     = 1080;
    localparam int V_FRONT      = 4;
    localparam int V_SYNC       = 5;
    localparam int V_BACK       = 36;
    localparam int V_TOTAL      = 1125;

    localparam int FRAME_PIXELS = H_ACTIVE * V_ACTIVE; // 2,073,600

    localparam [9:0] CTRL_00 = 10'b1101010100;
    localparam [9:0] CTRL_01 = 10'b0010101011;
    localparam [9:0] CTRL_10 = 10'b0101010100;
    localparam [9:0] CTRL_11 = 10'b1010101011;

    // -------------------------------------------------------------------------
    // Clocks & Resets
    // -------------------------------------------------------------------------
    logic clk_core     = 1'b0; // 180.000 MHz
    logic clk_mem      = 1'b0; // 300.120 MHz
    logic tx_video_clk = 1'b0; // 148.500 MHz
    logic txoutclk     = 1'b0; // 74.250 MHz

    always #2.778  clk_core     = ~clk_core;
    always #1.666  clk_mem      = ~clk_mem;
    always #3.367  tx_video_clk = ~tx_video_clk;
    always #6.734  txoutclk     = ~txoutclk;

    logic aresetn_core   = 1'b0;
    logic aresetn_mem    = 1'b0;
    logic tx_video_rst_n = 1'b0;
    logic txoutclk_rst_n = 1'b0;

    // -------------------------------------------------------------------------
    // Golden RGB888 Vector Load (Q10 BT.709 conversion of stream1_jm.yuv)
    // -------------------------------------------------------------------------
    byte rgb_mem [0 : FRAME_PIXELS * 3 - 1];
    string bitstream_path = "verif/tests/streams/stream1.264";
    string rgb_vec_path   = "hw/video_out/wip_hdmi_tx/verif/vectors/stream1_exp_rgb888_1080p.bin";

    initial begin
        int rfd, rn;
        string s;
        if ($value$plusargs("BITSTREAM=%s", s)) bitstream_path = s;
        if ($value$plusargs("RGB_VEC=%s", s))   rgb_vec_path   = s;
        rfd = $fopen(rgb_vec_path, "rb");
        if (rfd == 0) $fatal(1, "Cannot open expected RGB vector file: %0s", rgb_vec_path);
        rn = $fread(rgb_mem, rfd);
        $fclose(rfd);
        if (rn != FRAME_PIXELS * 3)
            $fatal(1, "RGB vector size mismatch: got %0d, expected %0d", rn, FRAME_PIXELS * 3);
        $display("[INIT] Loaded %0d expected BT.709 RGB888 bytes from %0s", rn, rgb_vec_path);
    end

    // -------------------------------------------------------------------------
    // Video Timing Generator (CTA-861-G 1080p60 on 148.500 MHz tx_video_clk)
    // -------------------------------------------------------------------------
    wire        vt_de, vt_hsync, vt_vsync, vt_h_act, vt_v_act, vt_fstart, vt_lstart;
    wire [11:0] vt_x, vt_y;

    vtiming_gen #(
        .H_ACTIVE(H_ACTIVE), .H_FRONT(H_FRONT), .H_SYNC(H_SYNC), .H_BACK(H_BACK), .H_TOTAL(H_TOTAL),
        .V_ACTIVE(V_ACTIVE), .V_FRONT(V_FRONT), .V_SYNC(V_SYNC), .V_BACK(V_BACK), .V_TOTAL(V_TOTAL)
    ) u_vt_sys (
        .clk        (tx_video_clk),
        .rst_n      (tx_video_rst_n),
        .vid_de     (vt_de),
        .vid_hsync  (vt_hsync),
        .vid_vsync  (vt_vsync),
        .pixel_x    (vt_x),
        .pixel_y    (vt_y),
        .h_active   (vt_h_act),
        .v_active   (vt_v_act),
        .frame_start(vt_fstart),
        .line_start (vt_lstart)
    );

    // -------------------------------------------------------------------------
    // H.264 Decoder Top + DDR4 Memory Model
    // -------------------------------------------------------------------------
    wire [63:0] m_axi_deblock_awaddr, m_axi_mc_araddr, m_axi_disp_araddr;
    wire [7:0]  m_axi_deblock_awlen,  m_axi_mc_arlen,  m_axi_disp_arlen;
    wire [2:0]  m_axi_deblock_awsize, m_axi_mc_arsize, m_axi_disp_arsize;
    wire [1:0]  m_axi_deblock_awburst,m_axi_mc_arburst,m_axi_disp_arburst;
    wire        m_axi_deblock_awvalid,m_axi_mc_arvalid,m_axi_disp_arvalid;
    wire        m_axi_deblock_awready,m_axi_mc_arready,m_axi_disp_arready;

    wire [127:0] m_axi_deblock_wdata;
    wire [15:0]  m_axi_deblock_wstrb;
    wire         m_axi_deblock_wlast, m_axi_deblock_wvalid, m_axi_deblock_wready;
    wire [1:0]   m_axi_deblock_bresp;
    wire         m_axi_deblock_bvalid, m_axi_deblock_bready;

    wire [255:0] m_axi_mc_rdata;
    wire [127:0] m_axi_disp_rdata;
    wire [1:0]   m_axi_mc_rresp, m_axi_disp_rresp;
    wire         m_axi_mc_rlast, m_axi_mc_rvalid, m_axi_mc_rready;
    wire         m_axi_disp_rlast, m_axi_disp_rvalid, m_axi_disp_rready;

    logic [7:0] s_axis_bitstream_tdata  = 8'd0;
    logic       s_axis_bitstream_tvalid = 1'b0;
    wire        s_axis_bitstream_tready;
    logic       s_axis_bitstream_tlast  = 1'b0;

    wire [23:0] dec_video_tdata;
    wire        dec_video_tvalid, dec_video_tready, dec_video_tuser, dec_video_tlast;

    axi4_mem u_mem (
        .clk               (clk_core),
        .rst_n             (aresetn_core),
        .s_axi_wb_awaddr   (m_axi_deblock_awaddr),
        .s_axi_wb_awlen    (m_axi_deblock_awlen),
        .s_axi_wb_awsize   (m_axi_deblock_awsize),
        .s_axi_wb_awburst  (m_axi_deblock_awburst),
        .s_axi_wb_awid     (16'd0),
        .s_axi_wb_awvalid  (m_axi_deblock_awvalid),
        .s_axi_wb_awready  (m_axi_deblock_awready),
        .s_axi_wb_wdata    (m_axi_deblock_wdata),
        .s_axi_wb_wstrb    (m_axi_deblock_wstrb),
        .s_axi_wb_wlast    (m_axi_deblock_wlast),
        .s_axi_wb_wvalid   (m_axi_deblock_wvalid),
        .s_axi_wb_wready   (m_axi_deblock_wready),
        .s_axi_wb_bid      (),
        .s_axi_wb_bresp    (m_axi_deblock_bresp),
        .s_axi_wb_bvalid   (m_axi_deblock_bvalid),
        .s_axi_wb_bready   (m_axi_deblock_bready),
        .s_axi_mc_araddr   (m_axi_mc_araddr),
        .s_axi_mc_arlen    (m_axi_mc_arlen),
        .s_axi_mc_arsize   (m_axi_mc_arsize),
        .s_axi_mc_arburst  (m_axi_mc_arburst),
        .s_axi_mc_arid     (16'd0),
        .s_axi_mc_arvalid  (m_axi_mc_arvalid),
        .s_axi_mc_arready  (m_axi_mc_arready),
        .s_axi_mc_rdata    (m_axi_mc_rdata),
        .s_axi_mc_rresp    (m_axi_mc_rresp),
        .s_axi_mc_rlast    (m_axi_mc_rlast),
        .s_axi_mc_rvalid   (m_axi_mc_rvalid),
        .s_axi_mc_rready   (m_axi_mc_rready),
        .s_axi_disp_araddr (m_axi_disp_araddr),
        .s_axi_disp_arlen  (m_axi_disp_arlen),
        .s_axi_disp_arsize (m_axi_disp_arsize),
        .s_axi_disp_arburst(m_axi_disp_arburst),
        .s_axi_disp_arid   (16'd0),
        .s_axi_disp_arvalid(m_axi_disp_arvalid),
        .s_axi_disp_arready(m_axi_disp_arready),
        .s_axi_disp_rdata  (m_axi_disp_rdata),
        .s_axi_disp_rresp  (m_axi_disp_rresp),
        .s_axi_disp_rlast  (m_axi_disp_rlast),
        .s_axi_disp_rvalid (m_axi_disp_rvalid),
        .s_axi_disp_rready (m_axi_disp_rready)
    );

    h264_decoder_top u_dut (
        .clk_core               (clk_core),
        .clk_mem                (clk_mem),
        .aresetn_core           (aresetn_core),
        .aresetn_mem            (aresetn_mem),
        .ddr4_base_addr_offset  (64'd0),
        .s_axis_bitstream_tdata (s_axis_bitstream_tdata),
        .s_axis_bitstream_tvalid(s_axis_bitstream_tvalid),
        .s_axis_bitstream_tready(s_axis_bitstream_tready),
        .s_axis_bitstream_tlast (s_axis_bitstream_tlast),
        .m_axi_deblock_awaddr   (m_axi_deblock_awaddr),
        .m_axi_deblock_awlen    (m_axi_deblock_awlen),
        .m_axi_deblock_awsize   (m_axi_deblock_awsize),
        .m_axi_deblock_awburst  (m_axi_deblock_awburst),
        .m_axi_deblock_awvalid  (m_axi_deblock_awvalid),
        .m_axi_deblock_awready  (m_axi_deblock_awready),
        .m_axi_deblock_wdata    (m_axi_deblock_wdata),
        .m_axi_deblock_wstrb    (m_axi_deblock_wstrb),
        .m_axi_deblock_wlast    (m_axi_deblock_wlast),
        .m_axi_deblock_wvalid   (m_axi_deblock_wvalid),
        .m_axi_deblock_wready   (m_axi_deblock_wready),
        .m_axi_deblock_bresp    (m_axi_deblock_bresp),
        .m_axi_deblock_bvalid   (m_axi_deblock_bvalid),
        .m_axi_deblock_bready   (m_axi_deblock_bready),
        .m_axi_mc_araddr        (m_axi_mc_araddr),
        .m_axi_mc_arlen         (m_axi_mc_arlen),
        .m_axi_mc_arsize        (m_axi_mc_arsize),
        .m_axi_mc_arburst       (m_axi_mc_arburst),
        .m_axi_mc_arvalid       (m_axi_mc_arvalid),
        .m_axi_mc_arready       (m_axi_mc_arready),
        .m_axi_mc_rdata         (m_axi_mc_rdata),
        .m_axi_mc_rresp         (m_axi_mc_rresp),
        .m_axi_mc_rlast         (m_axi_mc_rlast),
        .m_axi_mc_rvalid        (m_axi_mc_rvalid),
        .m_axi_mc_rready        (m_axi_mc_rready),
        .m_axi_disp_araddr      (m_axi_disp_araddr),
        .m_axi_disp_arlen       (m_axi_disp_arlen),
        .m_axi_disp_arsize      (m_axi_disp_arsize),
        .m_axi_disp_arburst     (m_axi_disp_arburst),
        .m_axi_disp_arvalid     (m_axi_disp_arvalid),
        .m_axi_disp_arready     (m_axi_disp_arready),
        .m_axi_disp_rdata       (m_axi_disp_rdata),
        .m_axi_disp_rresp       (m_axi_disp_rresp),
        .m_axi_disp_rlast       (m_axi_disp_rlast),
        .m_axi_disp_rvalid      (m_axi_disp_rvalid),
        .m_axi_disp_rready      (m_axi_disp_rready),
        .m_axis_video_tdata     (dec_video_tdata),
        .m_axis_video_tvalid    (dec_video_tvalid),
        .m_axis_video_tready    (dec_video_tready),
        .m_axis_video_tuser     (dec_video_tuser),
        .m_axis_video_tlast     (dec_video_tlast),
        .vtc_vsync              (vt_vsync),
        .s_axi_diag_awaddr      (6'd0),
        .s_axi_diag_awvalid     (1'b0),
        .s_axi_diag_wdata       (32'd0),
        .s_axi_diag_wstrb       (4'd0),
        .s_axi_diag_wvalid      (1'b0),
        .s_axi_diag_bready      (1'b1),
        .s_axi_diag_araddr      (6'd0),
        .s_axi_diag_arvalid     (1'b0),
        .s_axi_diag_rready      (1'b1)
    );

    // -------------------------------------------------------------------------
    // CSC (YCbCr 4:4:4 -> RGB888 on clk_core)
    // -------------------------------------------------------------------------
    wire [23:0] csc_rgb_tdata;
    wire        csc_rgb_tvalid, csc_rgb_tready, csc_rgb_tuser, csc_rgb_tlast;

    csc_ycbcr444_to_rgb888 u_csc (
        .aclk         (clk_core),
        .aresetn      (aresetn_core),
        .s_axis_tdata (dec_video_tdata),
        .s_axis_tvalid(dec_video_tvalid),
        .s_axis_tready(dec_video_tready),
        .s_axis_tuser (dec_video_tuser),
        .s_axis_tlast (dec_video_tlast),
        .m_axis_tdata (csc_rgb_tdata),
        .m_axis_tvalid(csc_rgb_tvalid),
        .m_axis_tready(csc_rgb_tready),
        .m_axis_tuser (csc_rgb_tuser),
        .m_axis_tlast (csc_rgb_tlast)
    );

    // -------------------------------------------------------------------------
    // Behavioral v_axi4s_vid_out Async FIFO + Timing Bridge (clk_core -> tx_video_clk)
    // -------------------------------------------------------------------------
    localparam int AFIFO_AW = 12;
    localparam int AFIFO_DEPTH = (1 << AFIFO_AW); // 4096 pixels (>2 full scanlines)
    logic [25:0] afifo_mem [0:AFIFO_DEPTH-1];

    logic [AFIFO_AW:0] wptr_bin, wptr_gray, wptr_gray_s1, wptr_gray_s2;
    logic [AFIFO_AW:0] rptr_bin, rptr_gray, rptr_gray_s1, rptr_gray_s2;

    wire [AFIFO_AW:0] wptr_bin_next  = wptr_bin + 1'b1;
    wire [AFIFO_AW:0] wptr_gray_next = wptr_bin_next ^ (wptr_bin_next >> 1);
    wire afifo_full = (wptr_gray == {~rptr_gray_s2[AFIFO_AW:AFIFO_AW-1], rptr_gray_s2[AFIFO_AW-2:0]});
    wire afifo_wr_en = csc_rgb_tvalid && !afifo_full;
    assign csc_rgb_tready = !afifo_full;

    always_ff @(posedge clk_core) begin
        if (!aresetn_core) begin
            wptr_bin     <= '0;
            wptr_gray    <= '0;
            rptr_gray_s1 <= '0;
            rptr_gray_s2 <= '0;
        end else begin
            rptr_gray_s1 <= rptr_gray;
            rptr_gray_s2 <= rptr_gray_s1;
            if (afifo_wr_en) begin
                afifo_mem[wptr_bin[AFIFO_AW-1:0]] <= {csc_rgb_tuser, csc_rgb_tlast, csc_rgb_tdata};
                wptr_bin  <= wptr_bin_next;
                wptr_gray <= wptr_gray_next;
            end
        end
    end

    wire afifo_empty = (rptr_gray == wptr_gray_s2);
    wire [25:0] afifo_rd_word  = afifo_mem[rptr_bin[AFIFO_AW-1:0]];
    wire        afifo_rd_tuser = afifo_rd_word[25];
    wire [23:0] afifo_rd_data  = afifo_rd_word[23:0];

    logic        vid_out_locked    = 1'b0;
    logic        vid_out_overflow  = 1'b0;
    logic        vid_out_underflow = 1'b0;
    logic [23:0] vid_out_data      = 24'd0;
    logic        vid_out_de        = 1'b0;
    logic        vid_out_hsync     = 1'b0;
    logic        vid_out_vsync     = 1'b0;

    // Lock cleanly onto SOF (tuser=1) at vtiming_gen frame_start
    wire lock_acquire   = !vid_out_locked && vt_fstart && !afifo_empty && afifo_rd_tuser;
    wire active_locked  = vid_out_locked || lock_acquire;
    wire align_drop     = !vid_out_locked && !afifo_empty && !afifo_rd_tuser;
    wire active_pop     = active_locked && vt_de && !afifo_empty;
    wire afifo_rd_en    = align_drop || active_pop;
    wire [AFIFO_AW:0] rptr_bin_next  = rptr_bin + 1'b1;
    wire [AFIFO_AW:0] rptr_gray_next = rptr_bin_next ^ (rptr_bin_next >> 1);

    always_ff @(posedge tx_video_clk) begin
        if (!tx_video_rst_n) begin
            rptr_bin          <= '0;
            rptr_gray         <= '0;
            wptr_gray_s1      <= '0;
            wptr_gray_s2      <= '0;
            vid_out_locked    <= 1'b0;
            vid_out_underflow <= 1'b0;
            vid_out_data      <= 24'd0;
            vid_out_de        <= 1'b0;
            vid_out_hsync     <= 1'b0;
            vid_out_vsync     <= 1'b0;
        end else begin
            wptr_gray_s1 <= wptr_gray;
            wptr_gray_s2 <= wptr_gray_s1;

            if (lock_acquire) begin
                vid_out_locked <= 1'b1;
                $display("[%0t ns] v_axi4s_vid_out bridge LOCKED onto decoded H.264 SOF!", $time);
            end else if (vid_out_locked && vt_fstart && (afifo_empty || !afifo_rd_tuser)) begin
                // Lost SOF alignment on next frame boundary
                vid_out_locked <= 1'b0;
            end

            if (vid_out_locked && vt_de && afifo_empty) begin
                vid_out_underflow <= 1'b1;
            end

            if (afifo_rd_en) begin
                rptr_bin  <= rptr_bin_next;
                rptr_gray <= rptr_gray_next;
            end

            vid_out_hsync <= vt_hsync;
            vid_out_vsync <= vt_vsync;
            if (active_pop) begin
                vid_out_de   <= 1'b1;
                vid_out_data <= afifo_rd_data;
            end else begin
                vid_out_de   <= 1'b0;
                vid_out_data <= 24'd0;
            end
        end
    end

    // -------------------------------------------------------------------------
    // Integrated HDMI TX Pipeline Under Test
    // -------------------------------------------------------------------------
    logic       ext_src_sel  = 1'b0;
    logic [1:0] pattern_mode = 2'b00;
    wire [39:0] ch0_tdata, ch1_tdata, ch2_tdata;
    wire [0:0]  ch0_tuser, ch1_tuser, ch2_tuser;
    wire        ch0_tvalid, ch1_tvalid, ch2_tvalid;
    wire        link_ready, fifo_overflow, fifo_underflow;
    wire [2:0]  link_state;

    hdmi_tx_pipeline u_hdmi (
        .tx_video_clk  (tx_video_clk),
        .tx_video_rst_n(tx_video_rst_n),
        .txoutclk      (txoutclk),
        .txoutclk_rst_n(txoutclk_rst_n),
        .ext_src_sel   (ext_src_sel),
        .pattern_mode  (pattern_mode),
        .vid_out_locked(1'b1),
        .ext_vid_data  (vid_out_data),
        .ext_vid_de    (vid_out_de),
        .ext_vid_hsync (vid_out_hsync),
        .ext_vid_vsync (vid_out_vsync),
        .ch0_tdata     (ch0_tdata),
        .ch0_tuser     (ch0_tuser),
        .ch0_tvalid    (ch0_tvalid),
        .ch0_tready    (1'b1),
        .ch1_tdata     (ch1_tdata),
        .ch1_tuser     (ch1_tuser),
        .ch1_tvalid    (ch1_tvalid),
        .ch1_tready    (1'b1),
        .ch2_tdata     (ch2_tdata),
        .ch2_tuser     (ch2_tuser),
        .ch2_tvalid    (ch2_tvalid),
        .ch2_tready    (1'b1),
        .link_ready    (link_ready),
        .fifo_overflow (fifo_overflow),
        .fifo_underflow(fifo_underflow),
        .link_state    (link_state)
    );

    // -------------------------------------------------------------------------
    // TMDS 8b/10b Decoder & Scoreboard
    // -------------------------------------------------------------------------
    function automatic bit is_ctrl_token(input logic [9:0] sym);
        return (sym == CTRL_00) || (sym == CTRL_01) || (sym == CTRL_10) || (sym == CTRL_11);
    endfunction

    function automatic logic [1:0] decode_ctrl(input logic [9:0] sym);
        case (sym)
            CTRL_00: return 2'b00;
            CTRL_01: return 2'b01;
            CTRL_10: return 2'b10;
            CTRL_11: return 2'b11;
            default: return 2'b00;
        endcase
    endfunction

    function automatic logic [7:0] tmds_decode_byte(input logic [9:0] sym);
        logic [7:0] q_m, d;
        q_m = sym[9] ? ~sym[7:0] : sym[7:0];
        d[0] = q_m[0];
        if (sym[8]) begin
            for (int i = 1; i < 8; i++) d[i] = q_m[i] ^ q_m[i-1];
        end else begin
            for (int i = 1; i < 8; i++) d[i] = ~(q_m[i] ^ q_m[i-1]);
        end
        return d;
    endfunction

    int err_count = 0;
    int tpg_bar_checks = 0;
    int live_pixel_checks = 0;
    int live_frames_verified = 0;
    bit tpg_check_en = 1'b1;
    bit live_check_en = 1'b0;
    bit live_armed = 1'b0;
    bit stream_synced = 1'b0;
    int line_pix_cnt = 0;
    int live_rx_idx = 0;
    bit prev_de = 1'b0;
    bit prev_vs = 1'b0;

    task automatic check_tmds_symbol(input logic [9:0] s0, input logic [9:0] s1, input logic [9:0] s2);
        logic [23:0] rgb, exp_rgb;
        logic [1:0]  ctrl;
        bit dec_vs;
        if (!stream_synced) begin
            if (s0 != 10'd0) stream_synced = 1'b1;
            else return;
        end
        if (!is_ctrl_token(s0)) begin
            rgb = {tmds_decode_byte(s2), tmds_decode_byte(s1), tmds_decode_byte(s0)};
            if (!prev_de) line_pix_cnt = 0;
            if (live_armed) begin
                if (live_rx_idx < FRAME_PIXELS) begin
                    exp_rgb = {rgb_mem[live_rx_idx*3+0], rgb_mem[live_rx_idx*3+1], rgb_mem[live_rx_idx*3+2]};
                    if (rgb !== exp_rgb) begin
                        if (err_count < 20)
                            $display("ERROR [%0t]: Live H264->TMDS mismatch @ pix=%0d got=0x%06x exp=0x%06x",
                                     $time, live_rx_idx, rgb, exp_rgb);
                        err_count++;
                    end
                    live_pixel_checks++;
                    live_rx_idx++;
                    if (live_rx_idx == FRAME_PIXELS) begin
                        live_frames_verified++;
                        $display("[%0t ns] Live H264->CSC->TMDS frame #%0d verified BIT-EXACT (%0d pixels, err=%0d)!",
                                 $time, live_frames_verified, FRAME_PIXELS, err_count);
                        live_rx_idx = 0;
                    end
                end
            end else if (tpg_check_en) begin
                if (line_pix_cnt == 100  && rgb !== 24'hFF_FF_FF) err_count++;
                if (line_pix_cnt == 300  && rgb !== 24'hFF_FF_00) err_count++;
                if (line_pix_cnt == 1300 && rgb !== 24'hFF_00_00) err_count++;
                if (line_pix_cnt == 1800 && rgb !== 24'h00_00_00) err_count++;
                if (line_pix_cnt == 100 || line_pix_cnt == 300 || line_pix_cnt == 1300 || line_pix_cnt == 1800)
                    tpg_bar_checks++;
            end
            line_pix_cnt++;
            prev_de = 1'b1;
            prev_vs = 1'b0;
        end else begin
            ctrl   = decode_ctrl(s0);
            dec_vs = ctrl[1];
            if (prev_de && line_pix_cnt != H_ACTIVE) begin
                if (err_count < 20)
                    $display("ERROR [%0t]: Torn active line width=%0d (exp %0d)", $time, line_pix_cnt, H_ACTIVE);
                err_count++;
            end
            if (dec_vs && !prev_vs) begin
                if (live_check_en && vid_out_locked) begin
                    live_armed  = 1'b1;
                    live_rx_idx = 0;
                end
            end
            prev_de = 1'b0;
            prev_vs = dec_vs;
        end
    endtask

    always @(posedge txoutclk) begin
        if (txoutclk_rst_n && link_ready) begin
            if (fifo_overflow || fifo_underflow) begin
                if (err_count < 20)
                    $display("ERROR [%0t]: HDMI CDC FIFO fault ovf=%b unf=%b", $time, fifo_overflow, fifo_underflow);
                err_count++;
            end
            check_tmds_symbol(ch0_tdata[9:0],  ch1_tdata[9:0],  ch2_tdata[9:0]);
            check_tmds_symbol(ch0_tdata[19:10], ch1_tdata[19:10], ch2_tdata[19:10]);
        end
    end

    // -------------------------------------------------------------------------
    // H.264 Decode Monitor & Stimulus Driver
    // -------------------------------------------------------------------------
    int deblock_mb_cnt = 0;
    bit frame0_committed = 1'b0;
    int outfmt_underrun_after_commit = 0;
    int csc_pix_seen = 0;

    always @(posedge clk_core) begin
        if (aresetn_core) begin
            if (u_dut.deblock_done_tvalid && u_dut.deblock_done_tready) begin
                deblock_mb_cnt++;
                if (deblock_mb_cnt % 1000 == 0 || deblock_mb_cnt == 8160)
                    $display("[%0t ns] Deblock MB %0d / 8160", $time, deblock_mb_cnt);
                if (deblock_mb_cnt >= 8160 && !frame0_committed) begin
                    frame0_committed <= 1'b1;
                    $display("[%0t ns] H.264 Frame 0 deblocked (%0d MBs)", $time, deblock_mb_cnt);
                end
            end
            if (csc_rgb_tvalid && csc_rgb_tready) begin
                if (csc_pix_seen == 0)
                    $display("[%0t ns] First live CSC RGB888 pixel emitted (tuser=%b, rgb=0x%06x)",
                             $time, csc_rgb_tuser, csc_rgb_tdata);
                csc_pix_seen++;
            end
            if (frame0_committed && vid_out_locked && u_dut.outfmt_fault_tvalid) begin
                outfmt_underrun_after_commit++;
                if (outfmt_underrun_after_commit <= 5)
                    $display("ERROR [%0t ns]: OutFmt fault after commit! data=0x%016x",
                             $time, u_dut.outfmt_fault_tdata);
            end
        end
    end

    initial begin
        int fd, rd, byte_cnt;
        logic [7:0] byte_read;
        $display("=================================================================");
        $display("  FULL INTEGRATED SYSTEM E2E VERIFICATION (H.264 -> CSC -> TMDS)");
        $display("=================================================================");

        aresetn_core   = 1'b0;
        aresetn_mem    = 1'b0;
        tx_video_rst_n = 1'b0;
        txoutclk_rst_n = 1'b0;
        repeat (16) @(posedge txoutclk);
        @(negedge txoutclk);   txoutclk_rst_n = 1'b1;
        repeat (16) @(posedge tx_video_clk);
        @(negedge tx_video_clk); tx_video_rst_n = 1'b1;
        repeat (32) @(posedge clk_core);
        @(negedge clk_core);   aresetn_core = 1'b1; aresetn_mem = 1'b1;

        wait (link_ready);
        $display("[%0t ns] HDMI TMDS link ready (TPG mode=00 active)!", $time);

        fd = $fopen(bitstream_path, "rb");
        if (fd == 0) $fatal(1, "Cannot open bitstream: %0s", bitstream_path);

        byte_cnt = 0;
        while (!$feof(fd)) begin
            rd = $fread(byte_read, fd);
            if (rd != 0) begin
                byte_cnt++;
                s_axis_bitstream_tdata  = byte_read;
                s_axis_bitstream_tvalid = 1'b1;
                s_axis_bitstream_tlast  = $feof(fd);
                @(posedge clk_core);
                while (!s_axis_bitstream_tready) @(posedge clk_core);
            end
        end
        s_axis_bitstream_tvalid = 1'b0;
        $fclose(fd);
        $display("[%0t ns] Bitstream injected cleanly (%0d bytes).", $time, byte_cnt);
        $fflush();

        begin : prog_mon
            fork
                wait (frame0_committed);
                forever begin
                    #5000000;
                    $display("[%0t ns] Progress: fe_mb=%0d deblock_mb=%0d tpg_bars=%0d csc_pix=%0d",
                             $time, u_dut.fe_mb_addr, deblock_mb_cnt, tpg_bar_checks, csc_pix_seen);
                    $fflush();
                end
            join_any
            disable fork;
        end
        // Wait for DPB writeback drain (~2000 cycles) cleanly
        repeat (5000) @(posedge clk_core);
        $display("[%0t ns] Frame 0 flushed to DDR4! TPG bar checks so far=%0d. Switching ext_src_sel=1...",
                 $time, tpg_bar_checks);

        tpg_check_en  = 1'b0;
        live_check_en = 1'b1;
        ext_src_sel   = 1'b1;

        // Wait up to ~60 ms for VSYNC + vid_out lock + full 1080p TMDS frame verify
        fork
            begin : wait_done
                wait (live_frames_verified >= 1);
            end
            begin : watchdog
                #80000000; // 80 ms timeout after frame commit
                $display("ERROR [%0t ns]: Watchdog timeout waiting for Live H264->TMDS frame! csc_pix=%0d vid_out_locked=%b",
                         $time, csc_pix_seen, vid_out_locked);
                err_count++;
            end
        join_any
        disable fork;

        if (!vid_out_locked || vid_out_underflow || vid_out_overflow || outfmt_underrun_after_commit > 0) begin
            $display("ERROR: System bridge fault! locked=%b ovf=%b unf=%b outfmt_faults=%0d",
                     vid_out_locked, vid_out_overflow, vid_out_underflow, outfmt_underrun_after_commit);
            err_count++;
        end
        if (tpg_bar_checks < 1000) begin
            $display("ERROR: Insufficient TPG bar checks (%0d)", tpg_bar_checks);
            err_count++;
        end

        $display("=================================================================");
        $display("  FULL INTEGRATED H.264 -> CSC -> TMDS E2E SUMMARY");
        $display("  Deblock MBs Committed      : %0d", deblock_mb_cnt);
        $display("  TPG Spot Checks (sel=0)    : %0d", tpg_bar_checks);
        $display("  Live CSC Pixels Emitted    : %0d", csc_pix_seen);
        $display("  Live H.264->TMDS Frames    : %0d (pixels=%0d)", live_frames_verified, live_pixel_checks);
        $display("  vid_out locked / ovf / unf : %0b / %0b / %0b", vid_out_locked, vid_out_overflow, vid_out_underflow);
        $display("  OutFmt faults after commit : %0d", outfmt_underrun_after_commit);
        $display("  Total Errors               : %0d", err_count);
        if (err_count == 0 && live_frames_verified >= 1 && live_pixel_checks >= FRAME_PIXELS)
            $display("  VERDICT: *** FULL H.264 TO TMDS E2E PASSED ***");
        else
            $display("  VERDICT: *** FULL H.264 TO TMDS E2E FAILED ***");
        $display("=================================================================");

        if (err_count == 0) $finish(0);
        else $fatal(1, "Full H.264 to TMDS E2E failed");
    end

endmodule
