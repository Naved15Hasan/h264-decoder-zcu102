#include "recon_adder.h"

// ---------------------------------------------------------------------
uint8_t AddClip(uint8_t pred_sample, int16_t residual_sample) {
#pragma HLS INLINE
    int sum = static_cast<int>(pred_sample) + static_cast<int>(residual_sample);
    if (sum < 0)   sum = 0;
    if (sum > 255) sum = 255;
    return static_cast<uint8_t>(sum);
}

// ---------------------------------------------------------------------
void ReconstructWholeBlockLuma(const uint8_t pred[16][16],
                                const int16_t residual[16][16],
                                uint8_t recon[16][16]) {
RECON_LUMA_ROW:
    for (int r = 0; r < 16; r++) {
#pragma HLS PIPELINE II=1
    RECON_LUMA_COL:
        for (int c = 0; c < 16; c++) {
            recon[r][c] = AddClip(pred[r][c], residual[r][c]);
        }
    }
}

void ReconstructWholeBlockChroma(const uint8_t pred[8][8],
                                  const int16_t residual[8][8],
                                  uint8_t recon[8][8]) {
RECON_CHROMA_ROW:
    for (int r = 0; r < 8; r++) {
#pragma HLS PIPELINE II=1
    RECON_CHROMA_COL:
        for (int c = 0; c < 8; c++) {
            recon[r][c] = AddClip(pred[r][c], residual[r][c]);
        }
    }
}

void ReconstructBlock4x4(const uint8_t pred[4][4],
                          const int16_t residual[4][4],
                          uint8_t recon[4][4]) {
#pragma HLS INLINE
RECON_4X4_ROW:
    for (int r = 0; r < 4; r++) {
    RECON_4X4_COL:
        for (int c = 0; c < 4; c++) {
#pragma HLS UNROLL
            recon[r][c] = AddClip(pred[r][c], residual[r][c]);
        }
    }
}

// ---------------------------------------------------------------------
// H.264 §6.4.3-style InverseRasterScan composition: an 8x8-group offset
// (0-3, in raster order across the 16x16 MB) composed with a 4x4-within-
// 8x8 offset (0-3, also raster order). See recon_adder.h's warning about
// this needing to match Module 08's (and, now, a real residual producer's)
// iteration order exactly.
void BlockScanIdxToOrigin(uint8_t block_scan_idx, int &row, int &col) {
#pragma HLS INLINE
    uint8_t group = block_scan_idx >> 2;   // which 8x8 quadrant (0-3)
    uint8_t inner = block_scan_idx & 0x3;  // which 4x4 within that quadrant

    int group_row = (group >> 1) * 8;   // 0 or 8
    int group_col = (group & 0x1) * 8;  // 0 or 8
    int inner_row = (inner >> 1) * 4;   // 0 or 4
    int inner_col = (inner & 0x1) * 4;  // 0 or 4

    row = group_row + inner_row;
    col = group_col + inner_col;
}

// ---------------------------------------------------------------------
// Internal helper: place one ResidualLuma4x4Beat's samples into the
// correct window of a full 16x16 residual plane, using its own
// block_scan_idx field. Used only on the whole-MB path, to reassemble a
// full residual_y[16][16] from 16 incoming beats before calling
// ReconstructWholeBlockLuma. The I_4x4 path does NOT need this — each
// beat's samples are consumed directly as that block's residual window,
// which is the whole point of chunking residual delivery to per-block
// granularity in the first place.
static void PlaceResidualLuma4x4(int16_t residual_y[16][16],
                                  const ResidualLuma4x4Beat &beat) {
#pragma HLS INLINE
    int row, col;
    BlockScanIdxToOrigin(beat.block_scan_idx, row, col);
PLACE_ROW:
    for (int r = 0; r < 4; r++) {
    PLACE_COL:
        for (int c = 0; c < 4; c++) {
#pragma HLS UNROLL
            residual_y[row + r][col + c] = beat.samples[r][c];
        }
    }
}

