// motion_comp.h -- Module 09: Motion Compensation
//
// Scope: H.264 BASELINE profile -> P-slices only, single reference list
// (list 0), no B-slices, no weighted prediction. This matches the decoder
// this module targets.
//
// Two gaps this module surfaces relative to
// the original CAVLC/IQIT interface definition:
//
// GAP 1 -- MV reconstruction ownership. The ownership
// table assigns "mvd_l0" parsing to CAVLC_IP, but motion vector
// PREDICTION (the median-of-neighbors mvp calculation combined with mvd to
// get the actual MV, H.264 8.4.1) is not assigned to anyone. It cannot be
// CAVLC_IP's job in any realistic hardware mapping (it needs geometric
// neighbor-MB context, not bitstream syntax), so this module takes
// ownership of MV reconstruction and requires mvd_l0 + neighbor MV history
// as an input. That input path does not exist in the frozen interfaces
// today.
//
// GAP 2 -- reference frame fetch. The ownership table says MC "uses
// post-deblock reference frames from DDR4" but no burst/tile-cache design
// existed when this module was written.
// This module includes a minimal tile-cache interface as a starting point,
// explicitly flagged as unverified against real AXI/MIG timing.
//
// AREA-FIX PASS (2026-09-22): motion_comp_mb16x16_top's port list changed
// from a single MbPrediction& struct output to raw per-plane arrays +
// split scalar outputs (frame_num_out/mb_addr_out/is_intra_out/mv_out).
// Two reasons: (1) MbPrediction as one flat port was a 3121-bit
// combinational bus that fed a `complete`-partitioned local copy --
// dominant LUT contributor in csynth (hundreds of select_ln221_* muxes,
// in the csynth report); splitting the
// planes lets each map to BRAM independently instead of forcing one wide
// mux structure. (2) matches how motion_comp_tb.cpp already calls this
// function. MbPrediction itself (from h264_common_types.h) is unchanged
// and still used elsewhere (e.g. Module 08's intra path) -- this module
// just no longer builds one directly as its own output port.
#pragma once

#include <cstdint>
#include "../../common/hls_compat.h"
#include "../../common/h264_common_types.h"

// Quarter-pel motion vector, luma units (chroma derives its own 1/8-pel
// position from this per H.264 8.4.1.4).
struct MotionVector {
    int16_t mvx; // quarter-luma-pel units
    int16_t mvy;
};

// NEW / NOT YET SOURCED: see GAP 1 above.
//
// REVISED (post-validation):
// H.264 8.4.1.3.1's ref-idx-match override was previously
// unimplemented -- ReconstructMv did unconditional median-of-neighbors.
// Validated against all 597 real P_L0_16x16 MBs in Stream 2 (597/597
// match) using the corrected rule below. This struct now carries fully
// RESOLVED per-neighbor (mv, ref_idx) pairs -- resolution (intra folding
// to (0,0)/-1, and top-left-for-top-right substitution on GEOMETRIC
// absence only, never on intra) happens at the caller (build_mv_pred_input
// in jm_verify_mc.cpp / the equivalent RTL-side neighbor-fetch logic),
// not inside ReconstructMv itself. This also retires the old
// left_avail/top_avail/top_right_avail booleans, which conflated
// "neighbor doesn't exist" with "neighbor is intra" -- two conditions
// that fold to the same (mv=(0,0), ref=-1) value for MEDIAN purposes but
// are NOT interchangeable for the D-substitution decision (only true
// geometric absence of top-right triggers substituting top-left; an
// intra top-right does not).
struct MvPredInput {
    MotionVector mvd;   // from CAVLC_IP's macroblock_layer() parse (mvd_l0) -- not
                         // currently exposed on any frozen interface to this module
    MotionVector mv_a;  // left neighbor, resolved (intra/absent -> (0,0))
    int          ref_a; // left neighbor's ref_idx, resolved (intra/absent -> -1)
    MotionVector mv_b;  // top neighbor, resolved
    int          ref_b;
    MotionVector mv_c;  // top-right neighbor, OR top-left if top-right is
                         // geometrically absent (8.4.1.3.2 D-for-C swap);
                         // resolved for intra either way
    int          ref_c;
    int          ref_current; // current partition's own ref_idx -- needed
                               // for the match-count override
};

