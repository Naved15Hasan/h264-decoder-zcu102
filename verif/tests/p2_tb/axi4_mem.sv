// axi4_mem.sv
// Multi-Port Cycle-Accurate DDR4 Memory Model with Configurable Latency, Jitter,
// Periodic Refresh Stalls, and QoS-Aware Arbitration.
// Designed for AMD ZCU102 H.264 Decoder Simulation Verification (ACT-15).
//
// Target Board: AMD Zynq UltraScale+ MPSoC ZCU102 (XCZU9EG-2FFVB1156E)
// DRAM Part: Micron 4GB DDR4 SODIMM (MTA4ATF51264HZ-2G6E1, 8Gb components)
// Timing Constants @ 180.339 MHz (T = 5.544 ns):
//   - t_REFI = 7.8 us  -> T_REFI_CYCLES = 1407 cycles
//   - t_RFC  = 350 ns  -> T_RFC_CYCLES  = 63 cycles (4.29% bus stall overhead)

`timescale 1ns / 1ps

module axi4_mem #(
    parameter integer ADDR_WIDTH      = 64,
    parameter integer WB_DATA_WIDTH   = 128,  // Deblock Write-Back Port
    parameter integer MC_DATA_WIDTH   = 256,  // Motion Comp Reference Read Port
    parameter integer DISP_DATA_WIDTH = 128,  // Display Raster Read Port
    parameter integer MEM_SIZE        = 32*1024*1024,
    
    // ACT-15 Configurable Memory Parameters
    parameter integer READ_LATENCY    = 1,     // Nominal latency L in {1, 30, 45}
    parameter integer JITTER_RANGE    = 0,     // Burst latency variance (+/- K cycles)
    parameter bit     REFRESH_EN      = 0,     // 1 = Enable periodic auto-refresh stalls
    parameter integer T_REFI_CYCLES   = 1407,  // 7.8 us interval @ 180.34 MHz
    parameter integer T_RFC_CYCLES    = 63     // 350 ns stall duration @ 180.34 MHz
)(
    input  wire                         clk,
    input  wire                         rst_n,

    // =========================================================================
    // Port 0: Deblock Write-Back Interface (AW, W, B) - 128-bit, QoS 0
    // =========================================================================
    input  wire [ADDR_WIDTH-1:0]        s_axi_wb_awaddr,
    input  wire [7:0]                   s_axi_wb_awlen,
    input  wire [2:0]                   s_axi_wb_awsize,
    input  wire [1:0]                   s_axi_wb_awburst,
    input  wire [15:0]                  s_axi_wb_awid,
    input  wire                         s_axi_wb_awvalid,
    output wire                         s_axi_wb_awready,

    input  wire [WB_DATA_WIDTH-1:0]     s_axi_wb_wdata,
    input  wire [(WB_DATA_WIDTH/8)-1:0] s_axi_wb_wstrb,
    input  wire                         s_axi_wb_wlast,
    input  wire                         s_axi_wb_wvalid,
    output wire                         s_axi_wb_wready,

    output wire [15:0]                  s_axi_wb_bid,
    output wire [1:0]                   s_axi_wb_bresp,
    output wire                         s_axi_wb_bvalid,
    input  wire                         s_axi_wb_bready,

    // =========================================================================
    // Port 1: Motion Compensation Reference Read Interface (AR, R) - 256-bit, QoS 8
    // =========================================================================
    input  wire [ADDR_WIDTH-1:0]        s_axi_mc_araddr,
    input  wire [7:0]                   s_axi_mc_arlen,
    input  wire [2:0]                   s_axi_mc_arsize,
    input  wire [1:0]                   s_axi_mc_arburst,
    input  wire [15:0]                  s_axi_mc_arid,
    input  wire                         s_axi_mc_arvalid,
    output wire                         s_axi_mc_arready,

    output wire [MC_DATA_WIDTH-1:0]     s_axi_mc_rdata,
    output wire [1:0]                   s_axi_mc_rresp,
    output wire                         s_axi_mc_rlast,
    output wire                         s_axi_mc_rvalid,
    input  wire                         s_axi_mc_rready,

    // =========================================================================
    // Port 2: Display Raster Read Interface (AR, R) - 128-bit, QoS 15 (Highest)
    // =========================================================================
    input  wire [ADDR_WIDTH-1:0]        s_axi_disp_araddr,
    input  wire [7:0]                   s_axi_disp_arlen,
    input  wire [2:0]                   s_axi_disp_arsize,
    input  wire [1:0]                   s_axi_disp_arburst,
    input  wire [15:0]                  s_axi_disp_arid,
    input  wire                         s_axi_disp_arvalid,
    output wire                         s_axi_disp_arready,

    output wire [DISP_DATA_WIDTH-1:0]   s_axi_disp_rdata,
    output wire [1:0]                   s_axi_disp_rresp,
    output wire                         s_axi_disp_rlast,
    output wire                         s_axi_disp_rvalid,
    input  wire                         s_axi_disp_rready
);

    // Underlying unified physical memory byte store
    reg [7:0] mem [*];

    // Dynamic plusargs runtime configuration overrides
    int dyn_latency = READ_LATENCY;
    int dyn_jitter = JITTER_RANGE;
    bit dyn_refresh_en = REFRESH_EN;

    initial begin
        int val_lat, val_jit, val_ref;
        if ($value$plusargs("L=%d", val_lat)) begin
            dyn_latency = val_lat;
        end
        if ($value$plusargs("JITTER=%d", val_jit)) begin
            dyn_jitter = val_jit;
        end
        if ($value$plusargs("REFRESH=%d", val_ref)) begin
            dyn_refresh_en = (val_ref != 0);
        end
        $display("[axi4_mem] Configured DDR4 model: LATENCY=%0d, JITTER=%0d, REFRESH_EN=%0b, t_REFI=%0d, t_RFC=%0d",
                 dyn_latency, dyn_jitter, dyn_refresh_en, T_REFI_CYCLES, T_RFC_CYCLES);
    end

    // =========================================================================
    // 1. Periodic DRAM Auto-Refresh Emulation Engine
    // =========================================================================
    reg [15:0] refi_cnt = 0;
    reg [7:0]  rfc_cnt  = 0;
    reg        in_refresh = 0;

    always @(posedge clk) begin
        if (!rst_n) begin
            refi_cnt   <= 0;
            rfc_cnt    <= 0;
            in_refresh <= 0;
        end else if (dyn_refresh_en) begin
            if (in_refresh) begin
                if (rfc_cnt + 1 >= T_RFC_CYCLES) begin
                    in_refresh <= 0;
                    rfc_cnt    <= 0;
                    refi_cnt   <= 0;
                end else begin
                    rfc_cnt <= rfc_cnt + 1'b1;
                end
            end else begin
                if (refi_cnt + 1 >= T_REFI_CYCLES) begin
                    in_refresh <= 1;
                    rfc_cnt    <= 0;
                end else begin
                    refi_cnt <= refi_cnt + 1'b1;
                end
            end
        end else begin
            in_refresh <= 0;
        end
    end

    // =========================================================================
    // 2. Port 0: Write-Back Channel Architecture (Decoupled FIFOs)
    // =========================================================================
    localparam AW_FIFO_DEPTH = 64;
    reg [ADDR_WIDTH-1:0] aw_fifo_addr [0:AW_FIFO_DEPTH-1];
    reg [7:0]            aw_fifo_len  [0:AW_FIFO_DEPTH-1];
    reg [15:0]           aw_fifo_id   [0:AW_FIFO_DEPTH-1];
    reg [5:0]            aw_wr_ptr = 0, aw_rd_ptr = 0;
    reg [6:0]            aw_count = 0;

    localparam B_FIFO_DEPTH = 64;
    reg [15:0]           b_fifo_id [0:B_FIFO_DEPTH-1];
    reg [5:0]            b_wr_ptr = 0, b_rd_ptr = 0;
    reg [6:0]            b_count = 0;

    reg                  w_in_burst = 0;
    reg [ADDR_WIDTH-1:0] w_current_addr = 0;

    // Ready handshake: stalls incoming AW when in refresh or FIFO full
    assign s_axi_wb_awready = (aw_count < AW_FIFO_DEPTH) && (b_count < B_FIFO_DEPTH) && !in_refresh;
    wire wb_aw_push = s_axi_wb_awvalid && s_axi_wb_awready;

    assign s_axi_wb_wready  = (w_in_burst || (aw_count > 0)) && !in_refresh;
    wire wb_w_fire = s_axi_wb_wvalid && s_axi_wb_wready;
    wire [ADDR_WIDTH-1:0] wb_w_target_addr = w_in_burst ? w_current_addr : aw_fifo_addr[aw_rd_ptr];

    assign s_axi_wb_bvalid = (b_count > 0);
    assign s_axi_wb_bresp  = 2'b00; // OKAY
    assign s_axi_wb_bid    = (b_count > 0) ? b_fifo_id[b_rd_ptr] : 16'h0;
    wire wb_b_pop = s_axi_wb_bvalid && s_axi_wb_bready;

    always @(posedge clk) begin
        if (!rst_n) begin
            aw_wr_ptr      <= 0;
            aw_rd_ptr      <= 0;
            aw_count       <= 0;
            b_wr_ptr       <= 0;
            b_rd_ptr       <= 0;
            b_count        <= 0;
            w_in_burst     <= 0;
            w_current_addr <= 0;
        end else begin
            if (wb_aw_push) begin
                aw_fifo_addr[aw_wr_ptr] <= s_axi_wb_awaddr;
                aw_fifo_len[aw_wr_ptr]  <= s_axi_wb_awlen;
                aw_fifo_id[aw_wr_ptr]   <= s_axi_wb_awid;
                aw_wr_ptr               <= aw_wr_ptr + 1'b1;
            end

            if (wb_w_fire) begin
                for (int i = 0; i < WB_DATA_WIDTH/8; i = i + 1) begin
                    if (s_axi_wb_wstrb[i]) begin
                        mem[wb_w_target_addr + i] = s_axi_wb_wdata[i*8 +: 8];
                    end
                end

                if (s_axi_wb_wlast) begin
                    w_in_burst <= 0;
                    aw_rd_ptr  <= aw_rd_ptr + 1'b1;
                    b_fifo_id[b_wr_ptr] <= aw_fifo_id[aw_rd_ptr];
                    b_wr_ptr            <= b_wr_ptr + 1'b1;
                end else begin
                    w_in_burst     <= 1;
                    w_current_addr <= wb_w_target_addr + (WB_DATA_WIDTH/8);
                end
            end

            case ({wb_aw_push, (wb_w_fire && s_axi_wb_wlast)})
                2'b10: aw_count <= aw_count + 1'b1;
                2'b01: aw_count <= aw_count - 1'b1;
                default: ;
            endcase

            case ({(wb_w_fire && s_axi_wb_wlast), wb_b_pop})
                2'b10: b_count <= b_count + 1'b1;
                2'b01: b_count <= b_count - 1'b1;
                default: ;
            endcase
        end
    end

    // =========================================================================
    // 3. Shared Read Channel Arbiter (Strict QoS 15 Display > QoS 8 MC)
    // =========================================================================
    typedef enum logic [1:0] {
        ARB_IDLE    = 2'b00,
        ARB_SERV_MC = 2'b01,
        ARB_SERV_DP = 2'b10
    } arb_state_t;

    arb_state_t arb_state = ARB_IDLE;

    reg [ADDR_WIDTH-1:0] cur_rd_addr;
    reg [7:0]            cur_rd_len;
    reg [2:0]            cur_rd_size;
    int                  latency_cnt = 0;
    int                  target_latency = READ_LATENCY;

    // Registers for Port 1 (MC)
    reg [MC_DATA_WIDTH-1:0] reg_mc_rdata = 0;
    reg                     reg_mc_rvalid = 0;
    reg                     reg_mc_rlast = 0;

    // Registers for Port 2 (Disp)
    reg [DISP_DATA_WIDTH-1:0] reg_disp_rdata = 0;
    reg                       reg_disp_rvalid = 0;
    reg                       reg_disp_rlast = 0;

    // Handshake assignments
    wire mc_ar_fire   = s_axi_mc_arvalid && s_axi_mc_arready;
    wire disp_ar_fire = s_axi_disp_arvalid && s_axi_disp_arready;

    // Priority Grant: Display has absolute priority over MC on idle bus
    assign s_axi_disp_arready = (arb_state == ARB_IDLE) && !in_refresh;
    assign s_axi_mc_arready   = (arb_state == ARB_IDLE) && !s_axi_disp_arvalid && !in_refresh;

    // Read channel outputs (Strict AXI4 compliant: rvalid NEVER drops without rready)
    assign s_axi_mc_rdata  = reg_mc_rdata;
    assign s_axi_mc_rresp  = 2'b00; // OKAY
    assign s_axi_mc_rlast  = reg_mc_rlast;
    assign s_axi_mc_rvalid = reg_mc_rvalid;

    assign s_axi_disp_rdata  = reg_disp_rdata;
    assign s_axi_disp_rresp  = 2'b00; // OKAY
    assign s_axi_disp_rlast  = reg_disp_rlast;
    assign s_axi_disp_rvalid = reg_disp_rvalid;

    wire mc_r_fire   = s_axi_mc_rvalid && s_axi_mc_rready;
    wire disp_r_fire = s_axi_disp_rvalid && s_axi_disp_rready;

    // Dynamic latency calculation with jitter
    function automatic int calc_latency();
        if (dyn_jitter > 0) begin
            int jitter_val = ($urandom % (2 * dyn_jitter + 1)) - dyn_jitter;
            int computed = dyn_latency + jitter_val;
            return (computed < 1) ? 1 : computed;
        end else begin
            return dyn_latency;
        end
    endfunction

    // =========================================================================
    // 4. Read Burst Pipeline & Handshake State Machine
    // =========================================================================
    always @(posedge clk) begin
        if (!rst_n) begin
            arb_state        <= ARB_IDLE;
            cur_rd_addr      <= 0;
            cur_rd_len       <= 0;
            cur_rd_size      <= 0;
            latency_cnt      <= 0;
            target_latency   <= dyn_latency;
            reg_mc_rvalid    <= 0;
            reg_mc_rlast     <= 0;
            reg_disp_rvalid  <= 0;
            reg_disp_rlast   <= 0;
        end else begin
            case (arb_state)
                // -------------------------------------------------------------
                // IDLE: Await incoming AR request (QoS 15 Display > QoS 8 MC)
                // -------------------------------------------------------------
                ARB_IDLE: begin
                    if (disp_ar_fire) begin
                        arb_state      <= ARB_SERV_DP;
                        cur_rd_addr    <= s_axi_disp_araddr;
                        cur_rd_len     <= s_axi_disp_arlen;
                        cur_rd_size    <= s_axi_disp_arsize;
                        latency_cnt    <= 1;
                        target_latency <= calc_latency();
                    end else if (mc_ar_fire) begin
                        arb_state      <= ARB_SERV_MC;
                        cur_rd_addr    <= s_axi_mc_araddr;
                        cur_rd_len     <= s_axi_mc_arlen;
                        cur_rd_size    <= s_axi_mc_arsize;
                        latency_cnt    <= 1;
                        target_latency <= calc_latency();
                    end
                end

                // -------------------------------------------------------------
                // SERV_MC: Streaming reference beats to Motion Compensation
                // -------------------------------------------------------------
                ARB_SERV_MC: begin
                    if (!reg_mc_rvalid || mc_r_fire) begin
                        // Previous beat acknowledged or pipeline just started
                        if (latency_cnt < target_latency) begin
                            // In initial latency countdown
                            latency_cnt   <= latency_cnt + 1;
                            reg_mc_rvalid <= 0;
                        end else if (in_refresh && !reg_mc_rvalid) begin
                            // Refresh stall pauses beat emission between beats
                            reg_mc_rvalid <= 0;
                        end else if (reg_mc_rlast && reg_mc_rvalid && mc_r_fire) begin
                            // Burst completed
                            reg_mc_rvalid <= 0;
                            reg_mc_rlast  <= 0;
                            arb_state     <= ARB_IDLE;
                        end else begin
                            // Emit new beat
                            reg_mc_rvalid <= 1;
                            reg_mc_rlast  <= (cur_rd_len == 0);
                            for (int i = 0; i < MC_DATA_WIDTH/8; i = i + 1) begin
                                reg_mc_rdata[i*8 +: 8] <= mem.exists(cur_rd_addr + i) ? mem[cur_rd_addr + i] : 8'h00;
                            end

                            if (cur_rd_len > 0) begin
                                cur_rd_len  <= cur_rd_len - 1'b1;
                                cur_rd_addr <= cur_rd_addr + (MC_DATA_WIDTH/8);
                            end
                        end
                    end
                    // If reg_mc_rvalid is 1 and !s_axi_mc_rready, HOLD valid high (AXI compliant)
                end

                // -------------------------------------------------------------
                // SERV_DP: Streaming display beats to Output Formatter
                // -------------------------------------------------------------
                ARB_SERV_DP: begin
                    if (!reg_disp_rvalid || disp_r_fire) begin
                        if (latency_cnt < target_latency) begin
                            latency_cnt     <= latency_cnt + 1;
                            reg_disp_rvalid <= 0;
                        end else if (in_refresh && !reg_disp_rvalid) begin
                            reg_disp_rvalid <= 0;
                        end else if (reg_disp_rlast && reg_disp_rvalid && disp_r_fire) begin
                            reg_disp_rvalid <= 0;
                            reg_disp_rlast  <= 0;
                            arb_state       <= ARB_IDLE;
                        end else begin
                            reg_disp_rvalid <= 1;
                            reg_disp_rlast  <= (cur_rd_len == 0);
                            for (int i = 0; i < DISP_DATA_WIDTH/8; i = i + 1) begin
                                reg_disp_rdata[i*8 +: 8] <= mem.exists(cur_rd_addr + i) ? mem[cur_rd_addr + i] : 8'h00;
                            end

                            if (cur_rd_len > 0) begin
                                cur_rd_len  <= cur_rd_len - 1'b1;
                                cur_rd_addr <= cur_rd_addr + (DISP_DATA_WIDTH/8);
                            end
                        end
                    end
                end

                default: arb_state <= ARB_IDLE;
            endcase
        end
    end

    // =========================================================================
    // 5. Simulation Verification Tasks
    // =========================================================================
    task dump_memory(input string filename, input longint start_addr, input longint bytes);
        integer fd;
        fd = $fopen(filename, "wb");
        if (!fd) begin
            $display("[axi4_mem] ERROR: Failed to open dump file: %s", filename);
        end else begin
            for (longint i = 0; i < bytes; i = i + 1) begin
                $fwrite(fd, "%c", mem.exists(start_addr + i) ? mem[start_addr + i] : 8'h00);
            end
            $fclose(fd);
            $display("[axi4_mem] SUCCESS: Dumped %0d bytes to %s", bytes, filename);
        end
    endtask

    task append_frame_yuv(input integer fd, input longint slot_base);
        longint addr;
        if (!fd) begin
            $display("[axi4_mem] ERROR: Invalid file descriptor for append_frame_yuv");
        end else begin
            // Luma Y: 1920x1080
            for (int y = 0; y < 1080; y = y + 1) begin
                for (int x = 0; x < 1920; x = x + 1) begin
                    addr = slot_base + (y * 1920) + x;
                    $fwrite(fd, "%c", mem.exists(addr) ? mem[addr] : 8'h00);
                end
            end
            // Chroma Cb: 960x540 (offset 0x1FE000 = 2,088,960)
            for (int y = 0; y < 540; y = y + 1) begin
                for (int x = 0; x < 960; x = x + 1) begin
                    addr = slot_base + 2088960 + (y * 960) + x;
                    $fwrite(fd, "%c", mem.exists(addr) ? mem[addr] : 8'h00);
                end
            end
            // Chroma Cr: 960x540 (offset 0x27D800 = 2,611,200)
            for (int y = 0; y < 540; y = y + 1) begin
                for (int x = 0; x < 960; x = x + 1) begin
                    addr = slot_base + 2611200 + (y * 960) + x;
                    $fwrite(fd, "%c", mem.exists(addr) ? mem[addr] : 8'h00);
                end
            end
        end
    endtask

endmodule
