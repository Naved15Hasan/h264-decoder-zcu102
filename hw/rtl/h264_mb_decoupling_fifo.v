`timescale 1ns / 1ps
// =============================================================================
// AMD Zynq UltraScale+ ZCU102 High-Performance AXI4-Stream Decoupling FIFO
// Target Board: AMD Zynq UltraScale+ ZCU102 (xczu9eg-ffvb1156-2-e)
// Clock Domain: 200.0 MHz Pipeline Core Domain
// Parameterized: DATA_WIDTH (e.g. 3360b for FIFO 1, 3168b for FIFO 2), DEPTH (default 128)
// Memory Primitive: Inferred Block RAM (RAMB36E2) with Registered Egress
// Features: Standard AXI4-Stream handshake, Zero-Bubble Skid Buffer, Zero-Drop Backpressure
// =============================================================================

module h264_mb_decoupling_fifo #(
    parameter integer DATA_WIDTH = 3360,
    parameter integer DEPTH      = 128
)(
    input  wire                  clk,
    input  wire                  rst_n,

    // AXI4-Stream Slave Interface (Ingress)
    input  wire [DATA_WIDTH-1:0] s_axis_tdata,
    input  wire                  s_axis_tvalid,
    output wire                  s_axis_tready,

    // AXI4-Stream Master Interface (Egress)
    output reg  [DATA_WIDTH-1:0] m_axis_tdata,
    output reg                   m_axis_tvalid,
    input  wire                  m_axis_tready,

    // Occupancy & Status Telemetry
    output wire [$clog2(DEPTH):0] count,
    output wire                  empty,
    output wire                  full,
    output wire                  almost_full
);

    localparam integer ADDR_WIDTH = $clog2(DEPTH);

    // -------------------------------------------------------------
    // Block RAM Storage Matrix (Inferred RAMB36E2 on UltraScale+)
    // -------------------------------------------------------------
    (* ram_style = "block" *) reg [DATA_WIDTH-1:0] mem [0:DEPTH-1];

    reg [ADDR_WIDTH-1:0]   wr_ptr;
    reg [ADDR_WIDTH-1:0]   rd_ptr;
    reg [ADDR_WIDTH:0]     ram_count;

    // Synchronous BRAM Read Output Register
    reg [DATA_WIDTH-1:0]   ram_dout;

    // Output Skid Buffer Stage
    reg [DATA_WIDTH-1:0]   skid_data;
    reg                    skid_valid;
    reg                    in_flight;

    // -------------------------------------------------------------
    // Handshake & Flow Control Signals
    // -------------------------------------------------------------
    wire s_fire = s_axis_tvalid && s_axis_tready;
    wire m_fire = m_axis_tvalid && m_axis_tready;

    // Total FIFO occupancy across BRAM, in-flight pipeline, and output registers
    wire [$clog2(DEPTH):0] total_count = ram_count + 
                                         (m_axis_tvalid ? 1'b1 : 1'b0) + 
                                         (skid_valid    ? 1'b1 : 1'b0) + 
                                         (in_flight     ? 1'b1 : 1'b0);

    assign count       = total_count;
    assign empty       = (total_count == {($clog2(DEPTH)+1){1'b0}});
    assign full        = (total_count >= DEPTH);
    assign almost_full = (total_count >= (DEPTH - 2));

    // s_axis_tready asserts when FIFO has room for at least one more macroblock
    assign s_axis_tready = (total_count < DEPTH);

    // Condition to issue a read request to Block RAM
    wire can_read = (!skid_valid && (!in_flight || m_axis_tready || !m_axis_tvalid)) ||
                    (skid_valid && m_axis_tready);
    wire ram_read_en = can_read && (ram_count > {($clog2(DEPTH)+1){1'b0}});

    // -------------------------------------------------------------
    // Write Port: Push into Block RAM
    // -------------------------------------------------------------
    always @(posedge clk) begin
        if (s_fire) begin
            mem[wr_ptr] <= s_axis_tdata;
        end
    end

    // -------------------------------------------------------------
    // Read Port: Synchronous BRAM Read into Output Register
    // -------------------------------------------------------------
    always @(posedge clk) begin
        if (ram_read_en) begin
            ram_dout <= mem[rd_ptr];
        end
    end

    // -------------------------------------------------------------
    // Pointer and Occupancy Tracking
    // -------------------------------------------------------------
    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            wr_ptr    <= {ADDR_WIDTH{1'b0}};
            rd_ptr    <= {ADDR_WIDTH{1'b0}};
            ram_count <= {($clog2(DEPTH)+1){1'b0}};
        end else begin
            if (s_fire) begin
                wr_ptr <= wr_ptr + 1'b1;
            end
            if (ram_read_en) begin
                rd_ptr <= rd_ptr + 1'b1;
            end

            case ({s_fire, ram_read_en})
                2'b10: ram_count <= ram_count + 1'b1;
                2'b01: ram_count <= ram_count - 1'b1;
                default: ; // 2'b00 or 2'b11: net zero change
            endcase
        end
    end

    // -------------------------------------------------------------
    // Egress Skid Buffer & Output Register FSM
    // Guarantees clean timing closure at 200 MHz (all outputs registered)
    // and zero-bubble/zero-drop under downstream backpressure.
    // -------------------------------------------------------------
    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            m_axis_tdata  <= {DATA_WIDTH{1'b0}};
            m_axis_tvalid <= 1'b0;
            skid_data     <= {DATA_WIDTH{1'b0}};
            skid_valid    <= 1'b0;
            in_flight     <= 1'b0;
        end else begin
            // Track in-flight read from BRAM
            in_flight <= ram_read_en;

            if (in_flight) begin
                if (m_axis_tvalid && !m_axis_tready) begin
                    // Downstream stall: capture in-flight word in skid buffer
                    skid_data  <= ram_dout;
                    skid_valid <= 1'b1;
                end else begin
                    // Downstream accepting (or output empty): forward directly to m_axis
                    m_axis_tdata  <= ram_dout;
                    m_axis_tvalid <= 1'b1;
                end
            end else if (m_fire) begin
                // Consumer accepted current word, no new word emerging from BRAM this cycle
                if (skid_valid) begin
                    m_axis_tdata  <= skid_data;
                    m_axis_tvalid <= 1'b1;
                    skid_valid    <= 1'b0;
                end else begin
                    m_axis_tvalid <= 1'b0;
                end
            end
        end
    end

endmodule