MotionVector ReconstructMv(const MvPredInput& in);

// P_Skip MV derivation (H.264 8.4.1.1). Same resolved neighbors as MvPredInput, plus whether A and B
// are AVAILABLE in the spec's sense (present in the picture/slice). That is NOT the same as intra:
// an intra neighbor is available, with mv (0,0) and ref -1.
struct MvSkipInput {
    MvPredInput nb;   // ref_current/mvd are ignored (forced to 0: P_Skip has neither)
    bool a_avail;
    bool b_avail;
};
MotionVector ReconstructMvSkip(const MvSkipInput& in);

// 16x8 / 8x16 MV derivation (H.264 8.4.1.3). Same resolved-neighbor input as
// MvPredInput but for ONE partition: mvd/ref_current are that partition's own, and the
// caller resolves mv_a/b/c per partition geometry (bottom 16x8: B = top partition,
// D-for-C from the left MB; right 8x16: A = left partition). part_idx: 0 = top/left,
// 1 = bottom/right.
enum McPartShape { MC_PART_16x16 = 0, MC_PART_16x8 = 1, MC_PART_8x16 = 2, MC_PART_8x8 = 3 };
MotionVector ReconstructMvPart(const MvPredInput& in, McPartShape shape, int part_idx);

// ---------------------------------------------------------------------
// Reference-frame access. GAP 2: modeled here as a fixed on-chip tile
// window the caller (an AXI-master fetch engine, not designed here) must
// keep populated around the current MB's reference footprint. 21x21 luma
// samples covers a 16x16 block plus the 6-tap filter's +/-2 support on
// every side plus 1 for the full-pel anchor, matching the
// worst-case fetch window.
// ---------------------------------------------------------------------
static const int MC_LUMA_TILE = 21;   // one fetch per MB: 16 + 2 (left tap) + 3 (right tap)
static const int MC_CHROMA_TILE = 9;  // one fetch per MB: 8 + 1 (bilinear right/bottom edge)

struct RefTileLuma {
    uint8_t px[MC_LUMA_TILE][MC_LUMA_TILE]; // px[2][2] == integer-MV-adjusted MB top-left
};
struct RefTileChroma {
    uint8_t px[MC_CHROMA_TILE][MC_CHROMA_TILE]; // px[0][0] == integer-MV-adjusted MB top-left
};

// Luma quarter-pel interpolation for one 4x4 sub-block of a (possibly)
// 16x16-fetched reference tile. (block_x, block_y) is the sub-block's
// pixel offset within the MB (0/4/8/12), so the same MB-level tile can
// serve all 16 sub-blocks -- matching the "fetch once per MB" intent
// rather than
// implying one DDR4 fetch per 4x4 block.
void InterpLuma4x4(const RefTileLuma& tile, int block_x, int block_y,
                    const MotionVector& mv, uint8_t out[4][4]);

void InterpChroma4x4(const RefTileChroma& tile, int block_x, int block_y,
                      const MotionVector& luma_mv, uint8_t out[4][4]);

// 4-way parallel sub-pixel interpolation units mapped to DSP slices
void interp_luma_4x4_unit(
    const uint8_t tile[MC_LUMA_TILE][MC_LUMA_TILE],
    int block_x,
    int block_y,
    const MotionVector& mv,
    uint8_t out[4][4]
);

void interp_chroma_4x4_unit(
    const uint8_t tile[MC_CHROMA_TILE][MC_CHROMA_TILE],
    int block_x,
    int block_y,
    const MotionVector& luma_mv,
    uint8_t out[4][4]
);

