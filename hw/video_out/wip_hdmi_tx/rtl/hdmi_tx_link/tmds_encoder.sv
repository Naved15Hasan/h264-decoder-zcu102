// tmds_encoder.sv - DVI 1.0 Compliant 8b/10b TMDS Encoder
// Performs transition minimization and running disparity DC balancing per DVI 1.0 Section 3.2.2.
// Fully pipelined 2-stage architecture for high-frequency operation (>148.5 MHz).
`timescale 1ns / 1ps

module tmds_encoder (
    input  wire        clk,       // Pixel clock (tx_video_clk, 148.500 MHz)
    input  wire        rst_n,     // Active-low synchronous reset

    // Upstream Video Stream Inputs
    input  wire [7:0]  data_in,   // 8-bit color byte (R, G, or B)
    input  wire        c0,        // Control bit 0 (Ch0: HSync, Ch1/2: 0)
    input  wire        c1,        // Control bit 1 (Ch0: VSync, Ch1/2: 0)
    input  wire        de,        // Video Data Enable (1: active video, 0: blanking)

    // TMDS 10-bit Encoded Symbol Output
    output logic [9:0] tmds_out   // 10-bit TMDS symbol (Bit 0 transmitted first)
);

    // DVI 1.0 Control Tokens (Blanking Period)
    localparam [9:0] CTRL_TOKEN_00 = 10'b1101010100; // 0x354: (C1, C0) = (0, 0)
    localparam [9:0] CTRL_TOKEN_01 = 10'b0010101011; // 0x0AB: (C1, C0) = (0, 1)
    localparam [9:0] CTRL_TOKEN_10 = 10'b0101010100; // 0x154: (C1, C0) = (1, 0)
    localparam [9:0] CTRL_TOKEN_11 = 10'b1010101011; // 0x2AB: (C1, C0) = (1, 1)

    // =========================================================================
    // Stage 1: Transition Minimization (8-bit to 9-bit conversion)
    // =========================================================================

    // Count ones in input byte
    wire [3:0] n1_data = {3'd0, data_in[0]} + {3'd0, data_in[1]} +
                         {3'd0, data_in[2]} + {3'd0, data_in[3]} +
                         {3'd0, data_in[4]} + {3'd0, data_in[5]} +
                         {3'd0, data_in[6]} + {3'd0, data_in[7]};

    // Decision: use XNOR if ones > 4 or (ones == 4 and data[0] == 0)
    wire use_xnor = (n1_data > 4'd4) || ((n1_data == 4'd4) && (data_in[0] == 1'b0));

    // Compute XOR and XNOR candidate trees
    wire [7:0] q_xor;
    wire [7:0] q_xnor;

    assign q_xor[0] = data_in[0];
    assign q_xor[1] = q_xor[0] ^ data_in[1];
    assign q_xor[2] = q_xor[1] ^ data_in[2];
    assign q_xor[3] = q_xor[2] ^ data_in[3];
    assign q_xor[4] = q_xor[3] ^ data_in[4];
    assign q_xor[5] = q_xor[4] ^ data_in[5];
    assign q_xor[6] = q_xor[5] ^ data_in[6];
    assign q_xor[7] = q_xor[6] ^ data_in[7];

    assign q_xnor[0] = data_in[0];
    assign q_xnor[1] = q_xnor[0] ~^ data_in[1];
    assign q_xnor[2] = q_xnor[1] ~^ data_in[2];
    assign q_xnor[3] = q_xnor[2] ~^ data_in[3];
    assign q_xnor[4] = q_xnor[3] ~^ data_in[4];
    assign q_xnor[5] = q_xnor[4] ~^ data_in[5];
    assign q_xnor[6] = q_xnor[5] ~^ data_in[6];
    assign q_xnor[7] = q_xnor[6] ~^ data_in[7];

    // Compute 9-bit transition minimized word q_m
    wire [8:0] q_m_calc = use_xnor ? {1'b0, q_xnor} : {1'b1, q_xor};

    // Count ones and zeros in q_m_calc[7:0]
    wire [3:0] n1_qm_calc = {3'd0, q_m_calc[0]} + {3'd0, q_m_calc[1]} +
                            {3'd0, q_m_calc[2]} + {3'd0, q_m_calc[3]} +
                            {3'd0, q_m_calc[4]} + {3'd0, q_m_calc[5]} +
                            {3'd0, q_m_calc[6]} + {3'd0, q_m_calc[7]};
    wire [3:0] n0_qm_calc = 4'd8 - n1_qm_calc;

    // Pipeline Registers: Stage 1 -> Stage 2
    logic [8:0] s1_qm;
    logic [3:0] s1_n1;
    logic [3:0] s1_n0;
    logic       s1_c0;
    logic       s1_c1;
    logic       s1_de;

    always_ff @(posedge clk) begin
        if (!rst_n) begin
            s1_qm <= 9'd0;
            s1_n1 <= 4'd0;
            s1_n0 <= 4'd0;
            s1_c0 <= 1'b0;
            s1_c1 <= 1'b0;
            s1_de <= 1'b0;
        end else begin
            s1_qm <= q_m_calc;
            s1_n1 <= n1_qm_calc;
            s1_n0 <= n0_qm_calc;
            s1_c0 <= c0;
            s1_c1 <= c1;
            s1_de <= de;
        end
    end

    // =========================================================================
    // Stage 2: DC Balancing & Running Disparity Tracking (9b to 10b conversion)
    // =========================================================================

    // Signed running disparity counter: bounds are [-8, +8], 5 bits signed is sufficient
    logic signed [4:0] disparity;

    // Disparity difference in Stage 2
    wire signed [4:0] diff_n1_n0 = $signed({1'b0, s1_n1}) - $signed({1'b0, s1_n0}); // N1 - N0
    wire signed [4:0] diff_n0_n1 = $signed({1'b0, s1_n0}) - $signed({1'b0, s1_n1}); // N0 - N1

    always_ff @(posedge clk) begin
        if (!rst_n) begin
            disparity <= 5'sd0;
            tmds_out  <= CTRL_TOKEN_00;
        end else if (!s1_de) begin
            // -----------------------------------------------------------------
            // Control Period (DE == 0): Reset running disparity to 0
            // -----------------------------------------------------------------
            disparity <= 5'sd0;
            case ({s1_c1, s1_c0})
                2'b00:   tmds_out <= CTRL_TOKEN_00;
                2'b01:   tmds_out <= CTRL_TOKEN_01;
                2'b10:   tmds_out <= CTRL_TOKEN_10;
                default: tmds_out <= CTRL_TOKEN_11;
            endcase
        end else begin
            // -----------------------------------------------------------------
            // Active Video Period (DE == 1): DC Balance Algorithm
            // -----------------------------------------------------------------
            if ((disparity == 5'sd0) || (s1_n1 == s1_n0)) begin
                // Case 1: Disparity is zero, or equal number of 1s and 0s
                if (s1_qm[8] == 1'b0) begin
                    tmds_out  <= {1'b1, 1'b0, ~s1_qm[7:0]};
                    disparity <= disparity + diff_n0_n1;
                end else begin
                    tmds_out  <= {1'b0, 1'b1, s1_qm[7:0]};
                    disparity <= disparity + diff_n1_n0;
                end
            end else if (((disparity > 5'sd0) && (s1_n1 > s1_n0)) ||
                         ((disparity < 5'sd0) && (s1_n0 > s1_n1))) begin
                // Case 2: Disparity and data have same sign -> invert data to balance
                tmds_out  <= {1'b1, s1_qm[8], ~s1_qm[7:0]};
                disparity <= disparity + (s1_qm[8] ? 5'sd2 : 5'sd0) + diff_n0_n1;
            end else begin
                // Case 3: Disparity and data have opposite sign -> keep data unchanged
                tmds_out  <= {1'b0, s1_qm[8], s1_qm[7:0]};
                disparity <= disparity - (~s1_qm[8] ? 5'sd2 : 5'sd0) + diff_n1_n0;
            end
        end
    end

endmodule
