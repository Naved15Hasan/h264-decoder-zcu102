`timescale 1ns / 1ps

module outfmt_framing_sanitizer #(
    parameter integer ACTIVE_WIDTH  = 1920,
    parameter integer ACTIVE_HEIGHT = 1080
)(
    input  wire        clk,
    input  wire        rst_n,
    input  wire        vsync_token_pulse, // VSYNC strobe from VTC
    
    // Ingress from outfmt_ip_top raw 64-bit bus
    input  wire [63:0] raw_tdata,
    input  wire        raw_tvalid,
    output wire        raw_tready,
    
    // Egress UG934 AXI4-Stream Video facing v_axi4s_vid_out
    output reg  [23:0] axis_tdata,
    output reg         axis_tvalid,
    input  wire        axis_tready,
    output reg         axis_tuser,        // SOF
    output reg         axis_tlast,        // EOL
    
    // Diagnostic Telemetry
    output reg         desync_fault_pulse
);

    reg [11:0] col_cnt;
    reg [11:0] row_cnt;
    reg        frame_active;

    assign raw_tready = axis_tready;

    wire handshake = raw_tvalid && raw_tready;
    wire raw_sof   = raw_tdata[32];
    wire raw_eol   = raw_tdata[40];

    // Expected framing boundaries
    wire exp_sof = (col_cnt == 12'd0 && row_cnt == 12'd0);
    wire exp_eol = (col_cnt == ACTIVE_WIDTH - 1);

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            col_cnt            <= 12'd0;
            row_cnt            <= 12'd0;
            frame_active       <= 1'b0;
            axis_tdata         <= 24'd0;
            axis_tvalid        <= 1'b0;
            axis_tuser         <= 1'b0;
            axis_tlast         <= 1'b0;
            desync_fault_pulse <= 1'b0;
        end else begin
            desync_fault_pulse <= 1'b0;

            if (vsync_token_pulse) begin
                col_cnt      <= 12'd0;
                row_cnt      <= 12'd0;
                frame_active <= 1'b1;

                if (handshake) begin
                    axis_tdata  <= raw_tdata[23:0];
                    axis_tvalid <= 1'b1;
                    axis_tuser  <= 1'b1; // First beat of new frame is SOF
                    axis_tlast  <= (ACTIVE_WIDTH == 1);

                    if (raw_sof != 1'b1) begin
                        desync_fault_pulse <= 1'b1;
                    end

                    col_cnt <= (ACTIVE_WIDTH == 1) ? 12'd0 : 12'd1;
                end else if (axis_tready) begin
                    axis_tvalid <= 1'b0;
                    axis_tuser  <= 1'b0;
                    axis_tlast  <= 1'b0;
                end
            end else if (handshake) begin
                axis_tdata  <= raw_tdata[23:0];
                axis_tvalid <= 1'b1;

                // Regenerated compliant strobes
                axis_tuser <= exp_sof;
                axis_tlast <= exp_eol;

                // Cross-check against HLS raw bits [32] and [40]
                if ((raw_sof != exp_sof) || (raw_eol != exp_eol)) begin
                    desync_fault_pulse <= 1'b1;
                end

                // Coordinate increment
                if (col_cnt == ACTIVE_WIDTH - 1) begin
                    col_cnt <= 12'd0;
                    if (row_cnt == ACTIVE_HEIGHT - 1) begin
                        row_cnt      <= 12'd0;
                        frame_active <= 1'b0;
                    end else begin
                        row_cnt <= row_cnt + 12'd1;
                    end
                end else begin
                    col_cnt <= col_cnt + 12'd1;
                end
            end else if (axis_tready) begin
                axis_tvalid <= 1'b0;
                axis_tuser  <= 1'b0;
                axis_tlast  <= 1'b0;
            end
        end
    end

endmodule
