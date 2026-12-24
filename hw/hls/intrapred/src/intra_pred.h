// intra_pred.h  -- Module 08: Intra Prediction (PIPELINED variant)
//
// Scope: H.264 BASELINE profile only. Baseline has no 8x8 luma transform /
// no I_8x8 intra mode, so only I_4x4, I_16x16, and 8x8 chroma intra are
// implemented.
//
// ARCHITECTURE CHANGE FROM THE INTERIM DESIGN
// ---------------------------------------------------------------------
// The interim design had Module 08
// predict one 4x4 block, hand it to an external Module 10 over a stream,
// block on a `recon_feedback` read for the true reconstructed block, then
// proceed. That handshake has unbounded external latency and cannot be
// pipelined -- confirmed in practice (Vitis HLS could not find any
// feasible II above 1 and kept failing the search until pipelining was
// disabled entirely).
//
// This version removes that external round-trip for I_4x4 macroblocks.
// The reason it's safe to remove: IQIT_IP already delivers the WHOLE
// macroblock's residual in one `MacroblockResidual` struct
// before Module 08 even starts
// predicting. Module 08 was never actually waiting on Module 10 to
// *compute* anything it didn't already have -- it only needed the
// residual, which is already resident in its own input. So Module 08 can
// predict -> add residual -> clip internally, using its own on-chip
// scratch buffer, without leaving the block at all.
//
// Module 10 KEEPS ownership of reconstruction for I_16x16 and inter MBs;
// those have no intra-MB sub-block dependency, so there's no reason to
// move that logic, and moving it would duplicate the
// IQIT_FAULT_SATURATION_CLAMP pass-through policy
// (decided pass-through)
// in two places instead of one.
//
// THIS IS A PROPOSED OWNERSHIP CHANGE, NOT A RATIFIED ONE. Whoever ends
// up owning/building the real Module 10 needs to agree that Module 08
// self-hosting I_4x4 reconstruction (instead of Module 10 doing it) is
// acceptable, same as the interim per-block handshake itself needed
// sign-off and never got it. This module has been checked against JM
// 19.1 output -- see the verification notes at the bottom of this file.
#pragma once

#include <cstdint>
#include "../../common/hls_compat.h"
#include "../../common/h264_common_types.h"

// ---------------------------------------------------------------------
// REMOVED (previously here): a fallback IqitFaultCode enum guarded by
// #ifndef IQIT_FAULT_CODE_DEFINED. h264_common_types.h is included
// unconditionally immediately above and itself unconditionally defines
// IQIT_FAULT_CODE_DEFINED before declaring the real enum -- so that guard
// could never fire under this include structure, and the fallback was
// dead code. Confirmed by inspection, not assumed; deleted rather than
// left in as inert dead weight, since duplicate-definition fallbacks are
// exactly the hazard to avoid here.
// If this header is ever split or reordered such that h264_common_types.h
// might NOT be included first, this needs to be reconsidered -- don't
// silently re-add a guarded fallback without re-checking that condition.
// ---------------------------------------------------------------------

// ---------------------------------------------------------------------
// Intra_4x4 prediction modes (H.264 Table 8-2)
// ---------------------------------------------------------------------
enum Intra4x4Mode {
    I4_VERTICAL            = 0,
    I4_HORIZONTAL          = 1,
    I4_DC                  = 2,
    I4_DIAGONAL_DOWN_LEFT  = 3,
    I4_DIAGONAL_DOWN_RIGHT = 4,
    I4_VERTICAL_RIGHT      = 5,
    I4_HORIZONTAL_DOWN     = 6,
    I4_VERTICAL_LEFT       = 7,
    I4_HORIZONTAL_UP       = 8
};

// Intra_16x16 prediction modes (H.264 Table 8-3)
enum Intra16x16Mode {
    I16_VERTICAL = 0,
    I16_HORIZONTAL = 1,
    I16_DC = 2,
    I16_PLANE = 3
};

// Intra chroma 8x8 prediction modes (H.264 Table 8-4)
enum IntraChromaMode {
    IC_DC = 0,
    IC_HORIZONTAL = 1,
    IC_VERTICAL = 2,
    IC_PLANE = 3
};

