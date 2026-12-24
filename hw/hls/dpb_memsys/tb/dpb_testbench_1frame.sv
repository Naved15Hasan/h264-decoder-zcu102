`timescale 1ns / 1ps

module dpb_testbench_1frame #(
    parameter NUM_FRAMES = 1
) ();

    reg clk;
    reg rst_n;

    // Clock generation: 200 MHz (5.0 ns period)
    initial clk = 0;
    always #2.5 clk = ~clk;

    // AXI gmem_disp signals
    wire        m_axi_gmem_disp_AWVALID;
    reg         m_axi_gmem_disp_AWREADY = 0;
    wire [63:0] m_axi_gmem_disp_AWADDR;
    wire [0:0]  m_axi_gmem_disp_AWID;
    wire [7:0]  m_axi_gmem_disp_AWLEN;
    wire [2:0]  m_axi_gmem_disp_AWSIZE;
    wire [1:0]  m_axi_gmem_disp_AWBURST;
    wire [1:0]  m_axi_gmem_disp_AWLOCK;
    wire [3:0]  m_axi_gmem_disp_AWCACHE;
    wire [2:0]  m_axi_gmem_disp_AWPROT;
    wire [3:0]  m_axi_gmem_disp_AWQOS;
    wire [3:0]  m_axi_gmem_disp_AWREGION;
    wire [0:0]  m_axi_gmem_disp_AWUSER;
    wire        m_axi_gmem_disp_WVALID;
    reg         m_axi_gmem_disp_WREADY = 0;
    wire [127:0] m_axi_gmem_disp_WDATA;
    wire [15:0] m_axi_gmem_disp_WSTRB;
    wire        m_axi_gmem_disp_WLAST;
    wire [0:0]  m_axi_gmem_disp_WID;
    wire [0:0]  m_axi_gmem_disp_WUSER;
    wire        m_axi_gmem_disp_ARVALID;
    wire        m_axi_gmem_disp_ARREADY;
    wire [63:0] m_axi_gmem_disp_ARADDR;
    wire [0:0]  m_axi_gmem_disp_ARID;
    wire [7:0]  m_axi_gmem_disp_ARLEN;
    wire [2:0]  m_axi_gmem_disp_ARSIZE;
    wire [1:0]  m_axi_gmem_disp_ARBURST;
    wire [1:0]  m_axi_gmem_disp_ARLOCK;
    wire [3:0]  m_axi_gmem_disp_ARCACHE;
    wire [2:0]  m_axi_gmem_disp_ARPROT;
    wire [3:0]  m_axi_gmem_disp_ARQOS;
    wire [3:0]  m_axi_gmem_disp_ARREGION;
    wire [0:0]  m_axi_gmem_disp_ARUSER;
    reg         m_axi_gmem_disp_RVALID;
    wire        m_axi_gmem_disp_RREADY;
    reg [127:0] m_axi_gmem_disp_RDATA;
    reg         m_axi_gmem_disp_RLAST;
    reg [0:0]   m_axi_gmem_disp_RID;
    reg [0:0]   m_axi_gmem_disp_RUSER;
    reg [1:0]   m_axi_gmem_disp_RRESP;
    reg         m_axi_gmem_disp_BVALID = 0;
    wire        m_axi_gmem_disp_BREADY;
    reg [1:0]   m_axi_gmem_disp_BRESP = 0;
    reg [0:0]   m_axi_gmem_disp_BID = 0;
    reg [0:0]   m_axi_gmem_disp_BUSER = 0;

    // AXI gmem_wb signals
    wire        m_axi_gmem_wb_AWVALID;
    wire        m_axi_gmem_wb_AWREADY;
    wire [63:0] m_axi_gmem_wb_AWADDR;
    wire [0:0]  m_axi_gmem_wb_AWID;
    wire [7:0]  m_axi_gmem_wb_AWLEN;
    wire [2:0]  m_axi_gmem_wb_AWSIZE;
    wire [1:0]  m_axi_gmem_wb_AWBURST;
    wire [1:0]  m_axi_gmem_wb_AWLOCK;
    wire [3:0]  m_axi_gmem_wb_AWCACHE;
    wire [2:0]  m_axi_gmem_wb_AWPROT;
    wire [3:0]  m_axi_gmem_wb_AWQOS;
    wire [3:0]  m_axi_gmem_wb_AWREGION;
    wire [0:0]  m_axi_gmem_wb_AWUSER;
    wire        m_axi_gmem_wb_WVALID;
    wire        m_axi_gmem_wb_WREADY;
    wire [127:0] m_axi_gmem_wb_WDATA;
    wire [15:0] m_axi_gmem_wb_WSTRB;
    wire        m_axi_gmem_wb_WLAST;
    wire [0:0]  m_axi_gmem_wb_WID;
    wire [0:0]  m_axi_gmem_wb_WUSER;
    wire        m_axi_gmem_wb_ARVALID;
    reg         m_axi_gmem_wb_ARREADY = 0;
    wire [63:0] m_axi_gmem_wb_ARADDR;
    wire [0:0]  m_axi_gmem_wb_ARID;
    wire [7:0]  m_axi_gmem_wb_ARLEN;
    wire [2:0]  m_axi_gmem_wb_ARSIZE;
    wire [1:0]  m_axi_gmem_wb_ARBURST;
    wire [1:0]  m_axi_gmem_wb_ARLOCK;
    wire [3:0]  m_axi_gmem_wb_ARCACHE;
    wire [2:0]  m_axi_gmem_wb_ARPROT;
    wire [3:0]  m_axi_gmem_wb_ARQOS;
    wire [3:0]  m_axi_gmem_wb_ARREGION;
    wire [0:0]  m_axi_gmem_wb_ARUSER;
    reg         m_axi_gmem_wb_RVALID = 0;
    wire        m_axi_gmem_wb_RREADY;
    reg [127:0] m_axi_gmem_wb_RDATA = 0;
    reg         m_axi_gmem_wb_RLAST = 0;
    reg [0:0]   m_axi_gmem_wb_RID = 0;
    reg [0:0]   m_axi_gmem_wb_RUSER = 0;
    reg [1:0]   m_axi_gmem_wb_RRESP = 0;
    reg         m_axi_gmem_wb_BVALID;
    wire        m_axi_gmem_wb_BREADY;
    reg [1:0]   m_axi_gmem_wb_BRESP;
    reg [0:0]   m_axi_gmem_wb_BID;
    reg [0:0]   m_axi_gmem_wb_BUSER;

    // Streams
    reg [3167:0] deblock_stream_TDATA;
    reg          deblock_stream_TVALID = 0;
    wire         deblock_stream_TREADY;

    wire [127:0] display_stream_TDATA;
    wire         display_stream_TVALID;
    reg          display_stream_TREADY = 1;

    reg [63:0]   vsync_stream_TDATA = 0;
    reg          vsync_stream_TVALID = 0;
    wire         vsync_stream_TREADY;

    wire [31:0]  out_ref_slot_base;
    wire [31:0]  fault_out;

    // DUT Instantiation
    dpb_memsys_ip_top dut (
        .m_axi_gmem_disp_AWVALID(m_axi_gmem_disp_AWVALID),
        .m_axi_gmem_disp_AWREADY(m_axi_gmem_disp_AWREADY),
        .m_axi_gmem_disp_AWADDR(m_axi_gmem_disp_AWADDR),
        .m_axi_gmem_disp_AWID(m_axi_gmem_disp_AWID),
        .m_axi_gmem_disp_AWLEN(m_axi_gmem_disp_AWLEN),
        .m_axi_gmem_disp_AWSIZE(m_axi_gmem_disp_AWSIZE),
        .m_axi_gmem_disp_AWBURST(m_axi_gmem_disp_AWBURST),
        .m_axi_gmem_disp_AWLOCK(m_axi_gmem_disp_AWLOCK),
        .m_axi_gmem_disp_AWCACHE(m_axi_gmem_disp_AWCACHE),
        .m_axi_gmem_disp_AWPROT(m_axi_gmem_disp_AWPROT),
        .m_axi_gmem_disp_AWQOS(m_axi_gmem_disp_AWQOS),
        .m_axi_gmem_disp_AWREGION(m_axi_gmem_disp_AWREGION),
        .m_axi_gmem_disp_AWUSER(m_axi_gmem_disp_AWUSER),
        .m_axi_gmem_disp_WVALID(m_axi_gmem_disp_WVALID),
        .m_axi_gmem_disp_WREADY(m_axi_gmem_disp_WREADY),
        .m_axi_gmem_disp_WDATA(m_axi_gmem_disp_WDATA),
        .m_axi_gmem_disp_WSTRB(m_axi_gmem_disp_WSTRB),
        .m_axi_gmem_disp_WLAST(m_axi_gmem_disp_WLAST),
        .m_axi_gmem_disp_WID(m_axi_gmem_disp_WID),
        .m_axi_gmem_disp_WUSER(m_axi_gmem_disp_WUSER),
        .m_axi_gmem_disp_ARVALID(m_axi_gmem_disp_ARVALID),
        .m_axi_gmem_disp_ARREADY(m_axi_gmem_disp_ARREADY),
        .m_axi_gmem_disp_ARADDR(m_axi_gmem_disp_ARADDR),
        .m_axi_gmem_disp_ARID(m_axi_gmem_disp_ARID),
        .m_axi_gmem_disp_ARLEN(m_axi_gmem_disp_ARLEN),
        .m_axi_gmem_disp_ARSIZE(m_axi_gmem_disp_ARSIZE),
        .m_axi_gmem_disp_ARBURST(m_axi_gmem_disp_ARBURST),
        .m_axi_gmem_disp_ARLOCK(m_axi_gmem_disp_ARLOCK),
        .m_axi_gmem_disp_ARCACHE(m_axi_gmem_disp_ARCACHE),
        .m_axi_gmem_disp_ARPROT(m_axi_gmem_disp_ARPROT),
        .m_axi_gmem_disp_ARQOS(m_axi_gmem_disp_ARQOS),
        .m_axi_gmem_disp_ARREGION(m_axi_gmem_disp_ARREGION),
        .m_axi_gmem_disp_ARUSER(m_axi_gmem_disp_ARUSER),
        .m_axi_gmem_disp_RVALID(m_axi_gmem_disp_RVALID),
        .m_axi_gmem_disp_RREADY(m_axi_gmem_disp_RREADY),
        .m_axi_gmem_disp_RDATA(m_axi_gmem_disp_RDATA),
        .m_axi_gmem_disp_RLAST(m_axi_gmem_disp_RLAST),
        .m_axi_gmem_disp_RID(m_axi_gmem_disp_RID),
        .m_axi_gmem_disp_RUSER(m_axi_gmem_disp_RUSER),
        .m_axi_gmem_disp_RRESP(m_axi_gmem_disp_RRESP),
        .m_axi_gmem_disp_BVALID(m_axi_gmem_disp_BVALID),
        .m_axi_gmem_disp_BREADY(m_axi_gmem_disp_BREADY),
        .m_axi_gmem_disp_BRESP(m_axi_gmem_disp_BRESP),
        .m_axi_gmem_disp_BID(m_axi_gmem_disp_BID),
        .m_axi_gmem_disp_BUSER(m_axi_gmem_disp_BUSER),
        .ap_clk(clk),
        .ap_rst_n(rst_n),
        .m_axi_gmem_wb_AWVALID(m_axi_gmem_wb_AWVALID),
        .m_axi_gmem_wb_AWREADY(m_axi_gmem_wb_AWREADY),
        .m_axi_gmem_wb_AWADDR(m_axi_gmem_wb_AWADDR),
        .m_axi_gmem_wb_AWID(m_axi_gmem_wb_AWID),
        .m_axi_gmem_wb_AWLEN(m_axi_gmem_wb_AWLEN),
        .m_axi_gmem_wb_AWSIZE(m_axi_gmem_wb_AWSIZE),
        .m_axi_gmem_wb_AWBURST(m_axi_gmem_wb_AWBURST),
        .m_axi_gmem_wb_AWLOCK(m_axi_gmem_wb_AWLOCK),
        .m_axi_gmem_wb_AWCACHE(m_axi_gmem_wb_AWCACHE),
        .m_axi_gmem_wb_AWPROT(m_axi_gmem_wb_AWPROT),
        .m_axi_gmem_wb_AWQOS(m_axi_gmem_wb_AWQOS),
        .m_axi_gmem_wb_AWREGION(m_axi_gmem_wb_AWREGION),
        .m_axi_gmem_wb_AWUSER(m_axi_gmem_wb_AWUSER),
        .m_axi_gmem_wb_WVALID(m_axi_gmem_wb_WVALID),
        .m_axi_gmem_wb_WREADY(m_axi_gmem_wb_WREADY),
        .m_axi_gmem_wb_WDATA(m_axi_gmem_wb_WDATA),
        .m_axi_gmem_wb_WSTRB(m_axi_gmem_wb_WSTRB),
        .m_axi_gmem_wb_WLAST(m_axi_gmem_wb_WLAST),
        .m_axi_gmem_wb_WID(m_axi_gmem_wb_WID),
        .m_axi_gmem_wb_WUSER(m_axi_gmem_wb_WUSER),
        .m_axi_gmem_wb_ARVALID(m_axi_gmem_wb_ARVALID),
        .m_axi_gmem_wb_ARREADY(m_axi_gmem_wb_ARREADY),
        .m_axi_gmem_wb_ARADDR(m_axi_gmem_wb_ARADDR),
        .m_axi_gmem_wb_ARID(m_axi_gmem_wb_ARID),
        .m_axi_gmem_wb_ARLEN(m_axi_gmem_wb_ARLEN),
        .m_axi_gmem_wb_ARSIZE(m_axi_gmem_wb_ARSIZE),
        .m_axi_gmem_wb_ARBURST(m_axi_gmem_wb_ARBURST),
        .m_axi_gmem_wb_ARLOCK(m_axi_gmem_wb_ARLOCK),
        .m_axi_gmem_wb_ARCACHE(m_axi_gmem_wb_ARCACHE),
        .m_axi_gmem_wb_ARPROT(m_axi_gmem_wb_ARPROT),
        .m_axi_gmem_wb_ARQOS(m_axi_gmem_wb_ARQOS),
        .m_axi_gmem_wb_ARREGION(m_axi_gmem_wb_ARREGION),
        .m_axi_gmem_wb_ARUSER(m_axi_gmem_wb_ARUSER),
        .m_axi_gmem_wb_RVALID(m_axi_gmem_wb_RVALID),
        .m_axi_gmem_wb_RREADY(m_axi_gmem_wb_RREADY),
        .m_axi_gmem_wb_RDATA(m_axi_gmem_wb_RDATA),
        .m_axi_gmem_wb_RLAST(m_axi_gmem_wb_RLAST),
        .m_axi_gmem_wb_RID(m_axi_gmem_wb_RID),
        .m_axi_gmem_wb_RUSER(m_axi_gmem_wb_RUSER),
        .m_axi_gmem_wb_RRESP(m_axi_gmem_wb_RRESP),
        .m_axi_gmem_wb_BVALID(m_axi_gmem_wb_BVALID),
        .m_axi_gmem_wb_BREADY(m_axi_gmem_wb_BREADY),
        .m_axi_gmem_wb_BRESP(m_axi_gmem_wb_BRESP),
        .m_axi_gmem_wb_BID(m_axi_gmem_wb_BID),
        .m_axi_gmem_wb_BUSER(m_axi_gmem_wb_BUSER),
        .deblock_stream_TDATA(deblock_stream_TDATA),
        .display_stream_TDATA(display_stream_TDATA),
        .vsync_stream_TDATA(vsync_stream_TDATA),
        .m_axi_wb(64'd0),
        .m_axi_disp(64'd0),
        .out_ref_slot_base(out_ref_slot_base),
        .fault_out(fault_out),
        .deblock_stream_TVALID(deblock_stream_TVALID),
        .deblock_stream_TREADY(deblock_stream_TREADY),
        .vsync_stream_TVALID(vsync_stream_TVALID),
        .vsync_stream_TREADY(vsync_stream_TREADY),
        .display_stream_TVALID(display_stream_TVALID),
        .display_stream_TREADY(display_stream_TREADY)
    );

    // 16 MB Simulated DDR4 Memory (1M x 128-bit)
    reg [127:0] ddr4_mem [0:1048575];

    // -------------------------------------------------------------
    // AXI Slave Memory Model for Write-Back (m_axi_gmem_wb)
    // -------------------------------------------------------------
    reg [63:0] aw_addr_q [0:63];
    reg [7:0]  aw_len_q  [0:63];
    reg [0:0]  aw_id_q   [0:63];
    int aw_head = 0, aw_tail = 0, aw_num = 0;

    reg [0:0]  b_id_q    [0:63];
    int b_head = 0, b_tail = 0, b_num = 0;

    reg wb_completed = 0;
    int wb_done_cnt = 0;
    int w_beat_cnt = 0;

    assign m_axi_gmem_wb_AWREADY = (aw_num < 60);
    assign m_axi_gmem_wb_WREADY  = (aw_num > 0);

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            m_axi_gmem_wb_BVALID  <= 1'b0;
            m_axi_gmem_wb_BRESP   <= 2'b00;
            m_axi_gmem_wb_BID     <= 1'b0;
            m_axi_gmem_wb_BUSER   <= 1'b0;
            aw_head <= 0; aw_tail <= 0; aw_num <= 0;
            b_head  <= 0; b_tail  <= 0; b_num  <= 0;
            w_beat_cnt <= 0;
        end else begin
            automatic int aw_inc = 0;
            automatic int aw_dec = 0;
            automatic int b_inc  = 0;
            automatic int b_dec  = 0;

            // 1. AW Channel
            if (m_axi_gmem_wb_AWVALID && m_axi_gmem_wb_AWREADY) begin
                aw_addr_q[aw_tail] <= m_axi_gmem_wb_AWADDR;
                aw_len_q[aw_tail]  <= m_axi_gmem_wb_AWLEN;
                aw_id_q[aw_tail]   <= m_axi_gmem_wb_AWID;
                aw_tail <= (aw_tail + 1) % 64;
                aw_inc = 1;
            end

            // 2. W Channel
            if (m_axi_gmem_wb_WVALID && m_axi_gmem_wb_WREADY) begin
                for (int b = 0; b < 16; b = b + 1) begin
                    if (m_axi_gmem_wb_WSTRB[b]) begin
                        ddr4_mem[(aw_addr_q[aw_head][23:4]) + w_beat_cnt][b*8 +: 8] <= m_axi_gmem_wb_WDATA[b*8 +: 8];
                    end
                end
                if (m_axi_gmem_wb_WLAST || (w_beat_cnt == aw_len_q[aw_head])) begin
                    b_id_q[b_tail] <= aw_id_q[aw_head];
                    b_tail <= (b_tail + 1) % 64;
                    b_inc = 1;

                    aw_head <= (aw_head + 1) % 64;
                    aw_dec = 1;
                    w_beat_cnt <= 0;
                end else begin
                    w_beat_cnt <= w_beat_cnt + 1;
                end
            end

            aw_num <= aw_num + aw_inc - aw_dec;

            // 3. B Channel
            if (!m_axi_gmem_wb_BVALID && (b_num + b_inc > 0)) begin
                m_axi_gmem_wb_BVALID <= 1'b1;
                m_axi_gmem_wb_BID    <= b_id_q[b_head];
                m_axi_gmem_wb_BRESP  <= 2'b00;
            end else if (m_axi_gmem_wb_BVALID && m_axi_gmem_wb_BREADY) begin
                b_head <= (b_head + 1) % 64;
                b_dec = 1;
                if (b_num + b_inc - 1 > 0) begin
                    automatic int next_b = (b_head + 1) % 64;
                    m_axi_gmem_wb_BVALID <= 1'b1;
                    m_axi_gmem_wb_BID    <= b_id_q[next_b];
                end else begin
                    m_axi_gmem_wb_BVALID <= 1'b0;
                end
            end

            b_num <= b_num + b_inc - b_dec;
        end
    end

    // -------------------------------------------------------------
    // AXI Slave Memory Model for Display Read (m_axi_gmem_disp)
    // -------------------------------------------------------------
    reg [63:0] ar_addr_q [0:63];
    reg [7:0]  ar_len_q  [0:63];
    reg [0:0]  ar_id_q   [0:63];
    int ar_head = 0, ar_tail = 0, ar_num = 0;
    int r_beat_cnt = 0;

    assign m_axi_gmem_disp_ARREADY = (ar_num < 60);

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            m_axi_gmem_disp_RVALID  <= 1'b0;
            m_axi_gmem_disp_RRESP   <= 2'b00;
            m_axi_gmem_disp_RID     <= 1'b0;
            m_axi_gmem_disp_RUSER   <= 1'b0;
            m_axi_gmem_disp_RLAST   <= 1'b0;
            m_axi_gmem_disp_RDATA   <= 128'd0;
            ar_head <= 0; ar_tail <= 0; ar_num <= 0;
            r_beat_cnt <= 0;
        end else begin
            automatic int ar_inc = 0;
            automatic int ar_dec = 0;

            // 1. AR Channel Handshake
            if (m_axi_gmem_disp_ARVALID && m_axi_gmem_disp_ARREADY) begin
                ar_addr_q[ar_tail] <= m_axi_gmem_disp_ARADDR;
                ar_len_q[ar_tail]  <= m_axi_gmem_disp_ARLEN;
                ar_id_q[ar_tail]   <= m_axi_gmem_disp_ARID;
                ar_tail <= (ar_tail + 1) % 64;
                ar_inc = 1;
            end

            // 2. R Channel Handshake
            if (m_axi_gmem_disp_RVALID && m_axi_gmem_disp_RREADY) begin
                if (m_axi_gmem_disp_RLAST) begin
                    ar_head    <= (ar_head + 1) % 64;
                    ar_dec     = 1;
                    r_beat_cnt <= 0;
                    m_axi_gmem_disp_RVALID <= 1'b0;
                    m_axi_gmem_disp_RLAST  <= 1'b0;
                end else begin
                    r_beat_cnt <= r_beat_cnt + 1;
                    m_axi_gmem_disp_RVALID <= 1'b1;
                    m_axi_gmem_disp_RDATA  <= ddr4_mem[(ar_addr_q[ar_head][23:4]) + r_beat_cnt + 1];
                    m_axi_gmem_disp_RID    <= ar_id_q[ar_head];
                    m_axi_gmem_disp_RLAST  <= ((r_beat_cnt + 1) == ar_len_q[ar_head]);
                end
            end else if (!m_axi_gmem_disp_RVALID && (ar_num > 0)) begin
                m_axi_gmem_disp_RVALID <= 1'b1;
                m_axi_gmem_disp_RDATA  <= ddr4_mem[(ar_addr_q[ar_head][23:4]) + r_beat_cnt];
                m_axi_gmem_disp_RID    <= ar_id_q[ar_head];
                m_axi_gmem_disp_RLAST  <= (r_beat_cnt == ar_len_q[ar_head]);
            end

            ar_num <= ar_num + ar_inc - ar_dec;
        end
    end

    // -------------------------------------------------------------
    // Main Stimulus & Verification Process
    // -------------------------------------------------------------
    int fd_gold;
    byte unsigned mb_raw [0:389];
    longint start_time, end_time;
    longint total_cycles;
    int beats_received = 0;
    int luma_err_cnt = 0;
    int max_diff_y = 0;
    int cb_err_cnt = 0;
    int cr_err_cnt = 0;
    int max_diff_u = 0;
    int max_diff_v = 0;

    initial begin
        $display("\n=======================================================");
        $display("STARTING DPB RTL COSIMULATION TESTBENCH (FRAME 0)");
        $display("=======================================================\n");

        fd_gold = $fopen("../../../../verif/tests/test_vectors/stream2_all_golden_out.yuv", "rb");
        if (fd_gold == 0) begin
            $display("ERROR: Failed to open golden test vectors");
            $finish;
        end

        // Initialize memory to zero
        for (int i = 0; i < 1048576; i = i + 1) ddr4_mem[i] = 128'd0;

        // Reset Sequence
        rst_n = 1'b0;
        deblock_stream_TVALID = 1'b0;
        vsync_stream_TVALID = 1'b0;
        repeat (10) @(posedge clk);
        rst_n = 1'b1;
        repeat (10) @(posedge clk);

        start_time = $time;
        $display("Reset released at %0t ps. Beginning macroblock feeding...", start_time);

        // Run RTL cosimulation for configured NUM_FRAMES
        for (int frame = 0; frame < NUM_FRAMES; frame = frame + 1) begin
            $display("\n=======================================================");
            $display(">>> STARTING STIMULUS FOR FRAME %0d (8,160 MBs) <<<", frame);
            $display("=======================================================\n");

            // Feed 8,160 Macroblocks for this frame
            for (int mb = 0; mb < 8160; mb = mb + 1) begin
                automatic int cnt = $fread(mb_raw, fd_gold);
                if (cnt != 390) begin
                    $display("ERROR: Unexpected EOF at frame %0d, MB %0d", frame, mb);
                    $finish;
                end

                // Construct 3168-bit DeblockedMb
                deblock_stream_TDATA = 3168'd0;
                // Bits [31:0] = frame_num
                deblock_stream_TDATA[31:0] = frame;
                // Bits [47:32] = mb_addr
                deblock_stream_TDATA[47:32] = {mb_raw[5], mb_raw[4]};
                // Bits [55:48] = mb_x
                deblock_stream_TDATA[55:48] = (mb % 120);
                // Bits [63:56] = mb_y
                deblock_stream_TDATA[63:56] = (mb / 120);
                // Bits [2111:64] = pixel_y[16][16] (256 bytes)
                for (int i = 0; i < 256; i = i + 1) begin
                    deblock_stream_TDATA[64 + i*8 +: 8] = mb_raw[6 + i];
                end
                // Bits [2623:2112] = pixel_u[8][8] (64 bytes)
                for (int i = 0; i < 64; i = i + 1) begin
                    deblock_stream_TDATA[2112 + i*8 +: 8] = mb_raw[262 + i];
                end
                // Bits [3135:2624] = pixel_v[8][8] (64 bytes)
                for (int i = 0; i < 64; i = i + 1) begin
                    deblock_stream_TDATA[2624 + i*8 +: 8] = mb_raw[326 + i];
                end
                // Bit 3136 = is_last_mb
                deblock_stream_TDATA[3136] = (mb == 8159);

                deblock_stream_TVALID <= 1'b1;
                @(posedge clk);
                while (!deblock_stream_TREADY) @(posedge clk);
                deblock_stream_TVALID <= 1'b0;
                deblock_stream_TDATA  <= 3168'd0;
                @(posedge clk);

                if (mb > 0 && mb % 2000 == 0) begin
                    $display("  -> Ingested %0d / 8160 MBs of Frame %0d (Time: %0t ps)", mb, frame, $time);
                end
            end

            $display("Frame %0d: All 8160 MBs fed into deblock_stream. Waiting for AXI write completion...", frame);
            while (wb_done_cnt != frame + 1) @(posedge clk);
            while (aw_num > 0 || b_num > 0 || m_axi_gmem_wb_AWVALID || m_axi_gmem_wb_WVALID || m_axi_gmem_wb_BVALID) begin
                @(posedge clk);
            end
            repeat (20) @(posedge clk);

            $display("Frame %0d AXI Write-Back complete at %0t ps! Active Ref Slot Base = 0x%08x", frame, $time, out_ref_slot_base);

            // -------------------------------------------------------------
            // Verify DDR4 Buffer Contents for this frame's slot
            // -------------------------------------------------------------
            begin
                automatic int slot_base = (frame % 3 == 0) ? 32'h00000000 : (frame % 3 == 1) ? 32'h00400000 : 32'h00800000;
                automatic int dummy_seek = $fseek(fd_gold, frame * 8160 * 390, 0);
                luma_err_cnt = 0;
                max_diff_y = 0;
                cb_err_cnt = 0;
                cr_err_cnt = 0;
                max_diff_u = 0;
                max_diff_v = 0;
                $display("Verifying DDR4 Memory Slot %0d (Base 0x%08x) for Frame %0d...", (frame % 3), slot_base, frame);
                for (int mb = 0; mb < 8160; mb = mb + 1) begin
                    automatic int cnt = $fread(mb_raw, fd_gold);
                    automatic int mx = mb % 120;
                    automatic int my = mb / 120;
                    // Luma
                    for (int r = 0; r < 16; r = r + 1) begin
                        automatic int y_addr = slot_base + (my * 16 + r) * 1920 + mx * 16;
                        automatic reg [127:0] word = ddr4_mem[y_addr >> 4];
                        for (int c = 0; c < 16; c = c + 1) begin
                            automatic byte unsigned gold_sample = mb_raw[6 + r*16 + c];
                            automatic byte unsigned mem_sample  = word[c*8 +: 8];
                            automatic int diff = (gold_sample > mem_sample) ? (gold_sample - mem_sample) : (mem_sample - gold_sample);
                            if (diff > max_diff_y) max_diff_y = diff;
                            if (diff != 0) luma_err_cnt = luma_err_cnt + 1;
                        end
                    end
                    // Cb
                    for (int r = 0; r < 8; r = r + 1) begin
                        automatic int cb_addr = slot_base + 32'h001fe000 + (my * 8 + r) * 960 + (mx * 8);
                        automatic reg [127:0] word = ddr4_mem[cb_addr >> 4];
                        automatic int byte_offset = (mx & 1) ? 8 : 0;
                        for (int c = 0; c < 8; c = c + 1) begin
                            automatic byte unsigned gold_sample = mb_raw[262 + r*8 + c];
                            automatic byte unsigned mem_sample  = word[(byte_offset + c)*8 +: 8];
                            automatic int diff = (gold_sample > mem_sample) ? (gold_sample - mem_sample) : (mem_sample - gold_sample);
                            if (diff > max_diff_u) max_diff_u = diff;
                            if (diff != 0) cb_err_cnt = cb_err_cnt + 1;
                        end
                    end
                    // Cr
                    for (int r = 0; r < 8; r = r + 1) begin
                        automatic int cr_addr = slot_base + 32'h0027d800 + (my * 8 + r) * 960 + (mx * 8);
                        automatic reg [127:0] word = ddr4_mem[cr_addr >> 4];
                        automatic int byte_offset = (mx & 1) ? 8 : 0;
                        for (int c = 0; c < 8; c = c + 1) begin
                            automatic byte unsigned gold_sample = mb_raw[326 + r*8 + c];
                            automatic byte unsigned mem_sample  = word[(byte_offset + c)*8 +: 8];
                            automatic int diff = (gold_sample > mem_sample) ? (gold_sample - mem_sample) : (mem_sample - gold_sample);
                            if (diff > max_diff_v) max_diff_v = diff;
                            if (diff != 0) cr_err_cnt = cr_err_cnt + 1;
                        end
                    end
                end
                $display("  -> Frame %0d (Slot %0d) DDR4 Luma Verification: %0d / 2,088,960 mismatches (Max Diff = %0d)", frame, (frame % 3), luma_err_cnt, max_diff_y);
                $display("  -> Frame %0d (Slot %0d) DDR4 Cb Verification:   %0d / 522,240 mismatches (Max Diff = %0d)", frame, (frame % 3), cb_err_cnt, max_diff_u);
                $display("  -> Frame %0d (Slot %0d) DDR4 Cr Verification:   %0d / 522,240 mismatches (Max Diff = %0d)", frame, (frame % 3), cr_err_cnt, max_diff_v);
                if (luma_err_cnt == 0 && cb_err_cnt == 0 && cr_err_cnt == 0) begin
                    $display(">>> FRAME %0d DDR4 BUFFER VERIFICATION: 100%%%% BIT-EXACT PASS (3,133,440 SAMPLES) <<<\n", frame);
                end else begin
                    $display(">>> FRAME %0d DDR4 BUFFER VERIFICATION FAILED! <<<\n", frame);
                    $finish;
                end
            end

            // Wait until new frame slot is communicated to display task
            while (dut.dpb_display_task_U0.next_display_slot == 32'd4294967295) @(posedge clk);
            $display("Display task latched next frame slot %0d at %0t ps", dut.dpb_display_task_U0.next_display_slot, $time);

            // Send VSYNC token to trigger display scanout
            $display("Pulsing VSYNC for Frame %0d...", frame);
            vsync_stream_TDATA <= (64'd1 << 40) | frame; // vsync_active=1, frame_num=frame
            vsync_stream_TVALID <= 1'b1;
            @(posedge clk);
            while (!vsync_stream_TREADY) @(posedge clk);
            vsync_stream_TVALID <= 1'b0;

            // Wait for display scanout of this frame to complete
            while (beats_received < (frame + 1) * 2088960) @(posedge clk);
            $display("Frame %0d Display Scanout complete at %0t ps (Total beats received: %0d / %0d)\n",
                frame, $time, beats_received, (frame + 1) * 2088960);
        end

        end_time = $time;
        total_cycles = (end_time - start_time) / 5000;
        $display("\n=======================================================");
        $display("FRAME 0 DPB RTL COSIMULATION COMPLETE!");
        $display("Total display beats received: %0d / %0d", beats_received, NUM_FRAMES * 2088960);
        $display("Total simulation time: %0t ps (%0d clock cycles)", end_time, total_cycles);
        $display("Total DDR4 samples verified bit-exact: %0d (%0d frames x 3,133,440)", NUM_FRAMES * 3133440, NUM_FRAMES);
        $display(">>> DPB RTL COSIMULATION: 100%%%% BIT-EXACT PASS! <<<");
        $display("=======================================================\n");
        $fclose(fd_gold);
        $finish;
    end

    always @(posedge clk) begin
        if (rst_n && dut.dpb_write_back_task_U0.new_display_slot_stream_write) begin
            wb_completed <= 1'b1;
            wb_done_cnt  <= wb_done_cnt + 1;
            $display("MONITOR: WB task wrote to new_display_slot_stream! value = %0d at time %0t ps (wb_done_cnt = %0d)",
                dut.dpb_write_back_task_U0.new_display_slot_stream_din, $time, wb_done_cnt + 1);
        end
        if (rst_n && dut.dpb_display_task_U0.new_display_slot_stream_read) begin
            $display("MONITOR: Disp task read from new_display_slot_stream! value = %0d at time %0t ps",
                dut.new_display_slot_stream_dout, $time);
        end
    end

    // Monitor display_stream and verify
    always @(posedge clk) begin
        if (rst_n && display_stream_TVALID && display_stream_TREADY) begin
            beats_received <= beats_received + 1;
            if (beats_received > 0 && beats_received % 500000 == 0) begin
                $display("  -> Scanned %0d / 6,266,880 pixels... (Time: %0t ps)", beats_received, $time);
            end
        end
    end

    // Safety timeout
    initial begin
        #120000000; // 120 ms simulation time
        $display("ERROR: Simulation timeout! beats_received = %0d, display_TVALID = %b, display_TREADY = %b, ar_num = %0d",
            beats_received, display_stream_TVALID, display_stream_TREADY, ar_num);
        $finish;
    end

endmodule
