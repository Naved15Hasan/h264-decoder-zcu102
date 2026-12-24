`timescale 1ns/1ps
module P2_tb;
    reg clk_core = 0;
    reg clk_pixel = 0;
    reg clk_mem = 0;
    reg sys_rst_n = 0;
    reg aresetn_core = 0;
    reg aresetn_pixel = 0;
    reg aresetn_mem = 0;

    always #2.772 clk_core = ~clk_core; // 180.339 MHz
    always #3.366 clk_pixel = ~clk_pixel; // 148.515 MHz
    always #1.666 clk_mem = ~clk_mem; // 300.12 MHz

    wire [63:0] m_axi_deblock_awaddr, m_axi_mc_araddr, m_axi_disp_araddr;
    wire [7:0] m_axi_deblock_awlen, m_axi_mc_arlen, m_axi_disp_arlen;
    wire [2:0] m_axi_deblock_awsize, m_axi_mc_arsize, m_axi_disp_arsize;
    wire [1:0] m_axi_deblock_awburst, m_axi_mc_arburst, m_axi_disp_arburst;
    wire m_axi_deblock_awvalid, m_axi_mc_arvalid, m_axi_disp_arvalid;
    wire m_axi_deblock_awready, m_axi_mc_arready, m_axi_disp_arready;

    wire [127:0] m_axi_deblock_wdata;
    wire [15:0] m_axi_deblock_wstrb;
    wire m_axi_deblock_wlast, m_axi_deblock_wvalid, m_axi_deblock_wready;

    wire [1:0] m_axi_deblock_bresp;
    wire m_axi_deblock_bvalid, m_axi_deblock_bready;

    wire [255:0] m_axi_mc_rdata;
    wire [127:0] m_axi_disp_rdata;
    wire [1:0] m_axi_mc_rresp, m_axi_disp_rresp;
    wire m_axi_mc_rlast, m_axi_mc_rvalid, m_axi_mc_rready;
    wire m_axi_disp_rlast, m_axi_disp_rvalid, m_axi_disp_rready;

    reg [7:0] s_axis_bitstream_tdata = 0;
    reg s_axis_bitstream_tvalid = 0;
    wire s_axis_bitstream_tready;
    reg s_axis_bitstream_tlast = 0;

    wire [23:0] m_axis_video_tdata;
    wire m_axis_video_tvalid, m_axis_video_tready, m_axis_video_tuser, m_axis_video_tlast;
    assign m_axis_video_tready = 1;

    reg vtc_vsync = 0;

    // Realistic multi-port DDR4 memory model with QoS (Display QoS 15 > MC QoS 8)
    axi4_mem u_mem (
        .clk(clk_core),
        .rst_n(aresetn_core),

        // Port 0: Deblock Write-Back Interface (AW, W, B) - 128-bit, QoS 0
        .s_axi_wb_awaddr(m_axi_deblock_awaddr),
        .s_axi_wb_awlen(m_axi_deblock_awlen),
        .s_axi_wb_awsize(m_axi_deblock_awsize),
        .s_axi_wb_awburst(m_axi_deblock_awburst),
        .s_axi_wb_awid(16'd0),
        .s_axi_wb_awvalid(m_axi_deblock_awvalid),
        .s_axi_wb_awready(m_axi_deblock_awready),

        .s_axi_wb_wdata(m_axi_deblock_wdata),
        .s_axi_wb_wstrb(m_axi_deblock_wstrb),
        .s_axi_wb_wlast(m_axi_deblock_wlast),
        .s_axi_wb_wvalid(m_axi_deblock_wvalid),
        .s_axi_wb_wready(m_axi_deblock_wready),

        .s_axi_wb_bid(),
        .s_axi_wb_bresp(m_axi_deblock_bresp),
        .s_axi_wb_bvalid(m_axi_deblock_bvalid),
        .s_axi_wb_bready(m_axi_deblock_bready),

        // Port 1: Motion Compensation Reference Read Interface (AR, R) - 256-bit, QoS 8
        .s_axi_mc_araddr(m_axi_mc_araddr),
        .s_axi_mc_arlen(m_axi_mc_arlen),
        .s_axi_mc_arsize(m_axi_mc_arsize),
        .s_axi_mc_arburst(m_axi_mc_arburst),
        .s_axi_mc_arid(16'd0),
        .s_axi_mc_arvalid(m_axi_mc_arvalid),
        .s_axi_mc_arready(m_axi_mc_arready),

        .s_axi_mc_rdata(m_axi_mc_rdata),
        .s_axi_mc_rresp(m_axi_mc_rresp),
        .s_axi_mc_rlast(m_axi_mc_rlast),
        .s_axi_mc_rvalid(m_axi_mc_rvalid),
        .s_axi_mc_rready(m_axi_mc_rready),

        // Port 2: Display Raster Read Interface (AR, R) - 128-bit, QoS 15 (Highest)
        .s_axi_disp_araddr(m_axi_disp_araddr),
        .s_axi_disp_arlen(m_axi_disp_arlen),
        .s_axi_disp_arsize(m_axi_disp_arsize),
        .s_axi_disp_arburst(m_axi_disp_arburst),
        .s_axi_disp_arid(16'd0),
        .s_axi_disp_arvalid(m_axi_disp_arvalid),
        .s_axi_disp_arready(m_axi_disp_arready),

        .s_axi_disp_rdata(m_axi_disp_rdata),
        .s_axi_disp_rresp(m_axi_disp_rresp),
        .s_axi_disp_rlast(m_axi_disp_rlast),
        .s_axi_disp_rvalid(m_axi_disp_rvalid),
        .s_axi_disp_rready(m_axi_disp_rready)
    );

    h264_decoder_top u_dut (
        .clk_core(clk_core), .clk_mem(clk_mem),
        .aresetn_core(aresetn_core), .aresetn_mem(aresetn_mem),
        .ddr4_base_addr_offset(64'd0),
        .s_axis_bitstream_tdata(s_axis_bitstream_tdata), .s_axis_bitstream_tvalid(s_axis_bitstream_tvalid), .s_axis_bitstream_tready(s_axis_bitstream_tready), .s_axis_bitstream_tlast(s_axis_bitstream_tlast),
        .m_axi_deblock_awaddr(m_axi_deblock_awaddr), .m_axi_deblock_awlen(m_axi_deblock_awlen), .m_axi_deblock_awsize(m_axi_deblock_awsize), .m_axi_deblock_awburst(m_axi_deblock_awburst), .m_axi_deblock_awvalid(m_axi_deblock_awvalid), .m_axi_deblock_awready(m_axi_deblock_awready),
        .m_axi_deblock_wdata(m_axi_deblock_wdata), .m_axi_deblock_wstrb(m_axi_deblock_wstrb), .m_axi_deblock_wlast(m_axi_deblock_wlast), .m_axi_deblock_wvalid(m_axi_deblock_wvalid), .m_axi_deblock_wready(m_axi_deblock_wready),
        .m_axi_deblock_bresp(m_axi_deblock_bresp), .m_axi_deblock_bvalid(m_axi_deblock_bvalid), .m_axi_deblock_bready(m_axi_deblock_bready),
        .m_axi_mc_araddr(m_axi_mc_araddr), .m_axi_mc_arlen(m_axi_mc_arlen), .m_axi_mc_arsize(m_axi_mc_arsize), .m_axi_mc_arburst(m_axi_mc_arburst), .m_axi_mc_arvalid(m_axi_mc_arvalid), .m_axi_mc_arready(m_axi_mc_arready),
        .m_axi_mc_rdata(m_axi_mc_rdata), .m_axi_mc_rresp(m_axi_mc_rresp), .m_axi_mc_rlast(m_axi_mc_rlast), .m_axi_mc_rvalid(m_axi_mc_rvalid), .m_axi_mc_rready(m_axi_mc_rready),
        .m_axi_disp_araddr(m_axi_disp_araddr), .m_axi_disp_arlen(m_axi_disp_arlen), .m_axi_disp_arsize(m_axi_disp_arsize), .m_axi_disp_arburst(m_axi_disp_arburst), .m_axi_disp_arvalid(m_axi_disp_arvalid), .m_axi_disp_arready(m_axi_disp_arready),
        .m_axi_disp_rdata(m_axi_disp_rdata), .m_axi_disp_rresp(m_axi_disp_rresp), .m_axi_disp_rlast(m_axi_disp_rlast), .m_axi_disp_rvalid(m_axi_disp_rvalid), .m_axi_disp_rready(m_axi_disp_rready),
        .m_axis_video_tdata(m_axis_video_tdata), .m_axis_video_tvalid(m_axis_video_tvalid), .m_axis_video_tready(m_axis_video_tready), .m_axis_video_tuser(m_axis_video_tuser), .m_axis_video_tlast(m_axis_video_tlast),
        .vtc_vsync(vtc_vsync),
        .s_axi_diag_awaddr(6'd0), .s_axi_diag_awvalid(1'b0), .s_axi_diag_wdata(32'd0), .s_axi_diag_wstrb(4'd0), .s_axi_diag_wvalid(1'b0), .s_axi_diag_bready(1'b1),
        .s_axi_diag_araddr(6'd0), .s_axi_diag_arvalid(1'b0), .s_axi_diag_rready(1'b1)
    );

    integer fd, status;
    integer byte_count = 0;
    reg [7:0] byte_read;
    reg [2047:0] bitstream_path;
    reg [2047:0] prof_path;
    reg [2047:0] yuv_out_path;
    integer prof_fd = 0;
    integer yuv_out_fd = 0;
    integer target_frames = 1;
    integer completed_frames = 0;
    reg cavlc_done_latched = 0;
    reg deblock_done_latched = 0;
    reg frame_dump_req = 0;
    integer deblock_mb_count = 0;
    integer idle_cycles = 0;
    integer last_deblock_count = 0;
    integer fifo2_idle = 0;
    integer mem_idle = 0;

    // Non-intrusive Stage 1 / Stage 5 cycle profiling counters
    reg        prof_active = 0;
    integer    prof_total_cyc = 0;
    integer    prof_mb_cyc = 0;
    integer    prof_cavlc_cyc = 0, prof_cavlc_stall_cyc = 0;
    integer    prof_iqit_cyc = 0;
    integer    prof_intra_cyc = 0;
    integer    prof_mc_cyc = 0;
    integer    prof_recon_cyc = 0;
    integer    prof_deblock_stall_cyc = 0;
    integer    prof_dpb_stall_cyc = 0;
    integer    prof_mc_axi_cyc = 0, prof_wb_axi_cyc = 0, prof_disp_axi_cyc = 0;
    integer    prof_fifo1_full_cyc = 0, prof_fifo2_full_cyc = 0;
    integer    mb_cavlc_d = 0, mb_iqit_d = 0, mb_intra_d = 0, mb_mc_d = 0, mb_recon_d = 0, mb_deb_d = 0, mb_wb_d = 0, mb_mcaxi_d = 0;

    always @(posedge clk_core) begin
        if (aresetn_core && (s_axis_bitstream_tvalid || prof_active) && !deblock_done_latched) begin
            prof_active    <= 1'b1;
            prof_total_cyc <= prof_total_cyc + 1;
            prof_mb_cyc    <= u_dut.mb_commit_pulse ? 0 : (prof_mb_cyc + 1);
            if (!u_dut.cavlc_idle)                                       begin prof_cavlc_cyc <= prof_cavlc_cyc + 1; mb_cavlc_d <= mb_cavlc_d + 1; end
            if (u_dut.cavlc_out_tvalid && !u_dut.iqit_in_stream_tready)  prof_cavlc_stall_cyc <= prof_cavlc_stall_cyc + 1;
            if (!u_dut.iqit_idle)                                        begin prof_iqit_cyc <= prof_iqit_cyc + 1; mb_iqit_d <= mb_iqit_d + 1; end
            if (!u_dut.intra_idle)                                       begin prof_intra_cyc <= prof_intra_cyc + 1; mb_intra_d <= mb_intra_d + 1; end
            if (!u_dut.mc_idle)                                          begin prof_mc_cyc <= prof_mc_cyc + 1; mb_mc_d <= mb_mc_d + 1; end
            if (!u_dut.recon_idle)                                       begin prof_recon_cyc <= prof_recon_cyc + 1; mb_recon_d <= mb_recon_d + 1; end
            if (u_dut.fifo1_m_axis_tvalid && !u_dut.deblock_recon_in_tready) begin prof_deblock_stall_cyc <= prof_deblock_stall_cyc + 1; mb_deb_d <= mb_deb_d + 1; end
            if (u_dut.fifo2_m_axis_tvalid && !u_dut.dpb_deblock_stream_tready) prof_dpb_stall_cyc <= prof_dpb_stall_cyc + 1;
            if (m_axi_mc_arvalid || m_axi_mc_rvalid)                     begin prof_mc_axi_cyc <= prof_mc_axi_cyc + 1; mb_mcaxi_d <= mb_mcaxi_d + 1; end
            if (m_axi_deblock_awvalid || m_axi_deblock_wvalid || m_axi_deblock_bvalid) begin prof_wb_axi_cyc <= prof_wb_axi_cyc + 1; mb_wb_d <= mb_wb_d + 1; end
            if (m_axi_disp_arvalid || m_axi_disp_rvalid)                 prof_disp_axi_cyc <= prof_disp_axi_cyc + 1;
            if (u_dut.fifo1_full)                                        prof_fifo1_full_cyc <= prof_fifo1_full_cyc + 1;
            if (u_dut.fifo2_full)                                        prof_fifo2_full_cyc <= prof_fifo2_full_cyc + 1;
            if (u_dut.mb_commit_pulse && prof_fd != 0) begin
                $fwrite(prof_fd, "%0d,%0d,%0d,%0d,%0d,%0d,%0d,%0d,%0d,%0d,%0d,%0d,%0d\n",
                        deblock_mb_count, u_dut.deblock_done_tdata[31:0], u_dut.deblock_done_tdata[44:32],
                        prof_mb_cyc + 1, u_dut.fe_mb_is_intra, u_dut.fe_mb_is_skip,
                        mb_cavlc_d, mb_iqit_d, mb_intra_d, mb_mc_d, mb_recon_d, mb_deb_d, mb_wb_d);
                mb_cavlc_d <= 0; mb_iqit_d <= 0; mb_intra_d <= 0; mb_mc_d <= 0;
                mb_recon_d <= 0; mb_deb_d  <= 0; mb_wb_d    <= 0; mb_mcaxi_d <= 0;
            end
        end
    end

    always @(posedge clk_core) begin
        if (u_dut.nal_slice_data_start) begin
            cavlc_done_latched <= 1'b0;
        end else if (u_dut.cavlc_done) begin
            cavlc_done_latched <= 1'b1;
            $display("[P2_tb] CAVLC DONE at time %t! cavlc_status=%h", $realtime, u_dut.cavlc_status);
        end
        // Deblock Done Token: [31:0] frame_num, [44:32] mb_addr, [48] frame_completed, [50] valid
        if (aresetn_core && u_dut.deblock_done_tvalid && u_dut.deblock_done_tready) begin
            deblock_mb_count <= deblock_mb_count + 1;
            if ((deblock_mb_count + 1) % 500 == 0 || ((deblock_mb_count % 8160) >= 8155)) begin
                $display("[P2_tb] Deblock MB %0d (frame_mb=%0d) committed (frame_num=%0d, mb_addr=%0d, frame_completed=%b) at time %t",
                         deblock_mb_count + 1, (deblock_mb_count % 8160) + 1, u_dut.deblock_done_tdata[31:0],
                         u_dut.deblock_done_tdata[44:32], u_dut.deblock_done_tdata[48], $realtime);
            end
            if (u_dut.deblock_done_tdata[48] || ((deblock_mb_count + 1) % 8160 == 0)) begin
                frame_dump_req <= 1'b1;
                if (((deblock_mb_count + 1) / 8160) >= target_frames) begin
                    deblock_done_latched <= 1'b1;
                end
                $display(">>> [P2_tb] DEBLOCK DONE (FrameIdx=%0d, frame_num=%0d Completed) at time %t! Total MBs = %0d <<<",
                         deblock_mb_count / 8160, u_dut.deblock_done_tdata[31:0], $realtime, deblock_mb_count + 1);
            end
        end
        if (u_dut.fe_mb_advance) begin
            if (u_dut.fe_mb_addr % 500 == 0 || u_dut.fe_mb_addr >= 8155) begin
                $display("[P2_tb] Frontend MB %0d / 8160 decoded (x=%0d, y=%0d) at time %t", u_dut.fe_mb_addr, u_dut.fe_mb_x, u_dut.fe_mb_y, $realtime);
            end
        end
    end

    initial begin
        $timeformat(-9, 3, " ns", 10);
        forever #1000000 $display("Time: %t, frames=%0d/%0d, fe_mb_addr=%0d, mb_x=%0d, mb_y=%0d, cavlc_done=%b, deblock_done=%b", $realtime, completed_frames, target_frames, u_dut.fe_mb_addr, u_dut.fe_mb_x, u_dut.fe_mb_y, cavlc_done_latched, deblock_done_latched);
    end

    initial begin
        $display("Starting simulation!");
        sys_rst_n = 0; aresetn_core = 0; aresetn_pixel = 0; aresetn_mem = 0;
        #100 sys_rst_n = 1; aresetn_core = 1; aresetn_pixel = 1; aresetn_mem = 1;
        #100;
        
        if (!$value$plusargs("BITSTREAM=%s", bitstream_path)) begin
            bitstream_path = "../streams/stream1.264";
        end
        if (!$value$plusargs("TARGET_FRAMES=%d", target_frames)) begin
            target_frames = 1;
        end
        if ($value$plusargs("YUV_OUT=%s", yuv_out_path)) begin
            yuv_out_fd = $fopen(yuv_out_path, "wb");
        end
        if ($value$plusargs("PROF_LOG=%s", prof_path)) begin
            prof_fd = $fopen(prof_path, "w");
            if (prof_fd != 0)
                $fwrite(prof_fd, "mb_idx,frame_num,mb_addr,cycles_mb,fe_intra,fe_skip,cavlc_cyc,iqit_cyc,intra_cyc,mc_cyc,recon_cyc,deblock_stall_cyc,wb_axi_cyc\n");
        end
        fd = $fopen(bitstream_path, "rb");
        if (!fd) begin $display("Failed to open bitstream: %0s", bitstream_path); $finish; end
        
        $display("[P2_tb] Starting concurrent stream injection (target_frames=%0d)...", target_frames);
        fork
            begin : inject_proc
                while (!$feof(fd)) begin
                    status = $fread(byte_read, fd);
                    if (status) begin
                        byte_count = byte_count + 1;
                        s_axis_bitstream_tdata = byte_read;
                        s_axis_bitstream_tvalid = 1;
                        s_axis_bitstream_tlast = $feof(fd);
                        @(posedge clk_core);
                        while (!s_axis_bitstream_tready) begin
                            if (cavlc_done_latched && u_dut.cavlc_status != 32'd0) begin
                                $display(">>> [P2_tb] CAVLC FAULT TRAPPED (Fault Code = %0d) at time %t! Clean exit without hanging. <<<", u_dut.cavlc_status, $realtime);
                                $finish;
                            end
                            @(posedge clk_core);
                        end
                    end
                end
                s_axis_bitstream_tvalid = 0;
                $fclose(fd);
                $display("[P2_tb] Injected %0d bytes. Finished bitstream injection at time %t.", byte_count, $realtime);
            end

            begin : collect_proc
                while (completed_frames < target_frames) begin
                    idle_cycles = 0;
                    last_deblock_count = deblock_mb_count;
                    while (!frame_dump_req) begin
                        if (cavlc_done_latched && u_dut.cavlc_status != 32'd0) begin
                            $display(">>> [P2_tb] CAVLC FAULT TRAPPED (Fault Code = %0d) at time %t! Clean exit without hanging. <<<", u_dut.cavlc_status, $realtime);
                            $finish;
                        end
                        @(posedge clk_core);
                        if (deblock_mb_count != last_deblock_count) begin
                            last_deblock_count = deblock_mb_count;
                            idle_cycles = 0;
                        end else begin
                            idle_cycles = idle_cycles + 1;
                            if (idle_cycles >= 3000000) begin
                                $display(">>> [P2_tb] ERROR: Pipeline watchdog timeout on frame %0d! deblock_mb_count=%0d, fe_mb_addr=%0d at time %t <<<",
                                         completed_frames, deblock_mb_count, u_dut.fe_mb_addr, $realtime);
                                disable collect_proc;
                            end
                        end
                    end

                    frame_dump_req = 1'b0;
                    // Drain FIFO 2 & Memory subsystem writeback for this frame before slot is reused
                    fifo2_idle = 0;
                    while (!u_dut.fifo2_empty && fifo2_idle < 1000000) begin
                        @(posedge clk_core);
                        fifo2_idle = fifo2_idle + 1;
                    end
                    mem_idle = 0;
                    while ((u_mem.aw_count > 0 || u_mem.w_in_burst || u_mem.b_count > 0) && mem_idle < 1000000) begin
                        @(posedge clk_core);
                        mem_idle = mem_idle + 1;
                    end
                    repeat (500) @(posedge clk_core);
                    mem_idle = 0;
                    while ((u_mem.aw_count > 0 || u_mem.w_in_burst || u_mem.b_count > 0) && mem_idle < 1000000) begin
                        @(posedge clk_core);
                        mem_idle = mem_idle + 1;
                    end

                    if (yuv_out_fd != 0) begin
                        u_mem.append_frame_yuv(yuv_out_fd, u_dut.dpb_out_ref_slot_base);
                        $fflush(yuv_out_fd);
                    end
                    completed_frames = completed_frames + 1;
                    $display("[P2_tb] FRAME %0d / %0d FLUSHED & CAPTURED (slot_base=0x%08x) at time %t",
                             completed_frames, target_frames, u_dut.dpb_out_ref_slot_base, $realtime);
                end
            end
        join

        // 3. Extra settling buffer (1,000 cycles)
        repeat (1000) @(posedge clk_core);

        // Final verification check before dump
        if (yuv_out_fd != 0) $fclose(yuv_out_fd);
        if (completed_frames < target_frames) begin
            $display(">>> [P2_tb] ERROR: Premature exit! Only %0d / %0d frames committed! <<<", completed_frames, target_frames);
        end else begin
            $display(">>> [P2_tb] SUCCESS: All %0d frames (%0d MBs) committed and memory fully flushed! <<<", target_frames, deblock_mb_count);
        end

        // Dump last/single frame padded binary if target_frames == 1 for backward compatibility
        if (prof_fd != 0) $fclose(prof_fd);
        $display("[P2_tb_PROF] total_cyc=%0d cavlc=%0d cavlc_stall=%0d iqit=%0d intra=%0d mc=%0d recon=%0d deblock_stall=%0d dpb_stall=%0d mc_axi=%0d wb_axi=%0d disp_axi=%0d fifo1_full=%0d fifo2_full=%0d",
                 prof_total_cyc, prof_cavlc_cyc, prof_cavlc_stall_cyc, prof_iqit_cyc, prof_intra_cyc,
                 prof_mc_cyc, prof_recon_cyc, prof_deblock_stall_cyc, prof_dpb_stall_cyc,
                 prof_mc_axi_cyc, prof_wb_axi_cyc, prof_disp_axi_cyc, prof_fifo1_full_cyc, prof_fifo2_full_cyc);
        if (target_frames == 1) begin
            $display("[P2_tb] Dumping memory (3133440 bytes) to sim_out.bin at time %t...", $realtime);
            u_mem.dump_memory("../../artifacts/dumps/sim_out.bin", 0, 3133440);
        end
        $display("[P2_tb] Memory dump complete. Simulation Finished!");
        $finish;
    end
endmodule
module dummy_vsync;
    initial begin
        $display("Starting simulation!");
        forever #8000000 P2_tb.vtc_vsync = ~P2_tb.vtc_vsync;
    end
endmodule
