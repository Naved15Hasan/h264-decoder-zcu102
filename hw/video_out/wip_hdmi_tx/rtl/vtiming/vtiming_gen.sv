// vtiming_gen.sv - 1080p60 Video Timing Generator (CTA-861-G Format 16)
// Parameterized, cycle-accurate raster timing engine for 1920x1080 @ 60 Hz.
// Target pixel clock: 148.500 MHz
`timescale 1ns / 1ps

module vtiming_gen #(
    // Horizontal Timing (pixels / clocks)
    parameter int H_ACTIVE = 1920,
    parameter int H_FRONT  = 88,
    parameter int H_SYNC   = 44,
    parameter int H_BACK   = 148,
    parameter int H_TOTAL  = 2200,

    // Vertical Timing (lines)
    parameter int V_ACTIVE = 1080,
    parameter int V_FRONT  = 4,
    parameter int V_SYNC   = 5,
    parameter int V_BACK   = 36,
    parameter int V_TOTAL  = 1125
) (
    input  wire        clk,          // 148.5 MHz pixel clock (tx_video_clk)
    input  wire        rst_n,        // Active-low synchronous reset

    // Timing Control Outputs
    output logic       vid_de,       // High during active video
    output logic       vid_hsync,    // High during horizontal sync pulse
    output logic       vid_vsync,    // High during vertical sync pulse

    // Coordinate Counters
    output logic [11:0] pixel_x,     // Horizontal counter (0 .. H_TOTAL-1)
    output logic [11:0] pixel_y,     // Vertical counter (0 .. V_TOTAL-1)

    // Synchronization Flags
    output logic       h_active,     // High during active horizontal region
    output logic       v_active,     // High during active vertical region
    output logic       frame_start,  // 1-cycle pulse at start of frame (x=0, y=0)
    output logic       line_start    // 1-cycle pulse at start of line (x=0)
);

    // Coordinate boundaries
    localparam int H_SYNC_START = H_ACTIVE + H_FRONT;              // 1920 + 88 = 2008
    localparam int H_SYNC_END   = H_SYNC_START + H_SYNC;            // 2008 + 44 = 2052
    localparam int V_SYNC_START = V_ACTIVE + V_FRONT;              // 1080 + 4  = 1084
    localparam int V_SYNC_END   = V_SYNC_START + V_SYNC;            // 1084 + 5  = 1089

    // Internal counters
    logic [11:0] h_cnt;
    logic [11:0] v_cnt;

    // Raster Scan Counters
    always_ff @(posedge clk) begin
        if (!rst_n) begin
            h_cnt <= 12'd0;
            v_cnt <= 12'd0;
        end else begin
            if (h_cnt == H_TOTAL - 1) begin
                h_cnt <= 12'd0;
                if (v_cnt == V_TOTAL - 1) begin
                    v_cnt <= 12'd0;
                end else begin
                    v_cnt <= v_cnt + 12'd1;
                end
            end else begin
                h_cnt <= h_cnt + 12'd1;
            end
        end
    end

    // Signal Generation Logic
    always_comb begin
        // Horizontal active and sync
        h_active  = (h_cnt < H_ACTIVE);
        vid_hsync = (h_cnt >= H_SYNC_START) && (h_cnt < H_SYNC_END);

        // Vertical active and sync
        v_active  = (v_cnt < V_ACTIVE);
        vid_vsync = (v_cnt >= V_SYNC_START) && (v_cnt < V_SYNC_END);

        // Active video data enable (DE) is active when both horizontal and vertical are active
        vid_de = h_active && v_active;

        // Coordinates
        pixel_x = h_cnt;
        pixel_y = v_cnt;

        // Framing strobes
        line_start  = (h_cnt == 12'd0);
        frame_start = (h_cnt == 12'd0) && (v_cnt == 12'd0);
    end

endmodule
