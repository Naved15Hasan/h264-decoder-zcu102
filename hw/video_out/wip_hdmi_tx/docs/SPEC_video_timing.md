# Video Timing Specification (1080p60)

**Document Status**: **FROZEN**  
**Version**: 1.1 (Phase 1b Revision)  
**Target Standard**: CTA-861-G Video Format Identification (VIC) 16 (1920x1080p @ 59.94/60 Hz, 16:9)  
**Verification Baseline**: Primary standard CTA-861-G (Section 4, Table 2 & Table 3, Format 16); corroborated against VESA DMT and AMD LogiCORE IP Video Timing Controller (`v_tc_v6_2`).

---

## 1. Timing Summary & Constants

| Parameter | Symbol | Value | Unit | Definition / Relation |
|---|---|---|---|---|
| **Pixel Clock Frequency** | $F_{clk}$ | **148.500** | MHz | Exact: $2200 \times 1125 \times 60 \text{ Hz}$ |
| **Pixel Clock Period** | $T_{clk}$ | ~6.734 | ns | $1 / F_{clk}$ |
| **Frame Refresh Rate** | $F_v$ | **60.00** | Hz | Progressive scan |
| **Horizontal Active Video** | `H_ACTIVE` | **1920** | pixels | Active display columns |
| **Horizontal Front Porch** | `H_FRONT` | **88** | clocks | Blanking before sync pulse |
| **Horizontal Sync Pulse** | `H_SYNC` | **44** | clocks | HSync pulse duration |
| **Horizontal Back Porch** | `H_BACK` | **148** | clocks | Blanking after sync pulse |
| **Horizontal Total** | `H_TOTAL` | **2200** | clocks | `H_ACTIVE + H_FRONT + H_SYNC + H_BACK` |
| **Horizontal Sync Polarity** | `H_POL` | **Active High** | — | Positive polarity (`1` during sync) |
| **Vertical Active Video** | `V_ACTIVE` | **1080** | lines | Active display rows |
| **Vertical Front Porch** | `V_FRONT` | **4** | lines | Blanking lines before sync |
| **Vertical Sync Pulse** | `V_SYNC` | **5** | lines | VSync pulse duration |
| **Vertical Back Porch** | `V_BACK` | **36** | lines | Blanking lines after sync |
| **Vertical Total** | `V_TOTAL` | **1125** | lines | `V_ACTIVE + V_FRONT + V_SYNC + V_BACK` |
| **Vertical Sync Polarity** | `V_POL` | **Active High** | — | Positive polarity (`1` during sync) |

---

## 2. Horizontal Line Structure (Cycle-by-Cycle Coordinates)

Let horizontal pixel counter $x \in [0, 2199]$ increment every rising edge of `pixel_clk`:

| Range of $x$ | Duration | Signal State |
|---|---|---|
| `0` to `1919` | 1920 clocks | Active Video (`de = 1`, `hsync = 0`, `vsync` line-dependent) |
| `1920` to `2007` | 88 clocks | Horizontal Front Porch (`de = 0`, `hsync = 0`) |
| `2008` to `2051` | 44 clocks | Horizontal Sync Pulse (`de = 0`, `hsync = 1`) |
| `2052` to `2199` | 148 clocks | Horizontal Back Porch (`de = 0`, `hsync = 0`) |

---

## 3. Vertical Frame Structure (Line-by-Line Coordinates)

Let vertical line counter $y \in [0, 1124]$ increment at the end of each horizontal line (when $x = 2199$ wraps to $0$):

| Range of $y$ | Duration | Signal State |
|---|---|---|
| `0` to `1079` | 1080 lines | Active Video Lines (`de = 1` during $x \in [0, 1919]$, `vsync = 0`) |
| `1080` to `1083` | 4 lines | Vertical Front Porch (`de = 0`, `vsync = 0`) |
| `1084` to `1088` | 5 lines | Vertical Sync Pulse (`de = 0`, `vsync = 1`) |
| `1089` to `1124` | 36 lines | Vertical Back Porch (`de = 0`, `vsync = 0`) |

---

## 4. Native Video Generator Interface Signals

The timing generator shall output a free-running, non-throttled synchronous video stream to the pattern generator and downstream link layer:

```systemverilog
interface video_native_if (
    input  logic        pixel_clk,     // 148.5 MHz pixel clock
    input  logic        reset_n,       // Active-low synchronous reset
    output logic [11:0] x_pos,         // Pixel column index [0..2199] (or [0..1919] during active)
    output logic [11:0] y_pos,         // Pixel row index [0..1124] (or [0..1079] during active)
    output logic        de,            // Data Enable: High strictly when x < 1920 && y < 1080
    output logic        hsync,         // Active-High HSync: High strictly during x in [2008..2051]
    output logic        vsync,         // Active-High VSync: High strictly during y in [1084..1088]
    output logic        frame_start    // Single-cycle pulse at (x==0, y==0)
);
```

- **Backpressure**: There is NO backpressure (`ready` signal does not exist; display timing is continuous and free-running).
- **Latency Guarantee**: `de`, `hsync`, `vsync`, `x_pos`, and `y_pos` are registered outputs with zero inter-signal skew.
