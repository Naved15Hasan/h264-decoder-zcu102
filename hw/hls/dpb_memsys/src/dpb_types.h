#ifndef DPB_TYPES_H
#define DPB_TYPES_H

#include <cstdint>
#include <ap_int.h>
#include "../../deblock/src/deblock_types.h"

// =====================================================================
// Dedicated DPB Memory Subsystem Fault Codes
// =====================================================================
enum DpbFaultCode {
    DPB_FAULT_NONE                 = 0, // Normal operation
    DPB_FAULT_SLOT_HAZARD          = 1, // Write attempted to slot currently locked for ref or display
    DPB_FAULT_AXI_RESP_ERROR       = 2, // SLVERR / DECERR from memory subsystem
    DPB_FAULT_MC_WINDOW_UNDERRUN   = 3, // Cache miss stall exceeded real-time budget
    DPB_FAULT_FIFO_OVERFLOW        = 4  // Async CDC FIFO overrun on any of 3 AXI masters
};

// =====================================================================
// Slot Roles and States for Triple-Buffer FSM
// =====================================================================
enum SlotRole {
    SLOT_ROLE_FREE           = 0, // Available to be allocated as write target
    SLOT_ROLE_ACTIVE_WRITE   = 1, // Currently being written by Deblock Write-Back
    SLOT_ROLE_LOCKED_REF     = 2, // Most recently completed frame, locked for MC read
    SLOT_ROLE_ACTIVE_DISPLAY = 3  // Currently scanning out to display
};

struct DpbSlotState {
    SlotRole role;
    uint32_t frame_num;
    bool     is_idr;
    bool     valid;
};

// =====================================================================
// Buffer Slot Address Map for the triple buffer
// Coded dimensions: 1920x1088, 4MB slot alignment
// =====================================================================
static const uint32_t DPB_SLOT_BASE_ADDR[3] = {
    0x00000000, // Buffer Slot 0
    0x00400000, // Buffer Slot 1
    0x00800000  // Buffer Slot 2
};

static const uint32_t DPB_SUBPLANE_OFFSET_Y  = 0x00000000;
static const uint32_t DPB_SUBPLANE_OFFSET_CB = 0x001FE000; // 2,088,960 bytes
static const uint32_t DPB_SUBPLANE_OFFSET_CR = 0x0027D800; // 2,611,200 bytes
static const uint32_t DPB_SLOT_SIZE          = 0x002FD000; // 3,133,440 bytes per slot

// =====================================================================
// Display Pixel Beat to Output Formatter (§2.1)
// =====================================================================
struct DpbPixelBeat {
    uint8_t  pixel_y;
    uint8_t  pixel_u;
    uint8_t  pixel_v;
    bool     sof;
    bool     eol;
    bool     eof;
    uint32_t frame_num;
    uint8_t  slot_id;
};

// =====================================================================
// Dedicated Fault Report Struct
// =====================================================================
struct DpbFaultReport {
    uint32_t     frame_num;
    uint8_t      slot_id;
    DpbFaultCode fault_code;
};

// =====================================================================
// Display VSYNC Token
// =====================================================================
struct DpbVsyncToken {
    uint32_t frame_num;
    uint8_t  slot_id;
    bool     vsync_active;
    bool     frame_repeat;
};

// =====================================================================
// MC Reference Window Request / Response (§6.5)
// =====================================================================
struct McTileRequest {
    uint32_t frame_num;
    uint16_t mb_addr;
    int16_t  ref_x;       // Integer pel coordinate in reference picture [-16..1936]
    int16_t  ref_y;       // [-16..1104]
    uint8_t  tile_w;      // e.g. 21 for 16x16 MC with 6-tap filter
    uint8_t  tile_h;      // 21
    bool     is_chroma;   // false = Luma, true = Chroma
};

struct McTileData {
    uint8_t  samples[64][64]; // Cached tile window
    uint8_t  actual_w;
    uint8_t  actual_h;
    bool     hit;
};

#endif // DPB_TYPES_H
