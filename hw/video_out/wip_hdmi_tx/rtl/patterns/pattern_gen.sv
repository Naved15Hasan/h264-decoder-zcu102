// pattern_gen.sv - Multi-Mode Video Pattern Generator (RGB888)
// Generates standard SMPTE 8-bar color bars, animated motion box, solid colors, and alignment grid.
// Operates synchronously with 148.5 MHz pixel clock with 1-stage pipeline output.
`timescale 1ns / 1ps

module pattern_gen #(
    parameter int H_ACTIVE = 1920,
    parameter int V_ACTIVE = 1080
) (
    input  wire        clk,           // 148.5 MHz pixel clock
    input  wire        rst_n,         // Active-low synchronous reset

    // Upstream Video Timing Inputs
    input  wire        in_de,         // Video data enable
    input  wire        in_hsync,      // Horizontal sync pulse
    input  wire        in_vsync,      // Vertical sync pulse
    input  wire [11:0] pixel_x,       // Horizontal coordinate
    input  wire [11:0] pixel_y,       // Vertical coordinate

    // Control Configuration
    input  wire [1:0]  pattern_mode,  // 00: Color bars, 01: Bouncing box, 10: Color cycle, 11: Grid

    // Pipelined Stream Outputs
    output logic       out_de,        // Registered DE
    output logic       out_hsync,     // Registered HSync
    output logic       out_vsync,     // Registered VSync
    output logic [23:0] out_data      // RGB888 pixel data {R[7:0], G[7:0], B[7:0]}
);

    // Color Constants (RGB888)
    localparam [23:0] COLOR_WHITE   = 24'hFF_FF_FF;
    localparam [23:0] COLOR_YELLOW  = 24'hFF_FF_00;
    localparam [23:0] COLOR_CYAN    = 24'h00_FF_FF;
    localparam [23:0] COLOR_GREEN   = 24'h00_FF_00;
    localparam [23:0] COLOR_MAGENTA = 24'hFF_00_FF;
    localparam [23:0] COLOR_RED     = 24'hFF_00_00;
    localparam [23:0] COLOR_BLUE    = 24'h00_00_FF;
    localparam [23:0] COLOR_BLACK   = 24'h00_00_00;

    // Bouncing Box Dimensions & Speed
    localparam int BOX_SIZE = 64;
    localparam int BOX_MAX_X = H_ACTIVE - BOX_SIZE; // 1920 - 64 = 1856
    localparam int BOX_MAX_Y = V_ACTIVE - BOX_SIZE; // 1080 - 64 = 1016
    localparam int STEP_X = 4;
    localparam int STEP_Y = 3;

    // Animation Registers
    logic [11:0] box_x;
    logic [11:0] box_y;
    logic        dir_x; // 0: right, 1: left
    logic        dir_y; // 0: down,  1: up

    // Frame Counting for Solid Color Cycle & Animation
    logic        vsync_prev;
    logic        frame_tick;
    logic [5:0]  frame_cnt;     // 0 .. 59 frames (~1 sec at 60 Hz)
    logic [1:0]  cycle_color;   // 0: Red, 1: Green, 2: Blue, 3: White

    // Detect falling edge of vsync (start of active frame)
    assign frame_tick = (!in_vsync && vsync_prev);

    always_ff @(posedge clk) begin
        if (!rst_n) begin
            vsync_prev  <= 1'b0;
            box_x       <= 12'd100;
            box_y       <= 12'd100;
            dir_x       <= 1'b0;
            dir_y       <= 1'b0;
            frame_cnt   <= 6'd0;
            cycle_color <= 2'd0;
        end else begin
            vsync_prev <= in_vsync;

            if (frame_tick) begin
                // Update Bouncing Box Position
                // Horizontal motion
                if (!dir_x) begin
                    if (box_x >= BOX_MAX_X - STEP_X) begin
                        box_x <= BOX_MAX_X;
                        dir_x <= 1'b1;
                    end else begin
                        box_x <= box_x + STEP_X;
                    end
                end else begin
                    if (box_x <= STEP_X) begin
                        box_x <= 12'd0;
                        dir_x <= 1'b0;
                    end else begin
                        box_x <= box_x - STEP_X;
                    end
                end

                // Vertical motion
                if (!dir_y) begin
                    if (box_y >= BOX_MAX_Y - STEP_Y) begin
                        box_y <= BOX_MAX_Y;
                        dir_y <= 1'b1;
                    end else begin
                        box_y <= box_y + STEP_Y;
                    end
                end else begin
                    if (box_y <= STEP_Y) begin
                        box_y <= 12'd0;
                        dir_y <= 1'b0;
                    end else begin
                        box_y <= box_y - STEP_Y;
                    end
                end

                // Update Color Cycle (changes every 60 frames = 1 second)
                if (frame_cnt == 6'd59) begin
                    frame_cnt   <= 6'd0;
                    cycle_color <= cycle_color + 2'd1;
                end else begin
                    frame_cnt   <= frame_cnt + 6'd1;
                end
            end
        end
    end

    // Combinational Color Generation per Pixel
    logic [23:0] color_bars;
    logic [23:0] solid_color;
    logic [23:0] grid_color;
    logic [23:0] raw_pixel_data;
    logic        inside_box;

    // 1. 8-Bar SMPTE Color Bars (240 pixels per bar across 1920 active width)
    always_comb begin
        if (pixel_x < 240)        color_bars = COLOR_WHITE;
        else if (pixel_x < 480)   color_bars = COLOR_YELLOW;
        else if (pixel_x < 720)   color_bars = COLOR_CYAN;
        else if (pixel_x < 960)   color_bars = COLOR_GREEN;
        else if (pixel_x < 1200)  color_bars = COLOR_MAGENTA;
        else if (pixel_x < 1440)  color_bars = COLOR_RED;
        else if (pixel_x < 1680)  color_bars = COLOR_BLUE;
        else                      color_bars = COLOR_BLACK;
    end

    // 2. Solid Primary Color Cycle
    always_comb begin
        case (cycle_color)
            2'b00:   solid_color = COLOR_RED;
            2'b01:   solid_color = COLOR_GREEN;
            2'b10:   solid_color = COLOR_BLUE;
            default: solid_color = COLOR_WHITE;
        endcase
    end

    // 3. Alignment Crosshatch Grid (32-pixel pitch)
    wire [4:0] grid_x = pixel_x[4:0];
    wire [4:0] grid_y = pixel_y[4:0];
    always_comb begin
        if ((grid_x == 5'd0) || (grid_y == 5'd0)) begin
            grid_color = COLOR_WHITE;
        end else begin
            grid_color = 24'h10_10_10; // Dark gray background
        end
    end

    // Bouncing Box Hit Test
    always_comb begin
        inside_box = (pixel_x >= box_x) && (pixel_x < box_x + BOX_SIZE) &&
                     (pixel_y >= box_y) && (pixel_y < box_y + BOX_SIZE);
    end

    // Pattern Multiplexer
    always_comb begin
        case (pattern_mode)
            2'b00: begin
                // Standard SMPTE 8-bar Color Bars
                raw_pixel_data = color_bars;
            end
            2'b01: begin
                // Color Bars with Bouncing High-Contrast Box
                if (inside_box) begin
                    // Invert color bars inside box with high-contrast white border
                    if ((pixel_x == box_x) || (pixel_x == box_x + BOX_SIZE - 1) ||
                        (pixel_y == box_y) || (pixel_y == box_y + BOX_SIZE - 1)) begin
                        raw_pixel_data = COLOR_WHITE;
                    end else begin
                        raw_pixel_data = ~color_bars;
                    end
                end else begin
                    raw_pixel_data = color_bars;
                end
            end
            2'b10: begin
                // Solid Primary Color Cycle
                raw_pixel_data = solid_color;
            end
            2'b11: begin
                // Alignment Grid
                raw_pixel_data = grid_color;
            end
        endcase
    end

    // Output Pipeline Register (1 Cycle Latency)
    always_ff @(posedge clk) begin
        if (!rst_n) begin
            out_de    <= 1'b0;
            out_hsync <= 1'b0;
            out_vsync <= 1'b0;
            out_data  <= 24'd0;
        end else begin
            out_de    <= in_de;
            out_hsync <= in_hsync;
            out_vsync <= in_vsync;
            // Force zero during blanking (per DVI 1.0 specification)
            out_data  <= in_de ? raw_pixel_data : 24'h000000;
        end
    end

endmodule
