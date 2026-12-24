
#ifndef DEBLOCK_TYPES_H
#define DEBLOCK_TYPES_H

#include <cstdint>
#include <ap_int.h>

// Bring in ReconstructedMb (shared type from upstream Module 10)
#include "../../common/h264_common_types.h"

// =====================================================================
// Dedicated Deblocking Fault Codes
// =====================================================================
enum DeblockFaultCode {
    DEBLOCK_FAULT_NONE                    = 0, // Normal operation
    DEBLOCK_FAULT_METADATA_UNAVAILABLE    = 1, // Sidecar metadata missing / desync
    DEBLOCK_FAULT_INVALID_BS              = 2, // Computed boundary strength outside [0,4]
    DEBLOCK_FAULT_CONTEXT_BUFFER_OVERRUN  = 3,
    DEBLOCK_FAULT_UNSUPPORTED_PARAM       = 4  // Buffer index or raster coordinate out of range
};

// =====================================================================
// Input Struct: Per-MB Deblock Metadata Sidecar
// Interface: Reconstruction (Module 10) -> Deblock (Module 11)
// =====================================================================
struct DeblockMbMetadata {
    uint32_t frame_num;
    uint16_t mb_addr;
    uint8_t  mb_x;                     // Column [0..119]
    uint8_t  mb_y;                     // Row [0..67]
    bool     is_intra;                 // true for I_4x4 and I_16x16
    bool     is_skip;                  // true for P_Skip
    uint8_t  qp;                       // Macroblock QPY [0..51]
    uint16_t nz_coeff_luma;            // 16-bit bitmask: bit k set if 4x4 luma block k has nnz > 0
    uint8_t  nz_coeff_chroma;          // 8-bit bitmask: [3:0] for Cb, [7:4] for Cr
    uint8_t  part_shape;               // 0=16x16 / skip, 1=16x8, 2=8x16, 3=8x8/8x8ref0
    int16_t  mv0_x;                    // Quarter-pel MV partition 0
    int16_t  mv0_y;
    int16_t  mv1_x;                    // Quarter-pel MV partition 1
    int16_t  mv1_y;
    uint8_t  disable_deblocking_filter_idc; // 0=enable, 1=disable, 2=disable slice edges
    int8_t   slice_alpha_c0_offset;         // 2 * slice_alpha_c0_offset_div2
    int8_t   slice_beta_offset;             // 2 * slice_beta_offset_div2
    int8_t   chroma_qp_index_offset;        // PPS chroma_qp_index_offset [-12..+12]
    int16_t  mv2_x;                         // Quarter-pel MV quadrant 2 (8x8 / P_8x8ref0)
    int16_t  mv2_y;
    int16_t  mv3_x;                         // Quarter-pel MV quadrant 3 (8x8 / P_8x8ref0)
    int16_t  mv3_y;
};

// =====================================================================
// Output Struct: Deblocked Macroblock to Module 12 (DPB Write-Back)
// Interface: Deblock (Module 11) -> DPB (Module 12)
// =====================================================================
struct DeblockedMb {
    uint32_t frame_num;
    uint16_t mb_addr;
    uint8_t  mb_x;
    uint8_t  mb_y;
    uint8_t  pixel_y[16][16];
    uint8_t  pixel_u[8][8];
    uint8_t  pixel_v[8][8];
    bool     is_last_mb;
};

// =====================================================================
// Output Struct: Deblocking Fault Report
// =====================================================================
struct DeblockFaultReport {
    uint32_t         frame_num;
    uint16_t         mb_addr;
    DeblockFaultCode fault_code;
};

// =====================================================================
// Output Struct: Deblocking Done / Commit Token
// =====================================================================
struct DeblockDoneToken {
    uint32_t frame_num;
    uint16_t mb_addr;
    bool     frame_completed;
    bool     valid;
};

// =====================================================================
// Primary Reference Standard Tables
// Verified verbatim against JM 19.1 loop_filter.h and ITU-T H.264
// =====================================================================

// Alpha threshold table for indexA [0..51] (loop_filter.h:36)
static const uint8_t ALPHA_TABLE[52] = {
    0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,
    0,  0,  0,  0,  4,  4,  5,  6,  7,  8,  9, 10,
   12, 13, 15, 17, 20, 22, 25, 28, 32, 36, 40, 45,
   50, 56, 63, 71, 80, 90,101,113,127,144,162,182,
  203,226,255,255
};

// Beta threshold table for indexB [0..51] (loop_filter.h:37)
static const uint8_t BETA_TABLE[52] = {
    0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,
    0,  0,  0,  0,  2,  2,  2,  3,  3,  3,  3,  4,
    4,  4,  6,  6,  7,  7,  8,  8,  9,  9, 10, 10,
   11, 11, 12, 12, 13, 13, 14, 14, 15, 15, 16, 16,
   17, 17, 18, 18
};

// Clipping table CLIP_TAB[indexA][bS] (loop_filter.h:38-51)
static const uint8_t CLIP_TAB[52][5] = {
  { 0, 0, 0, 0, 0},{ 0, 0, 0, 0, 0},{ 0, 0, 0, 0, 0},{ 0, 0, 0, 0, 0},
  { 0, 0, 0, 0, 0},{ 0, 0, 0, 0, 0},{ 0, 0, 0, 0, 0},{ 0, 0, 0, 0, 0},
  { 0, 0, 0, 0, 0},{ 0, 0, 0, 0, 0},{ 0, 0, 0, 0, 0},{ 0, 0, 0, 0, 0},
  { 0, 0, 0, 0, 0},{ 0, 0, 0, 0, 0},{ 0, 0, 0, 0, 0},{ 0, 0, 0, 0, 0},
  { 0, 0, 0, 0, 0},{ 0, 0, 0, 1, 1},{ 0, 0, 0, 1, 1},{ 0, 0, 0, 1, 1},
  { 0, 0, 0, 1, 1},{ 0, 0, 1, 1, 1},{ 0, 0, 1, 1, 1},{ 0, 1, 1, 1, 1},
  { 0, 1, 1, 1, 1},{ 0, 1, 1, 1, 1},{ 0, 1, 1, 1, 1},{ 0, 1, 1, 2, 2},
  { 0, 1, 1, 2, 2},{ 0, 1, 1, 2, 2},{ 0, 1, 1, 2, 2},{ 0, 1, 2, 3, 3},
  { 0, 1, 2, 3, 3},{ 0, 2, 2, 3, 3},{ 0, 2, 2, 4, 4},{ 0, 2, 3, 4, 4},
  { 0, 2, 3, 4, 4},{ 0, 3, 3, 5, 5},{ 0, 3, 4, 6, 6},{ 0, 3, 4, 6, 6},
  { 0, 4, 5, 7, 7},{ 0, 4, 5, 8, 8},{ 0, 4, 6, 9, 9},{ 0, 5, 7,10,10},
  { 0, 6, 8,11,11},{ 0, 6, 8,13,13},{ 0, 7,10,14,14},{ 0, 8,11,16,16},
  { 0, 9,12,18,18},{ 0,10,13,20,20},{ 0,11,15,23,23},{ 0,13,17,25,25}
};

// Chroma QP scale table per ITU-T H.264 Table 8-15
static const uint8_t QP_SCALE_CR[52] = {
    0,  1,  2,  3,  4,  5,  6,  7,  8,  9, 10, 11,
   12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27,
   28, 29, 29, 30, 31, 32, 32, 33, 34, 34, 35, 35, 36, 36, 37, 37,
   37, 38, 38, 38, 39, 39, 39, 39
};

#endif // DEBLOCK_TYPES_H
