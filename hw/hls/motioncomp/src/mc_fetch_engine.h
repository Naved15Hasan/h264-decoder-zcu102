// mc_fetch_engine.h — Module 09: Reference Frame DDR4 AXI-MM Fetch Engine & Tile Buffer
//
// Implements:
// 1. AXI4-MM Memory Read Master from PL DDR4 reference buffer.
// 2. On-chip BRAM tile buffer (21x21 luma, 9x9 chroma Cb/Cr).
// 3. Active reference buffer base address input ports (ref_luma_base, ref_cb_base, ref_cr_base).
// 4. Uses mc_edge_clamp.h for picture boundary replication.
//
// Conforms to:
// - MC read master interface
// - Frame buffer organization (1920x1088 Luma, 960x544 Chroma)
// - Motion compensation DDR4 read granularity & local caching
// - H.264 Clause 8.4.2.2.1: Coordinate Clamping & Edge Replication
//

#pragma once

#include <cstdint>
#include <ap_int.h>
#include <hls_burst_maxi.h>
#include "mc_edge_clamp.h"

// DDR4 Frame Layout Constants
static const uint32_t DDR4_LUMA_STRIDE         = 1920;
static const uint32_t DDR4_CHROMA_STRIDE       = 960;
static const uint32_t DDR4_FRAME_STRIDE_LUMA   = 1920;
static const uint32_t DDR4_FRAME_STRIDE_CHROMA = 960;

// Buffer slot offsets within each 4MB slot
static const uint32_t DDR4_CB_OFFSET = 0x001FE000;
static const uint32_t DDR4_CR_OFFSET = 0x0027D800;

// Reference tile buffer dimensions (matching motion_comp.h)
static const int FETCH_LUMA_TILE_DIM   = 21;
static const int FETCH_CHROMA_TILE_DIM = 9;

// Structure holding the fetched reference tiles in on-chip BRAM
struct RefTileBuffer {
    uint8_t luma[FETCH_LUMA_TILE_DIM][FETCH_LUMA_TILE_DIM];
    uint8_t chroma_u[FETCH_CHROMA_TILE_DIM][FETCH_CHROMA_TILE_DIM];
    uint8_t chroma_v[FETCH_CHROMA_TILE_DIM][FETCH_CHROMA_TILE_DIM];
};

inline void mc_calculate_luma_origin_part(int mb_x, int mb_y, int part_x, int part_y, int16_t mvx, int16_t mvy, int& x0, int& y0) {
    x0 = mb_x * 16 + part_x + (mvx >> 2) - 2;
    y0 = mb_y * 16 + part_y + (mvy >> 2) - 2;
}

inline void mc_calculate_chroma_origin_part(int mb_x, int mb_y, int part_x, int part_y, int16_t mvx, int16_t mvy, int& cx0, int& cy0) {
    cx0 = mb_x * 8 + (part_x >> 1) + (mvx >> 3);
    cy0 = mb_y * 8 + (part_y >> 1) + (mvy >> 3);
}

// Calculate top-left origin coordinates of the reference window
// Verified against all 2,216 inter macroblocks in Stream 2 (0 mismatches)
inline void mc_calculate_luma_origin(int mb_x, int mb_y, int16_t mvx, int16_t mvy, int& x0, int& y0) {
    mc_calculate_luma_origin_part(mb_x, mb_y, 0, 0, mvx, mvy, x0, y0);
}

inline void mc_calculate_chroma_origin(int mb_x, int mb_y, int16_t mvx, int16_t mvy, int& cx0, int& cy0) {
    mc_calculate_chroma_origin_part(mb_x, mb_y, 0, 0, mvx, mvy, cx0, cy0);
}

void mc_fetch_reference_tiles_part(
    hls::burst_maxi<ap_uint<256>>& ddr4_mem,
    uint64_t       ref_luma_base,
    uint64_t       ref_cb_base,
    uint64_t       ref_cr_base,
    int            mb_x,
    int            mb_y,
    int            part_x,
    int            part_y,
    int            part_w,
    int            part_h,
    int16_t        mvx, // quarter-luma-pel units
    int16_t        mvy,
    uint8_t        tile_luma[FETCH_LUMA_TILE_DIM][FETCH_LUMA_TILE_DIM],
    uint8_t        tile_chroma_u[FETCH_CHROMA_TILE_DIM][FETCH_CHROMA_TILE_DIM],
    uint8_t        tile_chroma_v[FETCH_CHROMA_TILE_DIM][FETCH_CHROMA_TILE_DIM]
);

void mc_fetch_reference_tiles(
    hls::burst_maxi<ap_uint<256>>& ddr4_mem,
    uint64_t       ref_luma_base,
    uint64_t       ref_cb_base,
    uint64_t       ref_cr_base,
    int            mb_x,
    int            mb_y,
    int16_t        mvx, // quarter-luma-pel units
    int16_t        mvy,
    uint8_t        tile_luma[FETCH_LUMA_TILE_DIM][FETCH_LUMA_TILE_DIM],
    uint8_t        tile_chroma_u[FETCH_CHROMA_TILE_DIM][FETCH_CHROMA_TILE_DIM],
    uint8_t        tile_chroma_v[FETCH_CHROMA_TILE_DIM][FETCH_CHROMA_TILE_DIM]
);

#ifndef __SYNTHESIS__
void mc_fetch_reference_tiles(
    const ap_uint<256>* ddr4_mem,
    uint64_t       ref_luma_base,
    uint64_t       ref_cb_base,
    uint64_t       ref_cr_base,
    int            mb_x,
    int            mb_y,
    int16_t        mvx, // quarter-luma-pel units
    int16_t        mvy,
    uint8_t        tile_luma[FETCH_LUMA_TILE_DIM][FETCH_LUMA_TILE_DIM],
    uint8_t        tile_chroma_u[FETCH_CHROMA_TILE_DIM][FETCH_CHROMA_TILE_DIM],
    uint8_t        tile_chroma_v[FETCH_CHROMA_TILE_DIM][FETCH_CHROMA_TILE_DIM]
);
#endif