static void WriteRecon4x4(uint8_t recon_y[16][16],
                           uint8_t block_scan_idx,
                           const uint8_t block[4][4]) {
#pragma HLS INLINE
    int row, col;
    BlockScanIdxToOrigin(block_scan_idx, row, col);
WRITE_ROW:
    for (int r = 0; r < 4; r++) {
    WRITE_COL:
        for (int c = 0; c < 4; c++) {
#pragma HLS UNROLL
            recon_y[row + r][col + c] = block[r][c];
        }
    }
}

// ---------------------------------------------------------------------
void recon_adder_top(hls::stream<ResidualLuma4x4Beat>    &residual_luma_in,
                      hls::stream<ResidualChromaMetaBeat> &residual_chroma_meta_in,
                      hls::stream<MbTuser>                &tuser_in,
                      hls::stream<PredictedMb>             &pred_mb_in,
                      hls::stream<Pred4x4Block>            &pred4x4_in,
                      hls::stream<ReconFeedback4x4>         &recon_feedback_out,
                      hls::stream<ReconstructedMb>          &recon_out,
                      hls::stream<MbFaultReport>            &fault_out,
                      hls::stream<MbDoneToken>              &done_token_out) {
    // No #pragma HLS DATAFLOW here: this function's control flow branches
    // at runtime on tuser.is_intra/is_i16 (I_4x4 vs. everything else),
    // which is not the static, unconditional producer-consumer function
    // chain DATAFLOW expects. Getting the two paths functionally correct
    // came first, because
    // getting the *dependency* right mattered more than
    // getting the *latency* right. Restructuring this for II/throughput
    // is follow-on work, not attempted here — and now additionally
    // depends on whether a real residual producer can even emit the
    // chunked beat shape this fix assumes.

    MbTuser tuser = tuser_in.read();
    bool is_i4x4 = tuser.is_intra && !tuser.is_i16;

    ReconstructedMb recon;

    if (is_i4x4 && pred4x4_in.empty()) {
        // =============================================================
        // Ratified I_4x4 path:
        // Module 08 self-hosts I_4x4 luma reconstruction internally.
        // pred_mb_in carries self-reconstructed luma in pred_y.
        // Module 10 bypasses luma add/clip, copying pred_y to recon_y directly.
        // Luma residual beats from IQIT_IP are drained.
        // Chroma is reconstructed from pred_u/v and residual_u/v normally.
        // =============================================================
        for (uint8_t blk = 0; blk < 16; blk++) {
            if (!residual_luma_in.empty()) {
                (void)residual_luma_in.read();
            }
        }

        PredictedMb pred = pred_mb_in.read();
        for (int r = 0; r < 16; r++) {
#pragma HLS PIPELINE II=1
            for (int c = 0; c < 16; c++) {
                recon.recon_y[r][c] = pred.pred_y[r][c];
            }
        }

        ResidualChromaMetaBeat cb = residual_chroma_meta_in.read();
        recon.frame_num = cb.frame_num;
        recon.mb_addr   = cb.mb_addr;
        ReconstructWholeBlockChroma(pred.pred_u, cb.residual_u, recon.recon_u);
        ReconstructWholeBlockChroma(pred.pred_v, cb.residual_v, recon.recon_v);

        recon_out.write(recon);

        MbFaultReport fr;
        fr.frame_num  = cb.frame_num;
        fr.mb_addr    = cb.mb_addr;
        fr.fault_code = cb.fault_code;
        fault_out.write(fr);

        MbDoneToken token;
        token.frame_num = cb.frame_num;
        token.mb_addr   = cb.mb_addr;
        token.mb_x      = tuser.mb_x;
        token.mb_y      = tuser.mb_y;
        token.valid     = true;
        done_token_out.write(token);
        return;
    } else if (is_i4x4) {
        // ---- Legacy interim per-4x4-block interleaved handshake ----
        // Mirrors the "predict -> block on
        // recon_feedback -> predict next" sequencing from Module 08's
        // side. Each iteration now also consumes one ResidualLuma4x4Beat
        // directly as that block's residual window — no extraction step
        // needed, since the beat granularity already matches. This loop
        // still cannot be pipelined across iterations for the same
        // reason as before (each depends on Module 08 having consumed
        // the previous iteration's feedback).
    I4X4_BLOCK_LOOP:
        for (uint8_t blk = 0; blk < 16; blk++) {
            Pred4x4Block p = pred4x4_in.read();
            ResidualLuma4x4Beat rb = residual_luma_in.read();
            // NOTE: trusts p.block_scan_idx and rb.block_scan_idx agree
            // (both producers are expected to walk the same 16 blocks in
            // the same order). No fault code exists to catch a mismatch
            // here, same class of gap as
            // frame_num/mb_addr — flagged, not silently assumed safe.

            uint8_t recon4x4[4][4];
            ReconstructBlock4x4(p.samples, rb.samples, recon4x4);

            WriteRecon4x4(recon.recon_y, p.block_scan_idx, recon4x4);

            ReconFeedback4x4 fb;
        FB_ROW:
            for (int r = 0; r < 4; r++) {
            FB_COL:
                for (int c = 0; c < 4; c++) {
#pragma HLS UNROLL
                    fb.samples[r][c] = recon4x4[r][c];
                }
            }
            fb.block_scan_idx = p.block_scan_idx;
            recon_feedback_out.write(fb);
        }
    } else {
        // ---- I_16x16 and all inter MBs: whole-MB luma, no feedback ----
        // Residual still arrives chunked (16 beats), so reassemble a
        // full residual_y[16][16] before the whole-block add+clip.
        int16_t residual_y[16][16];
    LUMA_REASSEMBLE:
        for (uint8_t blk = 0; blk < 16; blk++) {
            ResidualLuma4x4Beat rb = residual_luma_in.read();
            PlaceResidualLuma4x4(residual_y, rb);
        }

        PredictedMb pred = pred_mb_in.read();
        ReconstructWholeBlockLuma(pred.pred_y, residual_y, recon.recon_y);

        // Chroma for this path reuses `pred` below; stash it so the
        // shared chroma code after this if/else doesn't need to read
        // pred_mb_in a second time.
        ResidualChromaMetaBeat cb = residual_chroma_meta_in.read();
        recon.frame_num = cb.frame_num;
        recon.mb_addr   = cb.mb_addr;
        ReconstructWholeBlockChroma(pred.pred_u, cb.residual_u, recon.recon_u);
        ReconstructWholeBlockChroma(pred.pred_v, cb.residual_v, recon.recon_v);

        recon_out.write(recon);

        MbFaultReport fr;
        fr.frame_num  = cb.frame_num;
        fr.mb_addr    = cb.mb_addr;
        fr.fault_code = cb.fault_code;  // pass-through, unconditionally
                                        // (see recon_adder.h)
        fault_out.write(fr);

        MbDoneToken token;
        token.frame_num = cb.frame_num;
        token.mb_addr   = cb.mb_addr;
        token.mb_x      = tuser.mb_x;
        token.mb_y      = tuser.mb_y;
        token.valid     = true;
        done_token_out.write(token);
        return;
    }

    // ---- Shared chroma path for the I_4x4 branch only (whole-MB branch
    // already handled its own chroma + output above and returned) ----
    // Chroma for an I_4x4 MB still arrives whole (no sub-block
    // dependency for chroma), and the
    // chroma-meta beat is also where frame_num/mb_addr/fault_code now
    // live post-fix.
    ResidualChromaMetaBeat cb = residual_chroma_meta_in.read();
    recon.frame_num = cb.frame_num;
    recon.mb_addr   = cb.mb_addr;

    PredictedMb pred_chroma_carrier = pred_mb_in.read();
    ReconstructWholeBlockChroma(pred_chroma_carrier.pred_u, cb.residual_u, recon.recon_u);
    ReconstructWholeBlockChroma(pred_chroma_carrier.pred_v, cb.residual_v, recon.recon_v);

    // Data first, then the fault report, then the done token — see
    // recon_adder.h's note that a consumer gating on done_token_out
    // must never observe "done" before recon_out/fault_out for the
    // same MB are already written.
    recon_out.write(recon);

    MbFaultReport fr;
    fr.frame_num  = cb.frame_num;
    fr.mb_addr    = cb.mb_addr;
    fr.fault_code = cb.fault_code;
    fault_out.write(fr);

    MbDoneToken token;
    token.frame_num = cb.frame_num;
    token.mb_addr   = cb.mb_addr;
    token.mb_x      = tuser.mb_x;
    token.mb_y      = tuser.mb_y;
    token.valid     = true;
    done_token_out.write(token);
}