void motion_comp_interpolate_partition(
    const uint8_t tile_luma[MC_LUMA_TILE][MC_LUMA_TILE],
    const uint8_t tile_chroma_u[MC_CHROMA_TILE][MC_CHROMA_TILE],
    const uint8_t tile_chroma_v[MC_CHROMA_TILE][MC_CHROMA_TILE],
    const MotionVector& mv,
    int part_dest_x,
    int part_dest_y,
    int part_w,
    int part_h,
    uint8_t pred_y[16][16],
    uint8_t pred_u[8][8],
    uint8_t pred_v[8][8]
);

// Unified 8x8 Luma FIR Interpolation Engine (Shared across 16x16, 16x8, 8x16, 8x8)
void interp_luma_8x8_block(
    const uint8_t tile_luma[MC_LUMA_TILE][MC_LUMA_TILE],
    int           src_x_offset,
    int           src_y_offset,
    const MotionVector& mv,
    int           dst_x_offset,
    int           dst_y_offset,
    uint8_t       pred_y[16][16]
);

// ---------------------------------------------------------------------
// Streaming top level for one P-slice macroblock, supporting 16x16,
// 16x8, 8x16, 8x8 partition shapes, and P_Skip.
// ---------------------------------------------------------------------
// Lightweight MB metadata passthrough for MC's top-level interface.
struct McMbMeta {
    uint32_t frame_num;
    uint32_t mb_addr;
};

void motion_comp_mb16x16_top(
    const McMbMeta&    mb_in,        // frame_num/mb_addr passthrough only
    const MvPredInput& mv_pred_in,   // partition 0 (or full 16x16)
    const MvPredInput& mv_pred_in_p1,// partition 1 (for 16x8 / 8x16 / 8x8)
    const MvPredInput& mv_pred_in_p2,// partition 2 (for 8x8)
    const MvPredInput& mv_pred_in_p3,// partition 3 (for 8x8)
    McPartShape        part_shape,   // MC_PART_16x16, MC_PART_16x8, MC_PART_8x16, MC_PART_8x8
    bool                is_skip,
    bool                a_avail,
    bool                b_avail,
    const uint8_t       ref_luma[MC_LUMA_TILE][MC_LUMA_TILE],
    const uint8_t       ref_chroma_u[MC_CHROMA_TILE][MC_CHROMA_TILE],
    const uint8_t       ref_chroma_v[MC_CHROMA_TILE][MC_CHROMA_TILE],
    uint8_t             pred_y[16][16],
    uint8_t             pred_u[8][8],
    uint8_t             pred_v[8][8],
    uint32_t&           frame_num_out,
    uint16_t&           mb_addr_out,
    bool&               is_intra_out,
    MotionVector&       mv_out,       // partition 0 MV (or full 16x16 MV)
    MotionVector&       mv_out_p1     // partition 1 MV
);

// 2-partition backward compatible overload
inline void motion_comp_mb16x16_top(
    const McMbMeta&    mb_in,
    const MvPredInput& mv_pred_in,
    const MvPredInput& mv_pred_in_p1,
    McPartShape        part_shape,
    bool                is_skip,
    bool                a_avail,
    bool                b_avail,
    const uint8_t       ref_luma[MC_LUMA_TILE][MC_LUMA_TILE],
    const uint8_t       ref_chroma_u[MC_CHROMA_TILE][MC_CHROMA_TILE],
    const uint8_t       ref_chroma_v[MC_CHROMA_TILE][MC_CHROMA_TILE],
    uint8_t             pred_y[16][16],
    uint8_t             pred_u[8][8],
    uint8_t             pred_v[8][8],
    uint32_t&           frame_num_out,
    uint16_t&           mb_addr_out,
    bool&               is_intra_out,
    MotionVector&       mv_out,
    MotionVector&       mv_out_p1
) {
    motion_comp_mb16x16_top(
        mb_in, mv_pred_in, mv_pred_in_p1, mv_pred_in, mv_pred_in,
        part_shape, is_skip, a_avail, b_avail,
        ref_luma, ref_chroma_u, ref_chroma_v,
        pred_y, pred_u, pred_v,
        frame_num_out, mb_addr_out, is_intra_out,
        mv_out, mv_out_p1
    );
}