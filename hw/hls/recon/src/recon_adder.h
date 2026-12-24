#ifndef RECON_ADDER_H
#define RECON_ADDER_H

#include "../../common/h264_common_types.h"

// =====================================================================
// Module 10 — Reconstruction Adder
//
// Status: HLS C-simulation of the add/clip arithmetic and the streaming
// control logic only, following this project's own evidentiary bar:
// "C-simulation verified" is not
// "hardware-proven", here
// as for the prediction math. This block has no JM
// 19.1 golden-vector comparison of its own. It is integrated with Modules
// 08/09/11 in hw/rtl/h264_decoder_top.v. Arithmetic is checked against hand-derived
// invariants only (see recon_adder_tb.cpp).
//
// UPDATE (post-synthesis finding): C
// synthesis against a single-struct hls::stream<MbResidualWithFault>
// residual_in port — i.e. Option A,
// taken literally as "one struct per macroblock" — failed with
// Vitis HLS 2024.2's aggregation width error: bit-width after
// aggregation (6224) exceeds the tool's 4096-bit cap on a single
// stream port. This is not a pragma-tuning issue; residual_y[16][16]
// alone is already 4,096 bits of int16_t, so no compaction setting
// gets a MacroblockResidual-shaped payload (or MbResidualWithFault,
// which adds fault_code on top) under the cap. pred_mb_in/recon_out
// cleared only because they're uint8_t-sampled (half the per-sample
// width).
//
// This means "one hls::stream<MacroblockResidual> transaction per MB"
// is not realizable as a single atomic beat on this tool/device,
// independent of the
// Option A vs. B choice, the FIFO depth placeholder, etc.
// This is a narrower,
// tool-specific finding, not a resolution of those.
//
// Fix adopted here: residual delivery is chunked into one beat per 4x4
// luma block (ResidualLuma4x4Beat, tagged block_scan_idx, same scan
// order as Pred4x4Block) plus one chroma+metadata beat per MB
// (ResidualChromaMetaBeat, carrying frame_num/mb_addr/fault_code
// alongside residual_u/v). See h264_common_types.h for the bit-width
// accounting. This is scoped narrowly to what this module's ports
// need — it does not itself resolve the still-open Option A/B
// synthesis-mapping decision upstream of IQIT_IP;
// if whoever owns that decision goes with Option A, this
// chunking is offered as one way to make it synthesizable, not as the
// only way or as something already agreed with IQIT_IP's maintainers.
//
// This module resolves exactly one thing
// left as Module 10's own policy call: IQIT_FAULT_SATURATION_CLAMP
// pass-through. It does NOT resolve, and inherits as open:
//   - The I_4x4 per-4x4-block handshake shape — this
//     module implements the Module-08-side description as given, but
//     it needs joint sign-off with whoever
//     builds Module 10.
//     Treat the handshake here as a proposal to confirm,
//     not a closed interface.
//   - Top-right-neighbor availability correctness for I_4x4 scan-order
//     blocks 3/7/11/13/15 — that's a Module 08-side
//     prediction-correctness issue, not something Module 10 can fix from
//     its side of the handshake; noted here only so it isn't forgotten
//     at the integration boundary.
//   - Pre-deblock BRAM hazard ordering between Module 08 and Module 11
//     — this module emits
//     MbDoneToken as the commit signal for that, but
//     h264_decoder_top.v does not connect a consumer to it.
//   - Where MbFaultReport goes after this module — no top-level fault
//     aggregation register exists yet;
//     this module only produces the report.
//   - Whether the IQIT_IP-side producer, if/when it exists, can and
//     will emit residual data in this chunked shape at all — this is a
//     new ask on top of the still-unconfirmed Option A/B decision, not
//     something IQIT_IP has agreed to.
// =====================================================================

// ---- Pure, combinational/pipelined helpers -----------------------

// Add one residual sample to one predicted sample and clip to [0,255].
// This is the sole safety net against a saturated or otherwise
// out-of-physical-range residual value reaching a pixel buffer — see
// the note that IQIT_FAULT_SATURATION_CLAMP clips to
// int16_t range (+-32767), NOT back into the physically meaningful
// [-2048,2047] residual range. This function does not know or check
// fault_code; pass-through means the
// arithmetic below runs unconditionally regardless of what fired upstream.
uint8_t AddClip(uint8_t pred_sample, int16_t residual_sample);

// Whole-block add+clip. Used for: I_16x16 luma, ALL chroma (both intra
// and inter MBs — chroma has no intra-MB sub-block dependency),
// and all inter (MC) luma.
void ReconstructWholeBlockLuma(const uint8_t pred[16][16],
                                const int16_t residual[16][16],
                                uint8_t recon[16][16]);

void ReconstructWholeBlockChroma(const uint8_t pred[8][8],
                                  const int16_t residual[8][8],
                                  uint8_t recon[8][8]);