// ---------------------------------------------------------------------
// NEW: H.264 4x4 luma sub-block scan order, shared at header scope.
//
// Previously this table existed only as a function-local `static const`
// inside intra_recon_i4x4_mb() in intra_pred.cpp. It is promoted here for
// two reasons:
//   1. A JM-comparison host driver needs the EXACT SAME mapping to remap
//      JM's raster-order intra-mode dump (currSlice->ipredmode is walked
//      row/col in trace_emitter.c's Stage 7, i.e. raster order) into the
//      Z-scan order this module's IntraModeInfo::i4_luma_mode[] expects.
//      Having two independently-maintained copies of this table (one here,
//      one in host-driver code) is exactly the kind of duplicate-definition
//      drift risk that also applies to IqitFaultCode --
//      same hazard, different struct.
//   2. [row][col] here means row/col of the 4x4 grid of 4x4 sub-blocks
//      (0..3, 0..3), NOT pixel coordinates. SCAN_ORDER[row][col] gives the
//      spec's luma4x4BlkIdx (Z-scan index, H.264 Figure 6-10 / the block
//      scan table) for that grid position.
// ---------------------------------------------------------------------
static const int H264_I4X4_BLOCK_SCAN[4][4] = {
    { 0,  1,  4,  5},
    { 2,  3,  6,  7},
    { 8,  9, 12, 13},
    {10, 11, 14, 15}
};

// ---------------------------------------------------------------------
// Neighbor contexts. Availability flags follow the H.264 spec convention:
// a neighbor is "available" only if it exists AND is in the same slice AND
// (for constrained_intra_pred_flag streams) is itself intra-coded. This
// implementation tracks existence/slice-membership; constrained_intra_pred
// handling is a known TODO (neither constrained_intra_pred_flag nor
// per-MB coding-mode history for neighbors is available to this module).
//
// NOTE for the JM verification harness specifically: the JM-side trace
// (trace_emitter.c Stage 8 / "post_intra_neighbors") already applies the
// constrained_intra_pred_flag downgrade to its own left_avail/top_avail
// flags before writing them out. As long as the host driver passes those
// flags straight through into Neighbor16Ctx unmodified, this module's own
// lack of constrained_intra_pred handling is a non-issue for THIS
// comparison -- it still matters for whoever eventually builds the real
// hardware line-buffer's own availability logic, just not for this test.
// ---------------------------------------------------------------------
struct Neighbor4x4Ctx {
    uint8_t top[4];
    uint8_t top_right[4]; // only [0..3] meaningful when top_right_avail
    uint8_t left[4];
    uint8_t top_left;
    bool top_avail;
    bool top_right_avail;
    bool left_avail;
    bool top_left_avail;
};

struct Neighbor16Ctx {
    uint8_t top[16];
    uint8_t left[16];
    uint8_t top_left;
    // NEW: bottom-row, left-4 samples of the macroblock diagonally
    // top-right of this one (H.264's "C" neighbor). Needed because the
    // 4x4 sub-block at grid position row=0,col=3 (Z-scan block 5) has a
    // spec-legitimate top-right neighbor that lives OUTSIDE this MB
    // entirely -- top[16] alone has no room for it. Confirmed necessary
    // by a real JM comparison mismatch (2/1951 I_4x4 MBs) before this
    // field existed; see intra_pred.cpp's intra_recon_i4x4_mb for how
    // it's consumed and why this is a DIFFERENT gap from the interior
    // top_right_avail fix.
    uint8_t top_right_mb[4];
    bool top_avail;
    bool left_avail;
    bool top_left_avail;
    bool top_right_mb_avail; // NEW: true iff the diagonal MB above-right
                              // genuinely exists (frame/slice edge and
                              // constrained_intra_pred_flag both apply
                              // here, same as top_avail/left_avail).
};

struct NeighborChroma8Ctx {
    uint8_t top[8];
    uint8_t left[8];
    uint8_t top_left;
    bool top_avail;
    bool left_avail;
    bool top_left_avail;
};

// ---------------------------------------------------------------------
// clip1: 0..255 saturation. Non-static (was static in the interim file)
// so it's usable from any function in this translation unit without
// visibility surprises if this header/impl split ever changes.
// ---------------------------------------------------------------------
int clip1(int v);

// ---------------------------------------------------------------------
// Pure prediction math -- checkable against the spec independent of any
// interface-mechanism decision upstream.
// out[y][x], y = row 0..N-1 top-to-bottom, x = col 0..N-1 left-to-right.
// ---------------------------------------------------------------------
void Predict4x4(const Neighbor4x4Ctx& ctx, Intra4x4Mode mode, uint8_t out[4][4]);
void Predict16x16(const Neighbor16Ctx& ctx, Intra16x16Mode mode, uint8_t out[16][16]);
void PredictChroma8x8(const NeighborChroma8Ctx& ctx, IntraChromaMode mode, uint8_t out[8][8]);

