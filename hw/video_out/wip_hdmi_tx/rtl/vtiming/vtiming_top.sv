// vtiming_top.sv - Video Timing and Test Pattern Generator Top Module
// Integrates raster timing generator and pattern generator into a unified video source.
`timescale 1ns / 1ps

module vtiming_top #(
    parameter int H_ACTIVE = 1920,
    parameter int H_FRONT  = 88,
    parameter int H_SYNC   = 44,
    parameter int H_BACK   = 148,
    parameter int H_TOTAL  = 2200,

    parameter int V_ACTIVE = 1080,
    parameter int V_FRONT  = 4,
    parameter int V_SYNC   = 5,
    parameter int V_BACK   = 36,
    parameter int V_TOTAL  = 1125
) (
    input  wire        clk,          // 148.5 MHz pixel clock
    input  wire        rst_n,        // Active-low synchronous reset
    input  wire [1:0]  pattern_mode, // 00: Color bars, 01: Bounce box, 10: Color cycle, 11: Grid

    // Synchronous Video Stream Output (RGB888)
    output wire        vid_de,       // Video data enable (active high)
    output wire        vid_hsync,    // Horizontal sync pulse (active high)
    output wire        vid_vsync,    // Vertical sync pulse (active high)
    output wire [23:0] vid_data,     // RGB888 pixel data {R[7:0], G[7:0], B[7:0]}
    output wire        line_start,   // 1-cycle pulse at start of line
    output wire        frame_start   // 1-cycle pulse at start of frame
);

    // Internal timing nets
    wire        gen_de;
    wire        gen_hsync;
    wire        gen_vsync;
    wire        gen_line_start;
    wire        gen_frame_start;
    wire [11:0] pixel_x;
    wire [11:0] pixel_y;
    wire        h_active;
    wire        v_active;

    // 1. Video Timing Generator (CTA-861-G Format 16)
    vtiming_gen #(
        .H_ACTIVE(H_ACTIVE),
        .H_FRONT (H_FRONT),
        .H_SYNC  (H_SYNC),
        .H_BACK  (H_BACK),
        .H_TOTAL (H_TOTAL),
        .V_ACTIVE(V_ACTIVE),
        .V_FRONT (V_FRONT),
        .V_SYNC  (V_SYNC),
        .V_BACK  (V_BACK),
        .V_TOTAL (V_TOTAL)
    ) u_vtiming_gen (
        .clk        (clk),
        .rst_n      (rst_n),
        .vid_de     (gen_de),
        .vid_hsync  (gen_hsync),
        .vid_vsync  (gen_vsync),
        .pixel_x    (pixel_x),
        .pixel_y    (pixel_y),
        .h_active   (h_active),
        .v_active   (v_active),
        .frame_start(gen_frame_start),
        .line_start (gen_line_start)
    );

    // Output pipeline registers for framing strobes (matching 1-cycle pattern_gen latency)
    logic reg_line_start;
    logic reg_frame_start;

    always_ff @(posedge clk) begin
        if (!rst_n) begin
            reg_line_start  <= 1'b0;
            reg_frame_start <= 1'b0;
        end else begin
            reg_line_start  <= gen_line_start;
            reg_frame_start <= gen_frame_start;
        end
    end

    assign line_start  = reg_line_start;
    assign frame_start = reg_frame_start;

    // 2. Pattern Generator
    pattern_gen #(
        .H_ACTIVE(H_ACTIVE),
        .V_ACTIVE(V_ACTIVE)
    ) u_pattern_gen (
        .clk         (clk),
        .rst_n       (rst_n),
        .in_de       (gen_de),
        .in_hsync    (gen_hsync),
        .in_vsync    (gen_vsync),
        .pixel_x     (pixel_x),
        .pixel_y     (pixel_y),
        .pattern_mode(pattern_mode),
        .out_de      (vid_de),
        .out_hsync   (vid_hsync),
        .out_vsync   (vid_vsync),
        .out_data    (vid_data)
    );

endmodule
