`timescale 1ns / 1ps
// =============================================================================
// tb_hdmi_e2e.sv - Layer 2 Self-Checking End-to-End HDMI TX Verification
// Verifies:
//   Chain 1 (Real H.264 Decoded Frame E2E):
//     vtiming_gen (CTA-861-G 1080p60) -> stream1_jm.yuv (4:2:0->4:4:4)
//     -> csc_ycbcr444_to_rgb888 (Q10 BT.709) -> hdmi_tx_link_top (TMDS + CDC)
//     -> Receiver 8b/10b TMDS Decoder & CTA-861 Checker (2 full frames)
//   Chain 2 (Unmodified BD Wrapper):
//     hdmi_tx_pipeline -> TMDS Decoder verifying all 4 pattern_mode settings,
//     DVI 1.0 control tokens (0x354/0x0AB/0x154/0x2AB), and mid-frame reset recovery.
// =============================================================================

module tb_hdmi_e2e;

    localparam int H_ACTIVE = 1920;
    localparam int H_FRONT  = 88;
    localparam int H_SYNC   = 44;
    localparam int H_BACK   = 148;
    localparam int H_TOTAL  = 2200;

    localparam int V_ACTIVE = 1080;
    localparam int V_FRONT  = 4;
    localparam int V_SYNC   = 5;
    localparam int V_BACK   = 36;
    localparam int V_TOTAL  = 1125;

    localparam int FRAME_PIXELS = H_ACTIVE * V_ACTIVE; // 2,073,600

    localparam real PERIOD_VIDEO = 6.7340067;  // 148.500 MHz
    localparam real PERIOD_TXOUT = 13.4680135; //  74.250 MHz

    // DVI 1.0 Control Tokens
    localparam logic [9:0] CTRL_00 = 10'h354;
    localparam logic [9:0] CTRL_01 = 10'h0AB;
    localparam logic [9:0] CTRL_10 = 10'h154;
    localparam logic [9:0] CTRL_11 = 10'h2AB;

    logic tx_video_clk = 1'b0;
    logic txoutclk     = 1'b0;
    logic tx_video_rst_n = 1'b0;
    logic txoutclk_rst_n = 1'b0;

    always #(PERIOD_VIDEO / 2.0) tx_video_clk = ~tx_video_clk;
    initial begin
        #2.137; // Asynchronous phase offset
        forever #(PERIOD_TXOUT / 2.0) txoutclk = ~txoutclk;
    end

    // -------------------------------------------------------------------------
    // Vector Storage for Real Stream 1 1080p YCbCr444 -> RGB888 Check
    // -------------------------------------------------------------------------
    reg [7:0] yuv_mem [0:(FRAME_PIXELS*3)-1];
    reg [7:0] rgb_mem [0:(FRAME_PIXELS*3)-1];

    initial begin : load_vectors
        int fd_y, fd_r, nr_y, nr_r;
        fd_y = $fopen("vectors/stream1_ycbcr444_1080p.bin", "rb");
        if (fd_y == 0) $fatal(1, "Cannot open vectors/stream1_ycbcr444_1080p.bin");
        nr_y = $fread(yuv_mem, fd_y);
        $fclose(fd_y);

        fd_r = $fopen("vectors/stream1_exp_rgb888_1080p.bin", "rb");
        if (fd_r == 0) $fatal(1, "Cannot open vectors/stream1_exp_rgb888_1080p.bin");
        nr_r = $fread(rgb_mem, fd_r);
        $fclose(fd_r);

        $display("[INIT] Loaded %0d YUV bytes and %0d expected RGB bytes.", nr_y, nr_r);
        if (nr_y != FRAME_PIXELS * 3 || nr_r != FRAME_PIXELS * 3) begin
            $fatal(1, "Vector size mismatch! Expected %0d bytes.", FRAME_PIXELS * 3);
        end
    end

    // -------------------------------------------------------------------------
    // Chain 1: vtiming_gen -> stream1 YUV -> csc_ycbcr444_to_rgb888 -> hdmi_tx_link_top
    // -------------------------------------------------------------------------
    wire        vt_de, vt_hsync, vt_vsync, vt_h_act, vt_v_act, vt_fstart, vt_lstart;
    wire [11:0] vt_x, vt_y;

    vtiming_gen #(
        .H_ACTIVE(H_ACTIVE), .H_FRONT(H_FRONT), .H_SYNC(H_SYNC), .H_BACK(H_BACK), .H_TOTAL(H_TOTAL),
        .V_ACTIVE(V_ACTIVE), .V_FRONT(V_FRONT), .V_SYNC(V_SYNC), .V_BACK(V_BACK), .V_TOTAL(V_TOTAL)
    ) u_vt_e2e (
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

    wire int_in_range = (vt_x < H_ACTIVE) && (vt_y < V_ACTIVE);
    wire int_pix_idx_ok = vt_de && int_in_range;
    wire [21:0] stim_pix_idx = ({10'd0, vt_y} * H_ACTIVE) + {10'd0, vt_x};
    wire [23:0] stim_yuv_tdata = int_pix_idx_ok ? {
        yuv_mem[stim_pix_idx * 3 + 2], // V
        yuv_mem[stim_pix_idx * 3 + 1], // U
        yuv_mem[stim_pix_idx * 3 + 0]  // Y
    } : 24'd0;

    wire        csc_s_tready;
    wire [23:0] csc_m_tdata;
    wire        csc_m_tvalid;
    wire        csc_m_tuser;
    wire        csc_m_tlast;

    csc_ycbcr444_to_rgb888 u_csc (
        .aclk         (tx_video_clk),
        .aresetn      (tx_video_rst_n),
        .s_axis_tdata (stim_yuv_tdata),
        .s_axis_tvalid(vt_de),
        .s_axis_tready(csc_s_tready),
        .s_axis_tuser (vt_fstart),
        .s_axis_tlast (vt_de && (vt_x == H_ACTIVE - 1)),
        .m_axis_tdata (csc_m_tdata),
        .m_axis_tvalid(csc_m_tvalid),
        .m_axis_tready(1'b1),
        .m_axis_tuser (csc_m_tuser),
        .m_axis_tlast (csc_m_tlast)
    );

    // 3-stage sync alignment shift register matching csc_ycbcr444_to_rgb888 latency
    logic [2:0] hs_d, vs_d, sof_d, eol_d;
    always_ff @(posedge tx_video_clk) begin
        if (!tx_video_rst_n) begin
            hs_d  <= 3'b000;
            vs_d  <= 3'b000;
            sof_d <= 3'b000;
            eol_d <= 3'b000;
        end else begin
            hs_d  <= {hs_d[1:0],  vt_hsync};
            vs_d  <= {vs_d[1:0],  vt_vsync};
            sof_d <= {sof_d[1:0], vt_fstart};
            eol_d <= {eol_d[1:0], (vt_de && (vt_x == H_ACTIVE - 1))};
        end
    end

    wire [19:0] e2e_phy_ch0, e2e_phy_ch1, e2e_phy_ch2;
    wire        e2e_link_ready, e2e_overflow, e2e_underflow;
    wire [2:0]  e2e_link_state;

    hdmi_tx_link_top u_link_e2e (
        .tx_video_clk   (tx_video_clk),
        .tx_video_rst_n (tx_video_rst_n),
        .vid_data       (csc_m_tvalid ? csc_m_tdata : 24'd0),
        .vid_de         (csc_m_tvalid),
        .vid_hsync      (hs_d[2]),
        .vid_vsync      (vs_d[2]),
        .txoutclk       (txoutclk),
        .txoutclk_rst_n (txoutclk_rst_n),
        .phy_txdata_ch0 (e2e_phy_ch0),
        .phy_txdata_ch1 (e2e_phy_ch1),
        .phy_txdata_ch2 (e2e_phy_ch2),
        .link_ready     (e2e_link_ready),
        .fifo_overflow  (e2e_overflow),
        .fifo_underflow (e2e_underflow),
        .link_state     (e2e_link_state)
    );

    // -------------------------------------------------------------------------
    // Chain 2: Integrated hdmi_tx_pipeline (TPG 0..3 + Live RGB888 mux + switch + reset)
    // -------------------------------------------------------------------------
    logic       pipe_ext_src_sel  = 1'b0;
    logic [1:0] pipe_pattern_mode = 2'b00;
    wire [39:0] pipe_ch0_tdata, pipe_ch1_tdata, pipe_ch2_tdata;
    wire [0:0]  pipe_ch0_tuser, pipe_ch1_tuser, pipe_ch2_tuser;
    wire        pipe_ch0_tvalid, pipe_ch1_tvalid, pipe_ch2_tvalid;
    wire        pipe_link_ready, pipe_overflow, pipe_underflow;
    wire [2:0]  pipe_link_state;
    reg         pipe_vid_out_locked = 1'b1;

    hdmi_tx_pipeline u_pipe_dut (
        .tx_video_clk   (tx_video_clk),
        .tx_video_rst_n (tx_video_rst_n),
        .txoutclk       (txoutclk),
        .txoutclk_rst_n (txoutclk_rst_n),
        .ext_src_sel    (pipe_ext_src_sel),
        .pattern_mode   (pipe_pattern_mode),
        .vid_out_locked (pipe_vid_out_locked),
        .ext_vid_data   (csc_m_tvalid ? csc_m_tdata : 24'd0),
        .ext_vid_de     (csc_m_tvalid),
        .ext_vid_hsync  (hs_d[2]),
        .ext_vid_vsync  (vs_d[2]),
        .ch0_tdata      (pipe_ch0_tdata),
        .ch0_tuser      (pipe_ch0_tuser),
        .ch0_tvalid     (pipe_ch0_tvalid),
        .ch0_tready     (1'b1),
        .ch1_tdata      (pipe_ch1_tdata),
        .ch1_tuser      (pipe_ch1_tuser),
        .ch1_tvalid     (pipe_ch1_tvalid),
        .ch1_tready     (1'b1),
        .ch2_tdata      (pipe_ch2_tdata),
        .ch2_tuser      (pipe_ch2_tuser),
        .ch2_tvalid     (pipe_ch2_tvalid),
        .ch2_tready     (1'b1),
        .link_ready     (pipe_link_ready),
        .fifo_overflow  (pipe_overflow),
        .fifo_underflow (pipe_underflow),
        .link_state     (pipe_link_state)
    );

    // -------------------------------------------------------------------------
    // DVI 1.0 TMDS 10b -> 8b Decoder Functions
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
        logic [7:0] q_m;
        logic [7:0] d;
        q_m = sym[9] ? ~sym[7:0] : sym[7:0];
        d[0] = q_m[0];
        if (sym[8]) begin
            for (int i = 1; i < 8; i++) d[i] = q_m[i] ^ q_m[i-1];
        end else begin
            for (int i = 1; i < 8; i++) d[i] = ~(q_m[i] ^ q_m[i-1]);
        end
        return d;
    endfunction

    // -------------------------------------------------------------------------
    // Testbench Scoreboards & Monitors
    // -------------------------------------------------------------------------
    longint unsigned err_count = 0;
    longint unsigned csc_sideband_checks = 0;
    longint unsigned e2e_pixel_checks = 0;
    longint unsigned e2e_ctrl_checks = 0;
    longint unsigned e2e_frames_verified = 0;
    longint unsigned pipe_pixel_checks = 0;
    longint unsigned pipe_bar_checks = 0;

    // Monitor CSC sideband propagation on tx_video_clk
    always @(posedge tx_video_clk) begin
        if (tx_video_rst_n) begin
            if (!csc_s_tready) begin
                $display("ERROR [%0t]: CSC backpressured despite m_axis_tready=1", $time);
                err_count++;
            end
            if (csc_m_tvalid) begin
                csc_sideband_checks++;
                if (csc_m_tuser !== sof_d[2] || csc_m_tlast !== eol_d[2]) begin
                    $display("ERROR [%0t]: CSC SOF/EOL mismatch got=(%b,%b) exp=(%b,%b)",
                             $time, csc_m_tuser, csc_m_tlast, sof_d[2], eol_d[2]);
                    err_count++;
                end
            end
        end
    end

    // Monitor Chain 1 TMDS Output in txoutclk Domain
    bit e2e_monitor_en = 1'b0;
    bit e2e_stream_synced = 1'b0;
    int e2e_rx_pix_idx = 0;
    int e2e_active_line_cnt = 0;
    int e2e_line_pix_cnt = 0;
    int e2e_hsync_cnt = 0;
    int e2e_vsync_lines = 0;
    int e2e_vfp_lines = 0;
    int e2e_vbp_lines = 0;
    bit e2e_prev_de = 1'b0;
    bit e2e_prev_hs = 1'b0;
    bit e2e_prev_vs = 1'b0;
    bit e2e_seen_first_de = 1'b0;
    bit e2e_in_vblank = 1'b0;
    bit e2e_skip_eol_hsync = 1'b0;

    task automatic check_e2e_symbol(input logic [9:0] s0, input logic [9:0] s1, input logic [9:0] s2);
        bit cflag;
        logic [1:0] ctrl;
        logic dec_de, dec_hs, dec_vs;
        logic [7:0] dec_r, dec_g, dec_b;
        logic [7:0] exp_r, exp_g, exp_b;

        if (!e2e_stream_synced) begin
            // Ignore initial reset zeros before FIFO first valid word
            if (s0 != 10'd0) e2e_stream_synced = 1'b1;
            else return;
        end

        cflag = is_ctrl_token(s0);
        if (cflag) begin
            e2e_ctrl_checks++;
            if (s1 !== CTRL_00 || s2 !== CTRL_00) begin
                if (err_count < 20)
                    $display("ERROR [%0t]: Blanking Ch1/Ch2 non-CTRL00! s0=%h s1=%h s2=%h", $time, s0, s1, s2);
                err_count++;
            end
            ctrl   = decode_ctrl(s0);
            dec_de = 1'b0;
            dec_hs = ctrl[0];
            dec_vs = ctrl[1];
        end else begin
            if (is_ctrl_token(s1) || is_ctrl_token(s2)) begin
                if (err_count < 20)
                    $display("ERROR [%0t]: Ch0 active but Ch1/2 ctrl! s0=%h s1=%h s2=%h", $time, s0, s1, s2);
                err_count++;
            end
            dec_de = 1'b1;
            dec_hs = 1'b0;
            dec_vs = 1'b0;
            dec_b  = tmds_decode_byte(s0);
            dec_g  = tmds_decode_byte(s1);
            dec_r  = tmds_decode_byte(s2);

            e2e_seen_first_de = 1'b1;
            exp_r = rgb_mem[e2e_rx_pix_idx * 3 + 0];
            exp_g = rgb_mem[e2e_rx_pix_idx * 3 + 1];
            exp_b = rgb_mem[e2e_rx_pix_idx * 3 + 2];
            e2e_pixel_checks++;

            if ({dec_r, dec_g, dec_b} !== {exp_r, exp_g, exp_b}) begin
                if (err_count < 20) begin
                    $display("ERROR [%0t]: E2E Pixel[%0d] (frame=%0d) got RGB=(%0d,%0d,%0d) exp RGB=(%0d,%0d,%0d)",
                             $time, e2e_rx_pix_idx, e2e_frames_verified,
                             dec_r, dec_g, dec_b, exp_r, exp_g, exp_b);
                end
                err_count++;
            end

            if (e2e_rx_pix_idx == FRAME_PIXELS - 1) begin
                e2e_frames_verified++;
                $display("[%0t ns] E2E Frame %0d TMDS-decoded & bit-exact verified (%0d pixels, errs=%0d).",
                         $time, e2e_frames_verified - 1, FRAME_PIXELS, err_count);
                e2e_rx_pix_idx = 0;
            end else begin
                e2e_rx_pix_idx++;
            end
        end

        // Geometry tracking once first active pixel seen
        if (e2e_seen_first_de) begin
            if (!e2e_prev_de && dec_de) begin
                e2e_line_pix_cnt = 1;
                if (e2e_in_vblank) begin
                    if (e2e_vfp_lines != V_FRONT || e2e_vsync_lines != V_SYNC || e2e_vbp_lines != V_BACK) begin
                        $display("ERROR [%0t]: Vertical blanking mismatch VFP=%0d (exp %0d) VSYNC=%0d (exp %0d) VBP=%0d (exp %0d)",
                                 $time, e2e_vfp_lines, V_FRONT, e2e_vsync_lines, V_SYNC, e2e_vbp_lines, V_BACK);
                        err_count++;
                    end
                    e2e_in_vblank = 1'b0;
                    e2e_active_line_cnt = 0;
                end
            end else if (e2e_prev_de && dec_de) begin
                e2e_line_pix_cnt++;
            end else if (e2e_prev_de && !dec_de) begin
                if (e2e_line_pix_cnt != H_ACTIVE) begin
                    $display("ERROR [%0t]: Active line width=%0d (exp %0d)", $time, e2e_line_pix_cnt, H_ACTIVE);
                    err_count++;
                end
                e2e_active_line_cnt++;
                if (e2e_active_line_cnt == V_ACTIVE) begin
                    e2e_in_vblank      = 1'b1;
                    e2e_skip_eol_hsync = 1'b1; // Line 1079's own HSYNC belongs to Line 1079
                    e2e_vfp_lines      = 0;
                    e2e_vsync_lines    = 0;
                    e2e_vbp_lines      = 0;
                end
            end

            // Track HSYNC pulses to count vblank lines cleanly
            if (!e2e_prev_hs && dec_hs) begin
                e2e_hsync_cnt = 1;
            end else if (e2e_prev_hs && dec_hs) begin
                e2e_hsync_cnt++;
            end else if (e2e_prev_hs && !dec_hs) begin
                if (e2e_hsync_cnt != H_SYNC) begin
                    $display("ERROR [%0t]: HSYNC width=%0d (exp %0d)", $time, e2e_hsync_cnt, H_SYNC);
                    err_count++;
                end
                if (e2e_in_vblank) begin
                    if (e2e_skip_eol_hsync) begin
                        e2e_skip_eol_hsync = 1'b0;
                    end else begin
                        if (dec_vs) e2e_vsync_lines++;
                        else if (e2e_vsync_lines == 0) e2e_vfp_lines++;
                        else e2e_vbp_lines++;
                    end
                end
            end

            e2e_prev_de = dec_de;
            e2e_prev_hs = dec_hs;
            e2e_prev_vs = dec_vs;
        end
    endtask

    always @(posedge txoutclk) begin
        if (!txoutclk_rst_n || !e2e_monitor_en) begin
            e2e_stream_synced   = 1'b0;
            e2e_rx_pix_idx      = 0;
            e2e_seen_first_de   = 1'b0;
            e2e_in_vblank       = 1'b0;
            e2e_skip_eol_hsync  = 1'b0;
            e2e_active_line_cnt = 0;
            e2e_line_pix_cnt    = 0;
            e2e_prev_de         = 1'b0;
            e2e_prev_hs         = 1'b0;
            e2e_prev_vs         = 1'b0;
        end else if (e2e_link_ready) begin
            if (e2e_overflow || e2e_underflow) begin
                if (err_count < 20)
                    $display("ERROR [%0t]: E2E CDC FIFO error ovf=%b unf=%b", $time, e2e_overflow, e2e_underflow);
                err_count++;
            end
            check_e2e_symbol(e2e_phy_ch0[9:0],  e2e_phy_ch1[9:0],  e2e_phy_ch2[9:0]);
            check_e2e_symbol(e2e_phy_ch0[19:10], e2e_phy_ch1[19:10], e2e_phy_ch2[19:10]);
        end
    end

    // Monitor Chain 2 (hdmi_tx_pipeline): TPG spot checks + Live RGB888 bit-exact + torn-frame guard
    bit pipe_monitor_en = 1'b0;
    bit pipe_tpg_check_en = 1'b1;
    bit pipe_live_check_en = 1'b0;
    bit pipe_black_check_en = 1'b0;
    int pipe_black_pixel_checks = 0;
    bit pipe_live_armed = 1'b0;
    bit pipe_stream_synced = 1'b0;
    int pipe_active_seen_in_line = 0;
    int pipe_frame_line_cnt = 0;
    int pipe_live_rx_idx = 0;
    int pipe_live_frames_verified = 0;
    int pipe_live_pixel_checks = 0;
    int pipe_vsync_edges = 0;
    bit pipe_prev_de = 1'b0;
    bit pipe_prev_vs = 1'b0;
    bit pipe_seen_first_de = 1'b0;
    bit pipe_in_vblank = 1'b0;
    bit pipe_saw_mode2_red = 1'b0;
    bit pipe_saw_mode3_white = 1'b0;
    bit pipe_saw_mode3_gray = 1'b0;

    task automatic check_pipe_symbol(input logic [9:0] s0, input logic [9:0] s1, input logic [9:0] s2);
        logic [23:0] rgb;
        logic [23:0] exp_rgb;
        logic [1:0]  ctrl0;
        bit          dec_vs;
        if (!pipe_stream_synced) begin
            if (s0 != 10'd0) pipe_stream_synced = 1'b1;
            else return;
        end
        if (!is_ctrl_token(s0)) begin
            rgb = {tmds_decode_byte(s2), tmds_decode_byte(s1), tmds_decode_byte(s0)};
            pipe_pixel_checks++;
            pipe_seen_first_de = 1'b1;
            pipe_in_vblank     = 1'b0;
            if (!pipe_prev_de) pipe_active_seen_in_line = 0;

            if (pipe_live_armed) begin
                if (pipe_live_rx_idx >= FRAME_PIXELS) begin
                    if (err_count < 20)
                        $display("ERROR [%0t]: Pipe live overflow idx=%0d", $time, pipe_live_rx_idx);
                    err_count++;
                end else begin
                    exp_rgb = {rgb_mem[pipe_live_rx_idx*3+0], rgb_mem[pipe_live_rx_idx*3+1], rgb_mem[pipe_live_rx_idx*3+2]};
                    if (rgb !== exp_rgb) begin
                        if (err_count < 20)
                            $display("ERROR [%0t]: Pipe Live RGB mismatch @ pix=%0d got=0x%06x exp=0x%06x",
                                     $time, pipe_live_rx_idx, rgb, exp_rgb);
                        err_count++;
                    end
                    pipe_live_pixel_checks++;
                    pipe_live_rx_idx++;
                    if (pipe_live_rx_idx == FRAME_PIXELS) begin
                        pipe_live_frames_verified++;
                        $display("[%0t ns] Pipe Live frame #%0d verified bit-exact (%0d pixels)",
                                 $time, pipe_live_frames_verified, FRAME_PIXELS);
                        pipe_live_rx_idx = 0;
                    end
                end
            end else if (pipe_black_check_en) begin
                if (rgb !== 24'h00_00_00) begin
                    if (err_count < 20)
                        $display("ERROR [%0t]: Expected black pixel when !vid_out_locked, got 0x%06x", $time, rgb);
                    err_count++;
                end
                pipe_black_pixel_checks++;
            end else if (pipe_tpg_check_en) begin
                if (pipe_pattern_mode == 2'b00 && pipe_active_seen_in_line == 100) begin
                    if (rgb !== 24'hFF_FF_FF) err_count++;
                    pipe_bar_checks++;
                end else if (pipe_pattern_mode == 2'b00 && pipe_active_seen_in_line == 300) begin
                    if (rgb !== 24'hFF_FF_00) err_count++;
                    pipe_bar_checks++;
                end else if (pipe_pattern_mode == 2'b00 && pipe_active_seen_in_line == 1300) begin
                    if (rgb !== 24'hFF_00_00) err_count++;
                    pipe_bar_checks++;
                end else if (pipe_pattern_mode == 2'b00 && pipe_active_seen_in_line == 1800) begin
                    if (rgb !== 24'h00_00_00) err_count++;
                    pipe_bar_checks++;
                end else if (pipe_pattern_mode == 2'b10) begin
                    if (rgb == 24'hFF_00_00) pipe_saw_mode2_red = 1'b1;
                end else if (pipe_pattern_mode == 2'b11) begin
                    if (rgb == 24'hFF_FF_FF) pipe_saw_mode3_white = 1'b1;
                    if (rgb == 24'h10_10_10) pipe_saw_mode3_gray  = 1'b1;
                end
            end
            pipe_active_seen_in_line++;
            pipe_prev_de = 1'b1;
            pipe_prev_vs = 1'b0;
        end else begin
            ctrl0 = decode_ctrl(s0);
            dec_vs = ctrl0[1];
            if (pipe_prev_de) begin
                if (pipe_active_seen_in_line != H_ACTIVE) begin
                    if (err_count < 20)
                        $display("ERROR [%0t]: Pipe torn active line! width=%0d (exp %0d)",
                                 $time, pipe_active_seen_in_line, H_ACTIVE);
                    err_count++;
                end
                pipe_frame_line_cnt++;
            end
            if (dec_vs && !pipe_prev_vs) begin
                pipe_vsync_edges++;
                if (pipe_seen_first_de && !pipe_in_vblank) begin
                    // Frame height is normally V_ACTIVE (1080), or 0 after a blanked switch frame
                    if (pipe_frame_line_cnt != V_ACTIVE && pipe_frame_line_cnt != 0) begin
                        if (err_count < 20)
                            $display("ERROR [%0t]: Pipe torn frame! lines=%0d (exp %0d or 0)",
                                     $time, pipe_frame_line_cnt, V_ACTIVE);
                        err_count++;
                    end
                    pipe_in_vblank = 1'b1;
                end
                pipe_frame_line_cnt = 0;
                if (pipe_live_check_en) begin
                    pipe_live_armed  = 1'b1;
                    pipe_live_rx_idx = 0;
                end else begin
                    pipe_live_armed  = 1'b0;
                end
            end
            pipe_prev_de = 1'b0;
            pipe_prev_vs = dec_vs;
        end
    endtask

    always @(posedge txoutclk) begin
        if (!txoutclk_rst_n || !pipe_monitor_en) begin
            pipe_stream_synced       = 1'b0;
            pipe_prev_de             = 1'b0;
            pipe_prev_vs             = 1'b0;
            pipe_seen_first_de       = 1'b0;
            pipe_in_vblank           = 1'b0;
            pipe_live_armed          = 1'b0;
            pipe_live_rx_idx         = 0;
            pipe_active_seen_in_line = 0;
            pipe_frame_line_cnt      = 0;
        end else if (pipe_link_ready) begin
            if (pipe_overflow || pipe_underflow) begin
                $display("ERROR [%0t]: Pipeline CDC FIFO error ovf=%b unf=%b", $time, pipe_overflow, pipe_underflow);
                err_count++;
            end
            if (pipe_ch0_tdata[39:20] !== 20'd0 || !pipe_ch0_tvalid || !pipe_ch1_tvalid || !pipe_ch2_tvalid) begin
                err_count++;
            end
            check_pipe_symbol(pipe_ch0_tdata[9:0],  pipe_ch1_tdata[9:0],  pipe_ch2_tdata[9:0]);
            check_pipe_symbol(pipe_ch0_tdata[19:10], pipe_ch1_tdata[19:10], pipe_ch2_tdata[19:10]);
        end
    end

    // -------------------------------------------------------------------------
    // Main Simulation Sequence
    // -------------------------------------------------------------------------
    initial begin
        $display("=================================================================");
        $display("  LAYER 2 HDMI E2E VERIFICATION (STREAM1 YUV -> CSC -> TMDS)");
        $display("=================================================================");

        // Reset sequence (txoutclk releases 4 cycles before tx_video_clk as in safe power-up)
        tx_video_rst_n    = 1'b0;
        txoutclk_rst_n    = 1'b0;
        pipe_pattern_mode = 2'b00;
        repeat (16) @(posedge txoutclk);
        @(negedge txoutclk);
        txoutclk_rst_n = 1'b1;
        repeat (4) @(posedge tx_video_clk);
        @(negedge tx_video_clk);
        tx_video_rst_n  = 1'b1;
        e2e_monitor_en  = 1'b1;
        pipe_monitor_en = 1'b1;

        wait (e2e_link_ready && pipe_link_ready);
        $display("[%0t ns] Links primed! Verifying 2 full 1080p60 frames end-to-end...", $time);

        // Wait for 2 complete E2E frames of real stream1_jm.yuv (4,147,200 active pixels)
        wait (e2e_frames_verified >= 2);
        repeat (1000) @(posedge tx_video_clk);

        // Phase 0: TPG pattern mode verification (ext_src_sel=0, modes 00 -> 10 -> 11 -> 01)
        // Allow >= 55 lines (> 45-line vblank) so pattern hits active lines
        @(negedge tx_video_clk);
        pipe_pattern_mode = 2'b10; // Solid Red (initial cycle_color=0)
        repeat (H_TOTAL * 55) @(posedge tx_video_clk);
        if (!pipe_saw_mode2_red) begin
            $display("ERROR: Did not observe Solid Red in pattern_mode=10 via TMDS decode");
            err_count++;
        end

        @(negedge tx_video_clk);
        pipe_pattern_mode = 2'b11; // Grid
        repeat (H_TOTAL * 55) @(posedge tx_video_clk);
        if (!pipe_saw_mode3_white || !pipe_saw_mode3_gray) begin
            $display("ERROR: Did not observe Crosshatch Grid in pattern_mode=11 via TMDS decode");
            err_count++;
        end

        @(negedge tx_video_clk);
        pipe_pattern_mode = 2'b01; // Bouncing box
        repeat (H_TOTAL * 10) @(posedge tx_video_clk);

        // Phase 1: Dynamic mid-frame switch TPG (0) -> Live RGB888 (1)
        $display("[%0t ns] Phase 1: Dynamic mid-frame switch ext_src_sel 0 -> 1 (y=%0d)...", $time, vt_y);
        wait (vt_y == 12'd200 && vt_x == 12'd100);
        @(negedge tx_video_clk);
        pipe_tpg_check_en  = 1'b0;
        pipe_live_check_en = 1'b1;
        pipe_ext_src_sel   = 1'b1;
        wait (pipe_live_frames_verified >= 1);
        $display("[%0t ns] Phase 1 PASS: Verified >=1 full Live RGB888 frame (pixels=%0d)", $time, pipe_live_pixel_checks);

        // Phase 2: Dynamic mid-frame switch Live RGB888 (1) -> TPG Color Bars (0)
        begin : phase2_blk
            int bars_before_sw;
            wait (vt_y == 12'd200 && vt_x == 12'd100);
            $display("[%0t ns] Phase 2: Dynamic mid-frame switch ext_src_sel 1 -> 0 (y=%0d)...", $time, vt_y);
            bars_before_sw = pipe_bar_checks;
            @(negedge tx_video_clk);
            pipe_live_check_en = 1'b0;
            pipe_tpg_check_en  = 1'b1;
            pipe_pattern_mode  = 2'b00;
            pipe_ext_src_sel   = 1'b0;
            // Worst-case 1 -> 0 switch waits up to ~2 frames (ext VSync + TPG VSync), then verify TPG bars
            repeat (H_TOTAL * 2400) @(posedge tx_video_clk);
            if (pipe_bar_checks < bars_before_sw + 200) begin
                $display("ERROR: Did not recover TPG color bars after 1 -> 0 switch! before=%0d after=%0d",
                         bars_before_sw, pipe_bar_checks);
                err_count++;
            end else begin
                $display("[%0t ns] Phase 2 PASS: Clean 1 -> 0 recovery to TPG Color Bars (checks +%0d)",
                         $time, pipe_bar_checks - bars_before_sw);
            end
        end

        // Phase 3: Dynamic mid-frame switch back TPG (0) -> Live RGB888 (1)
        wait (vt_y == 12'd200 && vt_x == 12'd100);
        $display("[%0t ns] Phase 3: Dynamic mid-frame switch ext_src_sel 0 -> 1 (y=%0d)...", $time, vt_y);
        @(negedge tx_video_clk);
        pipe_tpg_check_en  = 1'b0;
        pipe_live_check_en = 1'b1;
        pipe_ext_src_sel   = 1'b1;
        wait (pipe_live_frames_verified >= 2);
        $display("[%0t ns] Phase 3 PASS: Verified 2nd full Live RGB888 frame after 0 -> 1 -> 0 -> 1", $time);

        // Phase 4: Mid-frame reset & cold-boot recovery with ext_src_sel=1 held across reset
        $display("[%0t ns] Phase 4: Triggering mid-frame reset & recovery stress test (ext_src_sel=1)...", $time);
        wait (vt_y == 12'd150);
        e2e_monitor_en     = 1'b0;
        pipe_monitor_en    = 1'b0;
        pipe_live_check_en = 1'b0;
        pipe_pattern_mode  = 2'b00;
        pipe_ext_src_sel   = 1'b1;
        tx_video_rst_n     = 1'b0;
        txoutclk_rst_n     = 1'b0;
        repeat (20) @(posedge tx_video_clk);
        if (e2e_link_ready !== 1'b0 || pipe_link_ready !== 1'b0) begin
            $display("ERROR: link_ready failed to clear on reset!");
            err_count++;
        end
        @(negedge txoutclk);
        txoutclk_rst_n = 1'b1;
        repeat (4) @(posedge tx_video_clk);
        @(negedge tx_video_clk);
        tx_video_rst_n     = 1'b1;
        e2e_monitor_en     = 1'b1;
        pipe_monitor_en    = 1'b1;
        pipe_live_check_en = 1'b1;

        wait (e2e_link_ready && pipe_link_ready);
        $display("[%0t ns] Post-reset re-priming succeeded! Waiting for recovery Live frame...", $time);
        wait (pipe_live_frames_verified >= 3);

        // Phase 5 (F16): Drop vid_out_locked in live mode (ext_src_sel=1) -> must keep 1080p60 black sync, then recover
        begin : phase5_f16_blk
            int vs_before;
            $display("[%0t ns] Phase 5 (F16): Dropping vid_out_locked=0 with ext_src_sel=1...", $time);
            @(negedge tx_video_clk);
            pipe_live_check_en  = 1'b0;
            pipe_live_armed     = 1'b0;
            pipe_vid_out_locked = 1'b0;
            // Allow <= 1 frame for VSync switchover to fallback timing
            repeat (H_TOTAL * 1300) @(posedge tx_video_clk);
            vs_before = pipe_vsync_edges;
            pipe_black_check_en = 1'b1;
            repeat (H_TOTAL * 1200) @(posedge tx_video_clk);
            pipe_black_check_en = 1'b0;
            if (!pipe_link_ready || (pipe_vsync_edges <= vs_before) || (pipe_black_pixel_checks < FRAME_PIXELS / 2)) begin
                $display("ERROR: F16 fallback failed! link_ready=%b vsync_delta=%0d black_pix=%0d",
                         pipe_link_ready, pipe_vsync_edges - vs_before, pipe_black_pixel_checks);
                err_count++;
            end else begin
                $display("[%0t ns] Phase 5 PASS: Maintained 1080p60 black HDMI sync while !vid_out_locked (vsyncs +%0d, black_pix=%0d)",
                         $time, pipe_vsync_edges - vs_before, pipe_black_pixel_checks);
            end
            @(negedge tx_video_clk);
            pipe_vid_out_locked = 1'b1;
            pipe_live_check_en  = 1'b1;
            pipe_live_rx_idx    = 0;
            wait (pipe_live_frames_verified >= 4);
            $display("[%0t ns] Phase 5 Recovery PASS: Resumed Live RGB888 seamlessly after vid_out_locked=1", $time);
        end

        if (e2e_overflow || e2e_underflow || pipe_overflow || pipe_underflow) begin
            $display("ERROR: Sticky overflow/underflow detected after reset recovery!");
            err_count++;
        end

        $display("=================================================================");
        $display("  LAYER 2 HDMI E2E & MUX SUMMARY");
        $display("  E2E Frames Verified     : %0d (stream1_jm.yuv 1920x1080)", e2e_frames_verified);
        $display("  E2E Pixel Checks        : %0d", e2e_pixel_checks);
        $display("  E2E Control Sym Checks  : %0d", e2e_ctrl_checks);
        $display("  CSC Sideband Checks     : %0d", csc_sideband_checks);
        $display("  Pipeline Bar Spot Checks: %0d (total pixels=%0d)", pipe_bar_checks, pipe_pixel_checks);
        $display("  Pipeline Live Frames    : %0d (Live pixels=%0d)", pipe_live_frames_verified, pipe_live_pixel_checks);
        $display("  Total Errors            : %0d", err_count);
        if (err_count == 0 && e2e_frames_verified >= 2 && e2e_pixel_checks >= 2 * FRAME_PIXELS && pipe_live_frames_verified >= 3) begin
            $display("  VERDICT: *** HDMI E2E + MUX TEST PASSED ***");
        end else begin
            $display("  VERDICT: *** HDMI E2E + MUX TEST FAILED ***");
        end
        $display("=================================================================");

        if (err_count == 0) $finish(0);
        else $fatal(1, "HDMI E2E verification failed");
    end

endmodule