// ---------------------------------------------------------------------
// Per-macroblock intra mode selection.
// CAVLC_IP owns macroblock_layer() parsing,
// which is where rem_intra4x4_pred_mode / intra_chroma_pred_mode
// actually live in the bitstream (H.264 7.3.5.1). Neither
// MacroblockResidual nor TUSER carries these -- TUSER only has whole-MB
// flags (is_intra, is_i16). This struct is Module 08's requested addition
// to CAVLC_IP's output; it does not exist on the wire today.
//
// i4_luma_mode[] is indexed by Z-SCAN luma4x4BlkIdx (see
// H264_I4X4_BLOCK_SCAN above), NOT raster grid position. Any producer of
// this struct (including a JM-trace-driven test harness) must remap from
// whatever order its own source data is in -- do not assume a direct
// index-for-index copy is correct without checking this.
// ---------------------------------------------------------------------

// ---------------------------------------------------------------------
// INTERNAL MODE BUFFERING (Module 08 Native)
// Matches the architecture of nC and pixel line buffers.
// Stores the top neighbor modes for 120 macroblock columns (4 4x4 blocks per MB).
// ---------------------------------------------------------------------
struct ModeLineBuffer {
    int8_t mode_top[120][4];

    ModeLineBuffer() {
        for (int i = 0; i < 120; i++) {
            for (int j = 0; j < 4; j++) {
                mode_top[i][j] = -1;
            }
        }
    }
};

extern ModeLineBuffer g_mode_line_buffer;

struct IntraModeInfo {
    bool    is_i16;                  // mirrors TUSER[27]; redundant, kept for self-containment
    uint8_t i16_luma_mode;           // valid iff is_i16
    int8_t  i4_luma_mode[16];        // valid iff !is_i16, Z-scan order. Now contains PARSED modes (-1 to 8).
    int8_t  mode_top[4];             // Modes of the 4 4x4 blocks directly above this MB (-1 if N/A)
    int8_t  mode_left[4];            // Modes of the 4 4x4 blocks directly left of this MB (-1 if N/A)
    uint8_t chroma_mode;             // always valid for intra MBs
};

// ---------------------------------------------------------------------
// MB identity only (frame_num, mb_addr), decoupled from MacroblockResidual.
// See prior revision notes: Module 08's top-level never needed the full
// residual struct just to pass through two identity fields.
// ---------------------------------------------------------------------
struct MbId {
    uint32_t frame_num;
    uint16_t mb_addr;
};

struct Block4x4 {
    uint8_t data[4][4];
};

// ---------------------------------------------------------------------
// PIPELINED I_4x4 reconstruction, self-hosted in Module 08.
//
// Predicts and reconstructs all 16 4x4 luma blocks of an I_4x4
// macroblock in raster/block-scan order, using only:
//   - mb_ctx_16: cross-MB neighbor samples (external line buffer, same
//     as the interim design -- this dependency is real and unchanged)
//   - residual_y: this MB's own residual, already delivered whole by
//     IQIT_IP (no external per-block wait needed)
// Each block's own already-reconstructed neighbors within the SAME MB
// come from an internal, fully-partitioned scratch buffer -- no stream,
// no blocking read, no unbounded latency. This is what makes II=1
// achievable, versus the interim design which could not be pipelined at
// all.
//
// fault_code: forwarded, not acted on.
// IQIT_FAULT_SATURATION_CLAMP is pass-through, not suppression --
// clip1() is the only bound applied here, matching that policy. This
// parameter exists so a caller can forward the code to system-level
// fault aggregation; it must NOT be used to skip or alter the add+clip
// below without a policy review, since that would silently reverse the
// pass-through decision.
//
// FIXED (previously a known gap): top_right_avail is now correctly false
// for scan-order blocks 3, 7, 11, 13, 15 per H.264 8.3.1.2.1's
// availability note, instead of being hardcoded true for every interior
// block. See intra_pred.cpp for the fix and why raster processing order
// made this a real (not just theoretical) bug: this loop processes
// sub-blocks in raster order of the 4x4 grid, so by the time e.g. block 3
// (grid position row=0,col=1) is processed, intra_scratch already holds
// real data at its geometric top-right position purely as a side effect
// of processing order -- data a true Z-scan implementation (and JM)
// would not yet have reconstructed. The existing topx() substitution
// fallback (replicate top[3]) was already correct; it just needed to
// actually be invoked for these five block indices.
// ---------------------------------------------------------------------
void intra_recon_i4x4_mb(
    const Neighbor16Ctx&  mb_ctx_16,
    const IntraModeInfo&  mode_info,
    const int16_t         residual_y[16][16],
    IqitFaultCode         fault_code,
    uint8_t               pred_y_out[16][16],
    uint8_t               recon_y_out[16][16],
    int8_t                derived_mode_out[4][4]
);

