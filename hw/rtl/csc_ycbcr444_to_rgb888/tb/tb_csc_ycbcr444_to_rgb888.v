`timescale 1ns / 1ps
// =============================================================================
// Testbench: tb_csc_ycbcr444_to_rgb888
// Verifies:
//   1. Exact BT.709 Q10 equation + rounding + [0..255] clamping on corners,
//      white/black/gray/primaries, sub-range (<16) and super-range (>235/240).
//   2. Pseudo-random pixels (covering frame boundaries, SOF/EOL, idle gaps).
//   3. Aggressive AXI4-Stream backpressure stalls (m_axis_tready 0/1 patterns)
//      confirming zero dropped/duplicated/reordered pixels and SOF/EOL integrity.
// =============================================================================

module tb_csc_ycbcr444_to_rgb888;

    reg         aclk = 1'b0;
    reg         aresetn = 1'b0;
    reg  [23:0] s_axis_tdata = 24'd0;
    reg         s_axis_tvalid = 1'b0;
    wire        s_axis_tready;
    reg         s_axis_tuser = 1'b0;
    reg         s_axis_tlast = 1'b0;

    wire [23:0] m_axis_tdata;
    wire        m_axis_tvalid;
    reg         m_axis_tready = 1'b1;
    wire        m_axis_tuser;
    wire        m_axis_tlast;

    always #3.367 aclk = ~aclk; // ~148.5 MHz

    csc_ycbcr444_to_rgb888 dut (
        .aclk(aclk),
        .aresetn(aresetn),
        .s_axis_tdata(s_axis_tdata),
        .s_axis_tvalid(s_axis_tvalid),
        .s_axis_tready(s_axis_tready),
        .s_axis_tuser(s_axis_tuser),
        .s_axis_tlast(s_axis_tlast),
        .m_axis_tdata(m_axis_tdata),
        .m_axis_tvalid(m_axis_tvalid),
        .m_axis_tready(m_axis_tready),
        .m_axis_tuser(m_axis_tuser),
        .m_axis_tlast(m_axis_tlast)
    );

    localparam integer NUM_PIXELS = 4096;
    reg [23:0] in_vec_tdata  [0:NUM_PIXELS-1];
    reg        in_vec_tuser  [0:NUM_PIXELS-1];
    reg        in_vec_tlast  [0:NUM_PIXELS-1];
    reg [23:0] exp_vec_tdata [0:NUM_PIXELS-1];
    reg        exp_vec_tuser [0:NUM_PIXELS-1];
    reg        exp_vec_tlast [0:NUM_PIXELS-1];

    function [23:0] golden_bt709_q10;
        input [7:0] y;
        input [7:0] u;
        input [7:0] v;
        integer dy, du, dv, r, g, b;
        begin
            dy = $signed({1'b0, y}) - 16;
            du = $signed({1'b0, u}) - 128;
            dv = $signed({1'b0, v}) - 128;
            r = (1192 * dy + 1836 * dv + 512) >>> 10;
            g = (1192 * dy -  218 * du - 546 * dv + 512) >>> 10;
            b = (1192 * dy + 2163 * du + 512) >>> 10;
            if (r < 0) r = 0; else if (r > 255) r = 255;
            if (g < 0) g = 0; else if (g > 255) g = 255;
            if (b < 0) b = 0; else if (b > 255) b = 255;
            golden_bt709_q10 = {r[7:0], g[7:0], b[7:0]};
        end
    endfunction

    integer idx, tx_idx, rx_idx, errors, cyc, lfsr;
    integer max_abs_rgb_err;
    reg [7:0] yy, uu, vv;

    task push_vec;
        input integer i;
        input [7:0] y;
        input [7:0] u;
        input [7:0] v;
        input       sof;
        input       eol;
        begin
            in_vec_tdata[i]  = {v, u, y};
            in_vec_tuser[i]  = sof;
            in_vec_tlast[i]  = eol;
            exp_vec_tdata[i] = golden_bt709_q10(y, u, v);
            exp_vec_tuser[i] = sof;
            exp_vec_tlast[i] = eol;
        end
    endtask

    initial begin
        // Directed corner cases (indices 0..15)
        push_vec(0,  8'd16,  8'd128, 8'd128, 1'b1, 1'b0); // BT.709 Limited Black -> (0,0,0), SOF=1
        push_vec(1,  8'd235, 8'd128, 8'd128, 1'b0, 1'b0); // BT.709 Limited White -> (255,255,255)
        push_vec(2,  8'd63,  8'd102, 8'd240, 1'b0, 1'b0); // Saturated Red
        push_vec(3,  8'd173, 8'd42,  8'd26,  1'b0, 1'b0); // Saturated Green
        push_vec(4,  8'd32,  8'd240, 8'd118, 1'b0, 1'b0); // Saturated Blue
        push_vec(5,  8'd0,   8'd0,   8'd0,   1'b0, 1'b0); // Negative underflow clamp
        push_vec(6,  8'd255, 8'd255, 8'd255, 1'b0, 1'b0); // Positive overflow clamp
        push_vec(7,  8'd0,   8'd128, 8'd255, 1'b0, 1'b0); // R>0, G<0, B<0 clamp mix
        push_vec(8,  8'd255, 8'd16,  8'd16,  1'b0, 1'b0); // Green overflow
        push_vec(9,  8'd16,  8'd240, 8'd16,  1'b0, 1'b0); // Max Cb, min Cr
        push_vec(10, 8'd235, 8'd16,  8'd240, 1'b0, 1'b0); // Min Cb, max Cr
        push_vec(11, 8'd126, 8'd128, 8'd128, 1'b0, 1'b0); // Neutral gray
        push_vec(12, 8'd18,  8'd129, 8'd127, 1'b0, 1'b0); // Near-black rounding
        push_vec(13, 8'd234, 8'd127, 8'd129, 1'b0, 1'b0); // Near-white rounding
        push_vec(14, 8'd100, 8'd200, 8'd50,  1'b0, 1'b0); // Arbitrary midtone
        push_vec(15, 8'd200, 8'd50,  8'd200, 1'b0, 1'b1); // EOL=1

        // 4080 pseudo-random pixels across simulated 64x64 frame rows
        lfsr = 32'hACE1_B709;
        for (idx = 16; idx < NUM_PIXELS; idx = idx + 1) begin
            lfsr = {lfsr[30:0], lfsr[31] ^ lfsr[21] ^ lfsr[1] ^ lfsr[0]};
            yy = lfsr[7:0];
            uu = lfsr[15:8];
            vv = lfsr[23:16];
            push_vec(idx, yy, uu, vv, ((idx % 256) == 0), ((idx % 64) == 63));
        end

        aresetn       = 1'b0;
        s_axis_tvalid = 1'b0;
        s_axis_tdata  = 24'd0;
        s_axis_tuser  = 1'b0;
        s_axis_tlast  = 1'b0;
        m_axis_tready = 1'b1;

        repeat (5) @(posedge aclk);
        aresetn = 1'b1;
        @(posedge aclk);

        tx_idx = 0;
        rx_idx = 0;
        errors = 0;
        cyc    = 0;
        max_abs_rgb_err = 0;

        while (rx_idx < NUM_PIXELS && cyc < 50000) begin
            // Present inputs before posedge (AXI4-Stream compliant: never drop tvalid mid-transfer)
            @(negedge aclk);
            if (tx_idx < 1024) begin
                m_axis_tready = 1'b1;
            end else if (tx_idx < 2560) begin
                m_axis_tready = ((cyc % 5) != 0) && ((cyc % 7) != 1) && !((cyc % 29) >= 10 && (cyc % 29) <= 13);
            end else begin
                m_axis_tready = (((cyc * 13 + 7) % 4) != 0);
            end

            if (!s_axis_tvalid) begin
                if (tx_idx < NUM_PIXELS && !(tx_idx >= 1024 && ((cyc % 11) == 3))) begin
                    s_axis_tvalid = 1'b1;
                    s_axis_tdata  = in_vec_tdata[tx_idx];
                    s_axis_tuser  = in_vec_tuser[tx_idx];
                    s_axis_tlast  = in_vec_tlast[tx_idx];
                end
            end

            // Sample both interfaces AT posedge (pre-NBA active region, exact clock edge)
            @(posedge aclk);
            if (m_axis_tvalid && m_axis_tready) begin
                if (m_axis_tdata !== exp_vec_tdata[rx_idx] ||
                    m_axis_tuser !== exp_vec_tuser[rx_idx] ||
                    m_axis_tlast !== exp_vec_tlast[rx_idx]) begin
                    $display("ERROR idx=%0d in_vuy=%h got_rgb=%h exp_rgb=%h got_ul=%b%b exp_ul=%b%b",
                             rx_idx, in_vec_tdata[rx_idx], m_axis_tdata, exp_vec_tdata[rx_idx],
                             m_axis_tuser, m_axis_tlast, exp_vec_tuser[rx_idx], exp_vec_tlast[rx_idx]);
                    errors = errors + 1;
                end
                rx_idx = rx_idx + 1;
            end
            if (s_axis_tvalid && s_axis_tready) begin
                tx_idx = tx_idx + 1;
                #0;
                // Advance or insert gap cleanly after accepted beat
                if (tx_idx < NUM_PIXELS && !(tx_idx >= 1024 && ((cyc % 11) == 3))) begin
                    s_axis_tdata = in_vec_tdata[tx_idx];
                    s_axis_tuser = in_vec_tuser[tx_idx];
                    s_axis_tlast = in_vec_tlast[tx_idx];
                end else begin
                    s_axis_tvalid = 1'b0;
                    s_axis_tdata  = 24'd0;
                    s_axis_tuser  = 1'b0;
                    s_axis_tlast  = 1'b0;
                end
            end
            cyc = cyc + 1;
        end

        if (rx_idx != NUM_PIXELS || tx_idx != NUM_PIXELS) begin
            $display("ERROR: Incomplete transfer tx=%0d rx=%0d expected=%0d", tx_idx, rx_idx, NUM_PIXELS);
            errors = errors + 1;
        end

        $display("============================================================");
        $display("CSC BT.709 YCbCr 4:4:4 -> RGB888 XSim Unit Verification");
        $display("  Total Pixels Verified : %0d", rx_idx);
        $display("  Cycles Elapsed        : %0d (with backpressure + gaps)", cyc);
        $display("  Errors                : %0d", errors);
        if (errors == 0)
            $display("RESULT: PASS (4096/4096 bit-exact vs Q10 BT.709 golden)");
        else
            $display("RESULT: FAIL (%0d errors)", errors);
        $display("============================================================");
        if (errors != 0) $fatal(1, "CSC verification failed");
        $finish;
    end

endmodule