// Single 4x4 luma block add+clip, for the I_4x4 per-block interleave
// path. As of the residual-chunking fix above, the caller obtains the
// matching 4x4 residual window directly from a ResidualLuma4x4Beat
// (no extraction from a full 16x16 array needed on the I_4x4 path
// anymore) — but the whole-MB path still needs BlockScanIdxToOrigin to
// reassemble a full residual_y[16][16] from 16 incoming beats before
// calling ReconstructWholeBlockLuma, so that mapping is still load-
// bearing on both paths, just used differently.
void ReconstructBlock4x4(const uint8_t pred[4][4],
                          const int16_t residual[4][4],
                          uint8_t recon[4][4]);

// Maps an H.264 luma 4x4 block-scan index (0-15, per spec §6.4.3's
// InverseRasterScan-based block ordering) to its (row, col) pixel origin
// within the 16x16 luma plane.
//
// INTEGRATION RISK, flagged explicitly rather than assumed silently
// (as for the other gaps listed above):
// this mapping must be bit-for-bit identical to whatever order Module
// 08's intra_pred_mb_top iterates blocks in, AND (as of the residual-
// chunking fix) to whatever order a real IQIT_IP-side producer would
// tag ResidualLuma4x4Beat.block_scan_idx in, if this chunking is ever
// adopted upstream. Three-way agreement, not two-way, now. If any side
// disagrees, blocks land in the wrong place with no fault code to catch
// it — the same class of silent-mismatch risk as
// for frame_num/mb_addr.
// row/col are `int`, not `uint8_t`, specifically so they can be used
// directly as array indices without HLS inserting bit-extension logic
// to promote them (Vitis HLS 214-358: "Array transformation on index
// using bit extension logic may lead to poor performance. Please use
// int or long for array index computation..."). This was a synthesis
// warning, not a correctness issue — the values themselves (0/4/8/12)
// are unchanged, only the storage type used to hold them while indexing.
void BlockScanIdxToOrigin(uint8_t block_scan_idx, int &row, int &col);

// ---- Streaming top level ------------------------------------------
//
// Per-macroblock control decision: I_4x4 (tuser.is_intra && !tuser.is_i16)
// uses the pred4x4_in / recon_feedback_out per-block handshake for LUMA
// only, reading one ResidualLuma4x4Beat per block in lockstep with each
// Pred4x4Block; every other case (I_16x16, all inter) uses pred_mb_in
// for a whole-MB prediction transaction, but STILL reads all 16
// ResidualLuma4x4Beats (now reassembled into a full residual_y[16][16]
// via BlockScanIdxToOrigin before the whole-block add+clip) — the
// residual-delivery chunking applies uniformly regardless of MB type;
// only how the resulting residual is consumed differs. Chroma always
// arrives via one ResidualChromaMetaBeat (which also now carries
// frame_num/mb_addr/fault_code) plus pred_mb_in, regardless of luma MB
// type, because the intra-MB
// dependency applies to luma only.
//
// Per MB, this function:
//   1. Reads tuser_in to decide I_4x4 vs. not.
//   2. If I_4x4: for each of 16 blocks, reads one Pred4x4Block and one
//      ResidualLuma4x4Beat (assumed same producer order / matching
//      block_scan_idx — see BlockScanIdxToOrigin's integration-risk
//      note above), reconstructs that block, writes it into
//      recon.recon_y at its mapped origin, and writes
//      recon_feedback_out immediately — before requesting the next
//      block — matching the "predict ->
//      block on feedback -> predict next" sequencing.
//      Otherwise: reads all 16 ResidualLuma4x4Beats up front,
//      reassembles residual_y[16][16], reads one whole-MB pred_mb_in,
//      and reconstructs luma directly, no feedback traffic.
//   3. Reads one ResidualChromaMetaBeat (identity fields + fault_code +
//      chroma residual) and one PredictedMb for chroma (for the I_4x4
//      case, only its chroma fields are used — pred_mb.pred_y is
//      ignored, same as before this fix), reconstructs chroma.
//   4. Emits the completed ReconstructedMb on recon_out.
//   5. Emits MbFaultReport on fault_out (fault_code passed through
//      unchanged from the chroma-meta beat — this module makes no
//      suppression decision).
//   6. Emits MbDoneToken on done_token_out, AFTER recon_out and
//      fault_out for that MB have already been written, so a consumer
//      gating on the token never observes "done" before the data it
//      describes is available.
void recon_adder_top(hls::stream<ResidualLuma4x4Beat>    &residual_luma_in,
                      hls::stream<ResidualChromaMetaBeat> &residual_chroma_meta_in,
                      hls::stream<MbTuser>                &tuser_in,
                      hls::stream<PredictedMb>             &pred_mb_in,
                      hls::stream<Pred4x4Block>            &pred4x4_in,
                      hls::stream<ReconFeedback4x4>         &recon_feedback_out,
                      hls::stream<ReconstructedMb>          &recon_out,
                      hls::stream<MbFaultReport>            &fault_out,
                      hls::stream<MbDoneToken>              &done_token_out);

#endif  // RECON_ADDER_H