// mc_edge_clamp.h — Module 09: Reference Window Coordinate Clamping
//
// Implements H.264 Clause 8.4.2.2.1 edge-replication clamping for
// the motion compensation reference window fetch.
//
// Scope: PURE COORDINATE ARITHMETIC — no AXI, DDR4, BRAM, or any
// memory interface. This function takes a reference sample coordinate
// (possibly negative or beyond frame bounds) and returns the clamped
// in-bounds coordinate whose sample should be fetched.
//
// The actual DDR4 fetch using these clamped coordinates is NOT in this
// file. This function was built and proven correct in isolation
// first, so that the DDR4 fetch engine
// calls an already-verified clamping
// primitive rather than trying to get this subtle spec-precise logic
// right simultaneously with the burst-structure challenge.
//
// Called by the reference fetch in mc_fetch_engine.cpp, not by
// motion_comp_mb16x16_top.
//
// Verification: mc_edge_clamp_tb.cpp, synthetic test matrix covering
// all four frame edges, all four corners, interior, and partial-overlap
// cases. Coordinates hand-verified against JM 19.1's own padding
// implementation (pad_ref_frame() in ldecod/src/mc_prediction.c).
//
// Status: Verified correct, integrated in mc_fetch_engine.cpp.
//
#pragma once
#include <cstdint>

// --- Frame dimension constants (H.264 coded dimensions, not display) ---
// Luma: 1920 × 1088 (120 MBs wide × 68 MBs tall × 16 px/MB)
// Chroma 4:2:0: 960 × 544
static const int MC_FRAME_LUMA_W   = 1920;
static const int MC_FRAME_LUMA_H   = 1088;
static const int MC_FRAME_CHROMA_W = 960;
static const int MC_FRAME_CHROMA_H = 544;

// --- Clamp primitives ---
// These are the only two functions needed. The template version is
// used so both luma and chroma share one implementation.

// ClampCoord: clamp a 1D coordinate to [0, max_inclusive].
// Pure combinational — no loops, no side effects.
// HLS NOTE: synthesizes to two comparators and two MUX chains.
inline int ClampCoord(int coord, int max_inclusive) {
    if (coord < 0)            return 0;
    if (coord > max_inclusive) return max_inclusive;
    return coord;
}

// ClampLumaX: clamp a luma horizontal sample coordinate.
// H.264 coded width = 1920 samples (indices 0..1919).
inline int ClampLumaX(int x) {
    return ClampCoord(x, MC_FRAME_LUMA_W - 1);
}

// ClampLumaY: clamp a luma vertical sample coordinate.
// H.264 coded height = 1088 samples (indices 0..1087).
inline int ClampLumaY(int y) {
    return ClampCoord(y, MC_FRAME_LUMA_H - 1);
}

// ClampChromaX: clamp a chroma horizontal sample coordinate.
// H.264 4:2:0 coded chroma width = 960 samples (indices 0..959).
inline int ClampChromaX(int x) {
    return ClampCoord(x, MC_FRAME_CHROMA_W - 1);
}

// ClampChromaY: clamp a chroma vertical sample coordinate.
// H.264 4:2:0 coded chroma height = 544 samples (indices 0..543).
inline int ClampChromaY(int y) {
    return ClampCoord(y, MC_FRAME_CHROMA_H - 1);
}

// --- Higher-level: clamp a 21×21 luma reference window ---
//
// Given the top-left corner of the reference window in frame
// coordinates (ref_x0, ref_y0), fill a 21×21 output array with
// clamped (row, col) coordinates for each sample position.
//
// This is the function the DDR4 fetch engine will call to determine
// the frame address of each pixel in the reference window, handling
// picture boundaries by replicating edge pixels.
//
// Output: clamped_y_coords[row][col] and clamped_x_coords[row][col]
// give the in-bounds (y, x) frame coordinates to fetch for each
// position in the 21×21 window. The actual fetch is NOT done here.
//
// H.264 §8.4.2.2.1 reference:
//   "The value of each sample refPicL[ xd + xAL ][ yd + yAL ] is
//    derived as follows:
//    ... xAL = Clip3(0, PicWidthInSamplesL − 1, xd + xAL)
//        yAL = Clip3(0, PicHeightInSamplesL − 1, yd + yAL)"
//
inline void ClampLumaWindow21x21(
    int ref_x0, int ref_y0,
    int clamped_x_coords[21][21],
    int clamped_y_coords[21][21])
{
    for (int row = 0; row < 21; ++row) {
        for (int col = 0; col < 21; ++col) {
            clamped_x_coords[row][col] = ClampLumaX(ref_x0 + col);
            clamped_y_coords[row][col] = ClampLumaY(ref_y0 + row);
        }
    }
}

// --- Higher-level: clamp a 9×9 chroma reference window ---
//
// Same principle as ClampLumaWindow21x21, for chroma.
// 9×9 = (8+1)×(8+1) pixels: the extra border pixel for half-pel
// bilinear interpolation in each dimension.
//
inline void ClampChromaWindow9x9(
    int ref_x0, int ref_y0,
    int clamped_x_coords[9][9],
    int clamped_y_coords[9][9])
{
    for (int row = 0; row < 9; ++row) {
        for (int col = 0; col < 9; ++col) {
            clamped_x_coords[row][col] = ClampChromaX(ref_x0 + col);
            clamped_y_coords[row][col] = ClampChromaY(ref_y0 + row);
        }
    }
}
