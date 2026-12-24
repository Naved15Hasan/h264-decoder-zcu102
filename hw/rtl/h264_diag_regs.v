`timescale 1ns / 1ps
// =============================================================================
// Top-Level Diagnostic & Fault Aggregation Register Bank (§9)
// Provides unified runtime accessibility to all 5 decoder fault domains
// and performance profiling counters via standard AXI4-Lite slave.
// =============================================================================

module h264_diag_regs #(
    parameter integer C_S_AXI_DATA_WIDTH = 32,
    parameter integer C_S_AXI_ADDR_WIDTH = 6
)(
    input  wire                                 aclk,
    input  wire                                 aresetn,

    // AXI4-Lite Slave Interface
    input  wire [C_S_AXI_ADDR_WIDTH-1:0]        s_axi_awaddr,
    input  wire                                 s_axi_awvalid,
    output wire                                 s_axi_awready,
    input  wire [C_S_AXI_DATA_WIDTH-1:0]        s_axi_wdata,
    input  wire [(C_S_AXI_DATA_WIDTH/8)-1:0]    s_axi_wstrb,
    input  wire                                 s_axi_wvalid,
    output wire                                 s_axi_wready,
    output wire [1:0]                           s_axi_bresp,
    output wire                                 s_axi_bvalid,
    input  wire                                 s_axi_bready,
    input  wire [C_S_AXI_ADDR_WIDTH-1:0]        s_axi_araddr,
    input  wire                                 s_axi_arvalid,
    output wire                                 s_axi_arready,
    output wire [C_S_AXI_DATA_WIDTH-1:0]        s_axi_rdata,
    output wire [1:0]                           s_axi_rresp,
    output wire                                 s_axi_rvalid,
    input  wire                                 s_axi_rready,

    // Fault & Event Inputs from Subsystem IPs
    input  wire [3:0]                           cavlc_fault_code_in,
    input  wire                                 cavlc_fault_valid_in,

    input  wire [1:0]                           iqit_fault_code_in,
    input  wire                                 iqit_fault_valid_in,

    input  wire [2:0]                           deblock_fault_code_in,
    input  wire                                 deblock_fault_valid_in,

    input  wire [2:0]                           dpb_fault_code_in,
    input  wire                                 dpb_fault_valid_in,

    input  wire [2:0]                           outfmt_fault_code_in,
    input  wire                                 outfmt_fault_valid_in,

    input  wire                                 underrun_repeat_pulse_in,
    input  wire                                 frame_completed_pulse_in,
    input  wire [31:0]                          mb_cycle_count_in,
    input  wire                                 mb_cycle_count_valid_in,

    // Control Outputs & Status Inputs
    input  wire                                 quiesce_busy_in,
    input  wire                                 watchdog_fault_in,
    output reg                                  soft_reset_out,
    output reg                                  clear_counters_out
);

    // Address Decoding (6-bit byte addresses)
    localparam ADDR_GLOBAL_STATUS        = 6'h00;
    localparam ADDR_CAVLC_FAULT_CODE     = 6'h04;
    localparam ADDR_CAVLC_FAULT_COUNT    = 6'h08;
    localparam ADDR_IQIT_FAULT_CODE      = 6'h0C;
    localparam ADDR_IQIT_FAULT_COUNT     = 6'h10;
    localparam ADDR_DEBLOCK_FAULT_CODE   = 6'h14;
    localparam ADDR_DEBLOCK_FAULT_COUNT  = 6'h18;
    localparam ADDR_DPB_FAULT_CODE       = 6'h1C;
    localparam ADDR_DPB_FAULT_COUNT      = 6'h20;
    localparam ADDR_OUTFMT_FAULT_CODE    = 6'h24;
    localparam ADDR_OUTFMT_FAULT_COUNT   = 6'h28;
    localparam ADDR_UNDERRUN_REPEAT_CNT  = 6'h2C;
    localparam ADDR_FRAME_COUNTER        = 6'h30;
    localparam ADDR_MB_CYCLE_COUNT_LAST  = 6'h34;
    localparam ADDR_CONTROL              = 6'h38;

    // Registers
    reg [3:0]  reg_cavlc_fault_code;
    reg [31:0] reg_cavlc_fault_count;
    reg [1:0]  reg_iqit_fault_code;
    reg [31:0] reg_iqit_fault_count;
    reg [2:0]  reg_deblock_fault_code;
    reg [31:0] reg_deblock_fault_count;
    reg [2:0]  reg_dpb_fault_code;
    reg [31:0] reg_dpb_fault_count;
    reg [2:0]  reg_outfmt_fault_code;
    reg [31:0] reg_outfmt_fault_count;
    reg [31:0] reg_underrun_repeat_count;
    reg [31:0] reg_frame_counter;
    reg [31:0] reg_mb_cycle_count_last;
    reg [31:0] reg_control;

    // AXI4-Lite Handshake Registers
    reg        axi_awready;
    reg        axi_wready;
    reg [1:0]  axi_bresp;
    reg        axi_bvalid;
    reg        axi_arready;
    reg [31:0] axi_rdata;
    reg [1:0]  axi_rresp;
    reg        axi_rvalid;

    assign s_axi_awready = axi_awready;
    assign s_axi_wready  = axi_wready;
    assign s_axi_bresp   = axi_bresp;
    assign s_axi_bvalid  = axi_bvalid;
    assign s_axi_arready = axi_arready;
    assign s_axi_rdata   = axi_rdata;
    assign s_axi_rresp   = axi_rresp;
    assign s_axi_rvalid  = axi_rvalid;

    reg        wdog_fault_sticky;

    // Global Status Bitmask
    wire [31:0] reg_global_status = {
        24'b0,
        wdog_fault_sticky,               // bit 7
        quiesce_busy_in,                 // bit 6
        (reg_underrun_repeat_count > 0), // bit 5
        (reg_outfmt_fault_code != 0),    // bit 4
        (reg_dpb_fault_code != 0),       // bit 3
        (reg_deblock_fault_code != 0),   // bit 2
        (reg_iqit_fault_code != 0),      // bit 1
        (reg_cavlc_fault_code != 0)      // bit 0
    };

    // -------------------------------------------------------------
    // Hardware Event Logging and Counter Updating
    // -------------------------------------------------------------
    // Rising-edge detection flops on counter inputs
    reg underrun_d1, dpb_fault_d1;
    wire underrun_pulse = underrun_repeat_pulse_in && !underrun_d1;
    wire dpb_fault_pulse = dpb_fault_valid_in && !dpb_fault_d1;

    always @(posedge aclk or negedge aresetn) begin
        if (!aresetn) begin
            underrun_d1  <= 1'b0;
            dpb_fault_d1 <= 1'b0;
        end else begin
            underrun_d1  <= underrun_repeat_pulse_in;
            dpb_fault_d1 <= dpb_fault_valid_in;
        end
    end

    always @(posedge aclk or negedge aresetn) begin
        if (!aresetn) begin
            reg_cavlc_fault_code       <= 4'd0;
            reg_cavlc_fault_count      <= 32'd0;
            reg_iqit_fault_code        <= 2'd0;
            reg_iqit_fault_count       <= 32'd0;
            reg_deblock_fault_code     <= 3'd0;
            reg_deblock_fault_count    <= 32'd0;
            reg_dpb_fault_code         <= 3'd0;
            reg_dpb_fault_count        <= 32'd0;
            reg_outfmt_fault_code      <= 3'd0;
            reg_outfmt_fault_count     <= 32'd0;
            reg_underrun_repeat_count  <= 32'd0;
            reg_frame_counter          <= 32'd0;
            reg_mb_cycle_count_last    <= 32'd0;
            wdog_fault_sticky          <= 1'b0;
        end else if (clear_counters_out) begin
            reg_cavlc_fault_code       <= 4'd0;
            reg_cavlc_fault_count      <= 32'd0;
            reg_iqit_fault_code        <= 2'd0;
            reg_iqit_fault_count       <= 32'd0;
            reg_deblock_fault_code     <= 3'd0;
            reg_deblock_fault_count    <= 32'd0;
            reg_dpb_fault_code         <= 3'd0;
            reg_dpb_fault_count        <= 32'd0;
            reg_outfmt_fault_code      <= 3'd0;
            reg_outfmt_fault_count     <= 32'd0;
            reg_underrun_repeat_count  <= 32'd0;
            reg_frame_counter          <= 32'd0;
            wdog_fault_sticky          <= 1'b0;
        end else begin
            if (watchdog_fault_in)
                wdog_fault_sticky <= 1'b1;
            // CAVLC
            if (cavlc_fault_valid_in && cavlc_fault_code_in != 4'd0) begin
                reg_cavlc_fault_code  <= cavlc_fault_code_in;
                if (reg_cavlc_fault_count != 32'hFFFFFFFF)
                    reg_cavlc_fault_count <= reg_cavlc_fault_count + 32'd1;
            end
            // IQIT
            if (iqit_fault_valid_in && iqit_fault_code_in != 2'd0) begin
                reg_iqit_fault_code  <= iqit_fault_code_in;
                if (reg_iqit_fault_count != 32'hFFFFFFFF)
                    reg_iqit_fault_count <= reg_iqit_fault_count + 32'd1;
            end
            // Deblock
            if (deblock_fault_valid_in && deblock_fault_code_in != 3'd0) begin
                reg_deblock_fault_code  <= deblock_fault_code_in;
                if (reg_deblock_fault_count != 32'hFFFFFFFF)
                    reg_deblock_fault_count <= reg_deblock_fault_count + 32'd1;
            end
            // DPB
            if (dpb_fault_pulse && dpb_fault_code_in != 3'd0) begin
                reg_dpb_fault_code  <= dpb_fault_code_in;
                if (reg_dpb_fault_count != 32'hFFFFFFFF)
                    reg_dpb_fault_count <= reg_dpb_fault_count + 32'd1;
            end
            // Output Formatter
            if (outfmt_fault_valid_in && outfmt_fault_code_in != 3'd0) begin
                reg_outfmt_fault_code  <= outfmt_fault_code_in;
                if (reg_outfmt_fault_count != 32'hFFFFFFFF)
                    reg_outfmt_fault_count <= reg_outfmt_fault_count + 32'd1;
            end
            // Underrun repeat (saturating at 32'hFFFFFFFF)
            if (underrun_pulse) begin
                if (reg_underrun_repeat_count != 32'hFFFFFFFF)
                    reg_underrun_repeat_count <= reg_underrun_repeat_count + 32'd1;
            end
            // Frame completed
            if (frame_completed_pulse_in) begin
                if (reg_frame_counter != 32'hFFFFFFFF)
                    reg_frame_counter <= reg_frame_counter + 32'd1;
            end
            // Performance MB cycle count
            if (mb_cycle_count_valid_in) begin
                reg_mb_cycle_count_last <= mb_cycle_count_in;
            end
        end
    end

    // -------------------------------------------------------------
    // AXI4-Lite Write Channel
    // -------------------------------------------------------------
    reg [C_S_AXI_ADDR_WIDTH-1:0] awaddr_latched;
    reg [C_S_AXI_DATA_WIDTH-1:0] wdata_latched;
    reg                          aw_received;
    reg                          w_received;

    always @(posedge aclk or negedge aresetn) begin
        if (!aresetn) begin
            axi_awready        <= 1'b0;
            axi_wready         <= 1'b0;
            axi_bvalid         <= 1'b0;
            axi_bresp          <= 2'b00;
            awaddr_latched     <= {C_S_AXI_ADDR_WIDTH{1'b0}};
            wdata_latched      <= {C_S_AXI_DATA_WIDTH{1'b0}};
            aw_received        <= 1'b0;
            w_received         <= 1'b0;
            reg_control        <= 32'd0;
            soft_reset_out     <= 1'b0;
            clear_counters_out <= 1'b0;
        end else begin
            // Auto-clear strobes
            soft_reset_out     <= 1'b0;
            clear_counters_out <= 1'b0;

            // Decoupled Write Address Handshake
            if (!aw_received && s_axi_awvalid) begin
                axi_awready    <= 1'b1;
                awaddr_latched <= s_axi_awaddr;
                aw_received    <= 1'b1;
            end else begin
                axi_awready    <= 1'b0;
            end

            // Decoupled Write Data Handshake
            if (!w_received && s_axi_wvalid) begin
                axi_wready    <= 1'b1;
                wdata_latched <= s_axi_wdata;
                w_received    <= 1'b1;
            end else begin
                axi_wready    <= 1'b0;
            end

            // Write Execution and Response Channel
            if (aw_received && w_received && !axi_bvalid) begin
                axi_bvalid <= 1'b1;
                axi_bresp  <= 2'b00; // OKAY
                if (awaddr_latched[5:0] == ADDR_CONTROL) begin
                    reg_control <= wdata_latched;
                    if (wdata_latched[0]) clear_counters_out <= 1'b1;
                    if (wdata_latched[1]) soft_reset_out     <= 1'b1;
                end
            end else if (s_axi_bready && axi_bvalid) begin
                axi_bvalid  <= 1'b0;
                aw_received <= 1'b0;
                w_received  <= 1'b0;
            end
        end
    end

    // -------------------------------------------------------------
    // AXI4-Lite Read Channel
    // -------------------------------------------------------------
    always @(posedge aclk or negedge aresetn) begin
        if (!aresetn) begin
            axi_arready <= 1'b0;
            axi_rvalid  <= 1'b0;
            axi_rresp   <= 2'b00;
            axi_rdata   <= 32'd0;
        end else begin
            if (~axi_arready && s_axi_arvalid) begin
                axi_arready <= 1'b1;
                axi_rvalid  <= 1'b1;
                axi_rresp   <= 2'b00;
                case (s_axi_araddr[5:0])
                    ADDR_GLOBAL_STATUS:       axi_rdata <= reg_global_status;
                    ADDR_CAVLC_FAULT_CODE:    axi_rdata <= {28'd0, reg_cavlc_fault_code};
                    ADDR_CAVLC_FAULT_COUNT:   axi_rdata <= reg_cavlc_fault_count;
                    ADDR_IQIT_FAULT_CODE:     axi_rdata <= {30'd0, reg_iqit_fault_code};
                    ADDR_IQIT_FAULT_COUNT:    axi_rdata <= reg_iqit_fault_count;
                    ADDR_DEBLOCK_FAULT_CODE:  axi_rdata <= {29'd0, reg_deblock_fault_code};
                    ADDR_DEBLOCK_FAULT_COUNT: axi_rdata <= reg_deblock_fault_count;
                    ADDR_DPB_FAULT_CODE:      axi_rdata <= {29'd0, reg_dpb_fault_code};
                    ADDR_DPB_FAULT_COUNT:     axi_rdata <= reg_dpb_fault_count;
                    ADDR_OUTFMT_FAULT_CODE:   axi_rdata <= {29'd0, reg_outfmt_fault_code};
                    ADDR_OUTFMT_FAULT_COUNT:  axi_rdata <= reg_outfmt_fault_count;
                    ADDR_UNDERRUN_REPEAT_CNT: axi_rdata <= reg_underrun_repeat_count;
                    ADDR_FRAME_COUNTER:       axi_rdata <= reg_frame_counter;
                    ADDR_MB_CYCLE_COUNT_LAST: axi_rdata <= reg_mb_cycle_count_last;
                    ADDR_CONTROL:             axi_rdata <= {reg_control[31:4], wdog_fault_sticky, quiesce_busy_in, reg_control[1:0]};
                    default:                  axi_rdata <= 32'hDEAD_BEEF;
                endcase
            end else begin
                axi_arready <= 1'b0;
                if (s_axi_rready && axi_rvalid) begin
                    axi_rvalid <= 1'b0;
                end
            end
        end
    end

endmodule