// ---------------------------------------------------------------------
// Streaming top level for one macroblock.
//
// For I_16x16 / chroma: single-shot, neighbor context assembled from the
// external line buffer only, output written directly to pred_out.
//
// For I_4x4 luma: calls intra_recon_i4x4_mb (see above) instead of the
// interim per-block stream handshake. residual_y must be supplied by the
// caller -- this is a NEW required input this top level did not need
// before, since the interim design left residual handling entirely to
// an external Module 10. Whoever builds the real dispatch between
// Module 08 and Module 10 needs to route residual_y to Module 08 for
// I_4x4 MBs specifically (I_16x16/inter MBs still only need Module 10 to
// see it) -- this is a genuinely new interface requirement introduced by
// this design and is NOT covered by the original interface definition.
//
// recon_y_out carries the pre-deblock reconstructed luma for I_4x4 MBs.
// If h264_common_types.h's MbPrediction struct does not already have a
// field for this, it needs one added, or this needs to stay a separate
// out-parameter as written here -- check before assuming pred_out alone
// is sufficient downstream.
// ---------------------------------------------------------------------
void intra_pred_mb_top(
    const MbId&                 mb_id,
    IntraModeInfo&              mode_info,
    const Neighbor16Ctx&        mb_ctx_16,      // used for both I_16x16 and I_4x4 cross-MB neighbors
    const NeighborChroma8Ctx&   mb_ctx_chroma_u,
    const NeighborChroma8Ctx&   mb_ctx_chroma_v,
    const int16_t                residual_y[16][16], // NEW: required for I_4x4 path only;
                                                       // ignored (but still a port) for I_16x16 MBs
    IqitFaultCode                fault_code,          // NEW: forwarded to intra_recon_i4x4_mb
    MbPrediction&                pred_out,            // pred_y/pred_u/pred_v as before
    uint8_t                      recon_y_out[16][16]  // NEW: pre-deblock reconstructed luma,
                                                       // valid only when mode_info.is_i16 == false
);

// ---------------------------------------------------------------------
// VERIFICATION STATUS -- read before treating this as done.
//
// CONFIRMED 2026-09-21: jm_verify_intra.cpp run against a freshly
// regenerated golden_traces.jsonl (the version previously checked into
// CAVLC/golden_traces.jsonl was stale -- built before the
// post_intra_neighbors/post_intra_neighbors_chroma trace stages existed
// in the emitted output, causing every MB to be silently skipped with
// a false 0/0 "pass". See regen procedure below if this needs to be
// reproduced.)
//
// Stream1 (I-frame, 8160 MBs): I4=1951, I16=6209, 0 mismatches on
//   pred_y, recon_y, chroma U, chroma V. 0 skipped.
// Stream2 (30 P-frames, 244800 MBs): I4=505, I16=9132, 0 mismatches on
//   pred_y, recon_y, chroma U, chroma V. 0 skipped.
//
// This includes real exercise of top_right_avail's interior-block fix
// (scan-order blocks 3/7/11/13/15) across all 2456 I_4x4 MBs combined --
// a whole-MB pixel diff would catch a wrong prediction in any of those
// blocks, and none occurred.
//
// STILL OPEN:
//   - constrained_intra_pred_flag is 0 on every MB in both streams --
//     the neighbor-availability downgrade path for this flag has never
//     been exercised against real JM output. Needs a stream encoded
//     with ConstrainedIntraPred=1 before this can be closed.
//
// To regenerate golden_traces.jsonl if it goes stale again:
//   GOLDEN_TRACES_FILE=<path> SLICE_HANDOFF_FILE=<path> \
//     CAVLC/reference/jm19.1/bin/ldecod_static -i <stream>.264 -o /tmp/out.yuv
//   Then grep -c '"post_intra_neighbors"' <path> to confirm nonzero
//   before trusting a jm_verify_intra run against it.
// ---------------------------------------------------------------------