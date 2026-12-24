#ifndef OUTFMT_TYPES_H
#define OUTFMT_TYPES_H

#include <cstdint>
#include <ap_int.h>
#include "../../dpb_memsys/src/dpb_types.h"

// =====================================================================
// Output Formatter & Display Pipeline Fault Codes (§7.6)
// =====================================================================
enum OutfmtFaultCode {
    OUTFMT_FAULT_NONE                = 0, // Normal operation
    OUTFMT_FAULT_CROP_PARAM_INVALID  = 1, // Parsed crop offsets imply zero or negative visible area
    OUTFMT_FAULT_LINE_UNDERRUN       = 2, // A line was not ready for scan-out
    OUTFMT_FAULT_SOF_EOL_DESYNC      = 3  // SOF/EOL timing desynchronization
};

struct OutfmtFaultReport {
    uint32_t        frame_num;
    OutfmtFaultCode fault_code;
};

// =====================================================================
// SPS Display Cropping Configuration (§7.1)
// Coded Dimensions: 1920 x 1088 for 1080p Baseline Profile
// =====================================================================
static const int CODED_FRAME_WIDTH  = 1920;
static const int CODED_FRAME_HEIGHT = 1088;

struct SpsCropConfig {
    bool     frame_cropping_flag;
    uint16_t crop_left_offset;
    uint16_t crop_right_offset;
    uint16_t crop_top_offset;
    uint16_t crop_bottom_offset;
};

// =====================================================================
// AXI4-Stream Video Egress (UG934 Standard) (§7.3)
// 24-bit Video: [7:0]=Y, [15:8]=U, [23:16]=V
// TUSER[0]: SOF (Start of Frame on line 0, col 0)
// TLAST:    EOL (End of Line on col active_w - 1)
// =====================================================================
struct AxiVideoBeat {
    ap_uint<24> tdata; // Packed 24-bit video sample (Y: [7:0], U: [15:8], V: [23:16])
    ap_uint<1>  tuser; // Bit 0: Start of Frame (SOF) strobe
    ap_uint<1>  tlast; // End of Line (EOL) strobe
    ap_uint<3>  tkeep; // Byte enable (always 0x7 for 24-bit active video)
    ap_uint<3>  tstrb; // Byte strobe (always 0x7)
};

// =====================================================================
// Diagnostic Status Registers (§7.2, §9)
// =====================================================================
struct OutfmtDiagStatus {
    uint32_t underrun_repeat_count; // 32-bit hardware frame repeat counter
    uint32_t frames_displayed_count; // Frames successfully scanned to display
    uint32_t fault_count;           // Cumulative fault events
    OutfmtFaultCode last_fault_code; // Last latched fault code
};

#endif // OUTFMT_TYPES_H
