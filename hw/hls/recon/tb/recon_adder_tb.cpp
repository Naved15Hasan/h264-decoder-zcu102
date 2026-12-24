// Host g++ csim testbench for Module 10 (Reconstruction Adder).
//
// Checked here: arithmetic correctness of add+clip, the block-scan-index
// <-> pixel-origin mapping, and the two streaming control paths (whole-MB,
// and the I_4x4 per-block handshake) against hand-derivable expected
// values. NOT checked: anything against JM 19.1 reference output — there
// is no golden "correctly reconstructed frame" available to this
// testbench to compare against, and it exercises the C model
// only. The same evidentiary bar
// applies to intra_pred_tb.cpp / motion_comp_tb.cpp; it is stated here
// rather than silently claimed to be stronger than it is.
//
// UPDATE: residual delivery on residual_in was changed from a single
// hls::stream<MbResidualWithFault> (one struct/MB) to two chunked
// streams — hls::stream<ResidualLuma4x4Beat> (16 beats/MB, one per 4x4
// luma block) and hls::stream<ResidualChromaMetaBeat> (one beat/MB,
// chroma + frame_num/mb_addr/fault_code) — because the single-struct
// version failed Vitis HLS 2024.2 synthesis: aggregated bit-width 6,224
// exceeds the tool's 4,096-bit cap on a single stream port. See
// recon_adder.h for the full accounting. All three test_top_* functions
// below were updated to write the chunked beats instead of one
// MbResidualWithFault; the five non-streaming tests above them are
// unaffected and unchanged.

#include <cstdio>
#include <cstring>
#include "../src/recon_adder.h"

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(cond, msg)                                                  \
    do {                                                                  \
        g_checks++;                                                       \
        if (!(cond)) {                                                    \
            g_failures++;                                                 \
            std::printf("  [FAIL] %s (line %d)\n", msg, __LINE__);        \
        } else {                                                          \
            std::printf("  [ ok ] %s\n", msg);                            \
        }                                                                 \
    } while (0)

// ---------------------------------------------------------------------
static void test_add_clip() {
    std::printf("test_add_clip\n");
    CHECK(AddClip(100, 50) == 150, "ordinary in-range sum");
    CHECK(AddClip(0, 0) == 0, "zero + zero");
    CHECK(AddClip(255, 10) == 255, "positive overflow clips to 255");
    CHECK(AddClip(0, -10) == 0, "negative underflow clips to 0");
    // Worst case: a
    // saturated residual (int16_t max) added to any valid pixel must
    // still clip cleanly, never wrap.
    CHECK(AddClip(128, 32767) == 255, "saturated positive residual still clips");
    CHECK(AddClip(128, -32768) == 0, "saturated negative residual still clips");
}

// ---------------------------------------------------------------------
static void test_whole_block_luma() {
    std::printf("test_whole_block_luma\n");
    uint8_t pred[16][16];
    int16_t residual[16][16];
    uint8_t recon[16][16];
    for (int r = 0; r < 16; r++)
        for (int c = 0; c < 16; c++) {
            pred[r][c] = 100;
            residual[r][c] = (r == 0 && c == 0) ? 200 : 5;  // one saturating corner
        }
    ReconstructWholeBlockLuma(pred, residual, recon);

    bool all_correct = true;
    for (int r = 0; r < 16; r++)
        for (int c = 0; c < 16; c++) {
            int expected = (r == 0 && c == 0) ? 255 : 105;  // 100+200 clips to 255
            if (recon[r][c] != expected) all_correct = false;
        }
    CHECK(all_correct, "16x16 luma block add+clip matches expected, including one clipped corner");
}

// ---------------------------------------------------------------------
static void test_whole_block_chroma() {
    std::printf("test_whole_block_chroma\n");
    uint8_t pred[8][8];
    int16_t residual[8][8];
    uint8_t recon[8][8];
    for (int r = 0; r < 8; r++)
        for (int c = 0; c < 8; c++) {
            pred[r][c] = 10;
            residual[r][c] = -20;  // underflows
        }
    ReconstructWholeBlockChroma(pred, residual, recon);

    bool all_zero = true;
    for (int r = 0; r < 8; r++)
        for (int c = 0; c < 8; c++)
            if (recon[r][c] != 0) all_zero = false;
    CHECK(all_zero, "8x8 chroma block clips uniformly to 0 on negative residual");
}

// ---------------------------------------------------------------------
static void test_block_scan_idx_to_origin() {
    std::printf("test_block_scan_idx_to_origin\n");
    // Expected (row, col) per H.264 §6.4.3 luma 4x4 block-scan order,
    // hand-derived from the InverseRasterScan composition (see comment
    // in recon_adder.cpp and recon_adder.h's flag that this must match
    // Module 08's own iteration order).
    static const uint8_t expected_row[16] = {0,0,4,4, 0,0,4,4, 8,8,12,12, 8,8,12,12};
    static const uint8_t expected_col[16] = {0,4,0,4, 8,12,8,12, 0,4,0,4, 8,12,8,12};

    bool all_correct = true;
    for (uint8_t idx = 0; idx < 16; idx++) {
        int row, col;
        BlockScanIdxToOrigin(idx, row, col);
        if (row != expected_row[idx] || col != expected_col[idx]) {
            all_correct = false;
            std::printf("    idx=%d got (%d,%d) want (%d,%d)\n",
                        idx, row, col, expected_row[idx], expected_col[idx]);
        }
    }
    CHECK(all_correct, "all 16 block-scan indices map to expected (row,col) origins");
}

// ---------------------------------------------------------------------
static void test_recon_block4x4() {
    std::printf("test_recon_block4x4\n");
    uint8_t pred[4][4];
    int16_t residual[4][4];
    uint8_t recon[4][4];
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++) {
            pred[r][c] = 50;
            residual[r][c] = r * 4 + c;  // 0..15
        }
    ReconstructBlock4x4(pred, residual, recon);

    bool all_correct = true;
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++)
            if (recon[r][c] != 50 + (r * 4 + c)) all_correct = false;
    CHECK(all_correct, "4x4 block add+clip matches expected, no clipping triggered");
}

// ---------------------------------------------------------------------
// Whole-MB path: I_16x16 (or, equivalently for this module, any inter
// MB — the control path is identical, only tuser.is_intra/is_i16 differ).
// Residual now arrives as 16 ResidualLuma4x4Beat (one per 4x4 block) plus
// one ResidualChromaMetaBeat, instead of a single MbResidualWithFault.
static void test_top_whole_mb_path() {
    std::printf("test_top_whole_mb_path (I_16x16 / inter control path)\n");

    hls::stream<ResidualLuma4x4Beat>    residual_luma_in;
    hls::stream<ResidualChromaMetaBeat> residual_chroma_meta_in;
    hls::stream<MbTuser>                tuser_in;
    hls::stream<PredictedMb>            pred_mb_in;
    hls::stream<Pred4x4Block>           pred4x4_in;         // unused this path
    hls::stream<ReconFeedback4x4>       recon_feedback_out; // unused this path
    hls::stream<ReconstructedMb>        recon_out;
    hls::stream<MbFaultReport>          fault_out;
    hls::stream<MbDoneToken>            done_token_out;

    for (uint8_t idx = 0; idx < 16; idx++) {
        ResidualLuma4x4Beat rb;
        rb.block_scan_idx = idx;
        for (int r = 0; r < 4; r++)
            for (int c = 0; c < 4; c++) rb.samples[r][c] = 1;
        residual_luma_in.write(rb);
    }

    ResidualChromaMetaBeat cb;
    cb.frame_num = 7;
    cb.mb_addr = 42;
    cb.fault_code = IQIT_FAULT_NONE;
    for (int r = 0; r < 8; r++)
        for (int c = 0; c < 8; c++) { cb.residual_u[r][c] = 2; cb.residual_v[r][c] = 3; }
    residual_chroma_meta_in.write(cb);

    MbTuser tuser;
    tuser.mb_x = 5; tuser.mb_y = 1; tuser.is_intra = false; tuser.is_i16 = false;
    tuser.is_skip = false; tuser.qp = 26; tuser.block_id = 0; tuser.is_last_block = true;
    tuser_in.write(tuser);

    PredictedMb pred;
    for (int r = 0; r < 16; r++)
        for (int c = 0; c < 16; c++) pred.pred_y[r][c] = 100;
    for (int r = 0; r < 8; r++)
        for (int c = 0; c < 8; c++) { pred.pred_u[r][c] = 110; pred.pred_v[r][c] = 120; }
    pred_mb_in.write(pred);

    recon_adder_top(residual_luma_in, residual_chroma_meta_in, tuser_in, pred_mb_in,
                     pred4x4_in, recon_feedback_out, recon_out, fault_out, done_token_out);

    CHECK(recon_feedback_out.empty(), "no recon_feedback traffic on the whole-MB path");

    ReconstructedMb recon = recon_out.read();
    bool luma_ok = true, chroma_ok = true;
    for (int r = 0; r < 16; r++)
        for (int c = 0; c < 16; c++)
            if (recon.recon_y[r][c] != 101) luma_ok = false;
    for (int r = 0; r < 8; r++)
        for (int c = 0; c < 8; c++) {
            if (recon.recon_u[r][c] != 112) chroma_ok = false;
            if (recon.recon_v[r][c] != 123) chroma_ok = false;
        }
    CHECK(luma_ok, "whole-MB luma reconstructed correctly (100+1), reassembled from 16 beats");
    CHECK(chroma_ok, "whole-MB chroma reconstructed correctly (110+2, 120+3)");
    CHECK(recon.frame_num == 7 && recon.mb_addr == 42, "identity fields carried through from chroma-meta beat");

    MbFaultReport fr = fault_out.read();
    CHECK(fr.fault_code == IQIT_FAULT_NONE && fr.mb_addr == 42, "fault report passes through unchanged (NONE)");

    MbDoneToken tok = done_token_out.read();
    CHECK(tok.valid && tok.mb_addr == 42 && tok.mb_x == 5 && tok.mb_y == 1,
          "done token emitted with correct MB identity, after data was already written");
}

// ---------------------------------------------------------------------
// Fault pass-through: same whole-MB path, but IQIT_FAULT_SATURATION_CLAMP
// must still reconstruct (not suppress),
// and must still surface unchanged on fault_out. fault_code
// now lives on the chroma-meta beat rather than a per-MB MbResidualWithFault.
static void test_saturation_clamp_pass_through() {
    std::printf("test_saturation_clamp_pass_through\n");

    hls::stream<ResidualLuma4x4Beat>    residual_luma_in;
    hls::stream<ResidualChromaMetaBeat> residual_chroma_meta_in;
    hls::stream<MbTuser>                tuser_in;
    hls::stream<PredictedMb>            pred_mb_in;
    hls::stream<Pred4x4Block>           pred4x4_in;
    hls::stream<ReconFeedback4x4>       recon_feedback_out;
    hls::stream<ReconstructedMb>        recon_out;
    hls::stream<MbFaultReport>          fault_out;
    hls::stream<MbDoneToken>            done_token_out;

    for (uint8_t idx = 0; idx < 16; idx++) {
        ResidualLuma4x4Beat rb;
        rb.block_scan_idx = idx;
        for (int r = 0; r < 4; r++)
            for (int c = 0; c < 4; c++) rb.samples[r][c] = 32767;  // clamp value
        residual_luma_in.write(rb);
    }

    ResidualChromaMetaBeat cb;
    cb.frame_num = 1;
    cb.mb_addr = 9;
    cb.fault_code = IQIT_FAULT_SATURATION_CLAMP;
    for (int r = 0; r < 8; r++)
        for (int c = 0; c < 8; c++) { cb.residual_u[r][c] = 0; cb.residual_v[r][c] = 0; }
    residual_chroma_meta_in.write(cb);

    MbTuser tuser;
    tuser.mb_x = 0; tuser.mb_y = 0; tuser.is_intra = true; tuser.is_i16 = true; // I_16x16
    tuser.is_skip = false; tuser.qp = 51; tuser.block_id = 0; tuser.is_last_block = true;
    tuser_in.write(tuser);

    PredictedMb pred;
    for (int r = 0; r < 16; r++)
        for (int c = 0; c < 16; c++) pred.pred_y[r][c] = 128;
    for (int r = 0; r < 8; r++)
        for (int c = 0; c < 8; c++) { pred.pred_u[r][c] = 128; pred.pred_v[r][c] = 128; }
    pred_mb_in.write(pred);

    recon_adder_top(residual_luma_in, residual_chroma_meta_in, tuser_in, pred_mb_in,
                     pred4x4_in, recon_feedback_out, recon_out, fault_out, done_token_out);

    ReconstructedMb recon = recon_out.read();
    bool clipped_not_suppressed = true;
    for (int r = 0; r < 16; r++)
        for (int c = 0; c < 16; c++)
            if (recon.recon_y[r][c] != 255) clipped_not_suppressed = false;
    CHECK(clipped_not_suppressed,
          "saturated residual reconstructs (clips to 255) rather than being suppressed to plain prediction");

    MbFaultReport fr = fault_out.read();
    CHECK(fr.fault_code == IQIT_FAULT_SATURATION_CLAMP, "fault code passed through unchanged, not swallowed");
}

// ---------------------------------------------------------------------
// I_4x4 path: sixteen-block handshake. Uses a distinct residual value
// per block (its scan index) so a scan-order/origin-mapping bug would
// show up as a wrong value landing in the wrong place, not just a
// uniformly-wrong-but-coincidentally-passing block. Residual now arrives
// pre-chunked per block (ResidualLuma4x4Beat), one beat per Pred4x4Block,
// rather than extracted from a full residual_y plane.
static void test_top_i4x4_path() {
    std::printf("test_top_i4x4_path\n");

    hls::stream<ResidualLuma4x4Beat>    residual_luma_in;
    hls::stream<ResidualChromaMetaBeat> residual_chroma_meta_in;
    hls::stream<MbTuser>                tuser_in;
    hls::stream<PredictedMb>            pred_mb_in;
    hls::stream<Pred4x4Block>           pred4x4_in;
    hls::stream<ReconFeedback4x4>       recon_feedback_out;
    hls::stream<ReconstructedMb>        recon_out;
    hls::stream<MbFaultReport>          fault_out;
    hls::stream<MbDoneToken>            done_token_out;

    MbTuser tuser;
    tuser.mb_x = 2; tuser.mb_y = 2; tuser.is_intra = true; tuser.is_i16 = false;  // I_4x4
    tuser.is_skip = false; tuser.qp = 20; tuser.block_id = 0; tuser.is_last_block = true;
    tuser_in.write(tuser);

    // Producer side of the per-block handshake: for each of the 16
    // blocks, push a Pred4x4Block and its matching ResidualLuma4x4Beat,
    // in the same order, mirroring how
    // Module 08 behaves (predict, block on feedback, predict next)
    // — the residual chunking rides alongside that same per-block cadence
    // now instead of being pre-extracted from a full-MB struct.
    for (uint8_t idx = 0; idx < 16; idx++) {
        Pred4x4Block p;
        p.block_scan_idx = idx;
        for (int r = 0; r < 4; r++)
            for (int c = 0; c < 4; c++)
                p.samples[r][c] = 50;  // flat prediction, easy to check
        pred4x4_in.write(p);

        ResidualLuma4x4Beat rb;
        rb.block_scan_idx = idx;
        for (int r = 0; r < 4; r++)
            for (int c = 0; c < 4; c++)
                rb.samples[r][c] = 10 * idx;  // distinct value per block
        residual_luma_in.write(rb);
    }

    ResidualChromaMetaBeat cb;
    cb.frame_num = 3;
    cb.mb_addr = 100;
    cb.fault_code = IQIT_FAULT_NONE;
    for (int r = 0; r < 8; r++)
        for (int c = 0; c < 8; c++) { cb.residual_u[r][c] = 1; cb.residual_v[r][c] = 1; }
    residual_chroma_meta_in.write(cb);

    PredictedMb pred_chroma_carrier;  // luma fields unused for this MB type
    for (int r = 0; r < 8; r++)
        for (int c = 0; c < 8; c++) {
            pred_chroma_carrier.pred_u[r][c] = 60;
            pred_chroma_carrier.pred_v[r][c] = 70;
        }
    pred_mb_in.write(pred_chroma_carrier);

    recon_adder_top(residual_luma_in, residual_chroma_meta_in, tuser_in, pred_mb_in,
                     pred4x4_in, recon_feedback_out, recon_out, fault_out, done_token_out);

    CHECK(recon_feedback_out.size() == 16, "exactly 16 feedback transactions emitted, one per 4x4 block");

    bool feedback_correct = true;
    for (uint8_t expected_idx = 0; expected_idx < 16; expected_idx++) {
        ReconFeedback4x4 fb = recon_feedback_out.read();
        if (fb.block_scan_idx != expected_idx) feedback_correct = false;
        int expected_val = 50 + 10 * expected_idx;
        if (expected_val > 255) expected_val = 255;
        for (int r = 0; r < 4; r++)
            for (int c = 0; c < 4; c++)
                if (fb.samples[r][c] != expected_val) feedback_correct = false;
    }
    CHECK(feedback_correct, "feedback returned in block order with correct (pred+residual) values per block");

    ReconstructedMb recon = recon_out.read();
    bool luma_placed_correctly = true;
    for (uint8_t idx = 0; idx < 16; idx++) {
        int row, col;
        BlockScanIdxToOrigin(idx, row, col);
        int expected_val = 50 + 10 * idx;
        if (expected_val > 255) expected_val = 255;
        for (int r = 0; r < 4; r++)
            for (int c = 0; c < 4; c++)
                if (recon.recon_y[row + r][col + c] != expected_val) luma_placed_correctly = false;
    }
    CHECK(luma_placed_correctly, "final reconstructed MB has each block's value in its correct raster position");

    CHECK(recon.frame_num == 3 && recon.mb_addr == 100, "identity fields carried through from chroma-meta beat on I_4x4 path too");

    bool chroma_ok = true;
    for (int r = 0; r < 8; r++)
        for (int c = 0; c < 8; c++) {
            if (recon.recon_u[r][c] != 61) chroma_ok = false;
            if (recon.recon_v[r][c] != 71) chroma_ok = false;
        }
    CHECK(chroma_ok, "I_4x4 MB's chroma still reconstructed via whole-block path (60+1, 70+1)");
}

// ---------------------------------------------------------------------
// Ratified I_4x4 path:
// I_4x4 self-hosted luma reconstruction directly in pred_mb_in.pred_y,
// no pred4x4_in / recon_feedback_out round-trip traffic.
static void test_top_i4x4_ratified_path() {
    std::printf("test_top_i4x4_ratified_path (§5.3 ratified framing)\n");

    hls::stream<ResidualLuma4x4Beat>    residual_luma_in;
    hls::stream<ResidualChromaMetaBeat> residual_chroma_meta_in;
    hls::stream<MbTuser>                tuser_in;
    hls::stream<PredictedMb>            pred_mb_in;
    hls::stream<Pred4x4Block>           pred4x4_in;
    hls::stream<ReconFeedback4x4>       recon_feedback_out;
    hls::stream<ReconstructedMb>        recon_out;
    hls::stream<MbFaultReport>          fault_out;
    hls::stream<MbDoneToken>            done_token_out;

    // 1. Setup tuser for I_4x4
    MbTuser tuser;
    tuser.is_intra = true;
    tuser.is_i16   = false; // I_4x4
    tuser.is_skip  = false;
    tuser.qp       = 28;
    tuser.mb_x     = 10;
    tuser.mb_y     = 20;
    tuser_in.write(tuser);

    // 2. Supply 16 dummy residual beats (drained per §5.3)
    for (uint8_t idx = 0; idx < 16; idx++) {
        ResidualLuma4x4Beat rb;
        rb.block_scan_idx = idx;
        for (int r = 0; r < 4; r++)
            for (int c = 0; c < 4; c++) rb.samples[r][c] = 999;
        residual_luma_in.write(rb);
    }

    // 3. PredictedMb: carries Module 08's self-reconstructed luma (value 175)
    PredictedMb pred;
    for (int r = 0; r < 16; r++)
        for (int c = 0; c < 16; c++) pred.pred_y[r][c] = 175;
    for (int r = 0; r < 8; r++)
        for (int c = 0; c < 8; c++) { pred.pred_u[r][c] = 50; pred.pred_v[r][c] = 60; }
    pred_mb_in.write(pred);

    // 4. Chroma residual beat
    ResidualChromaMetaBeat cb;
    cb.frame_num  = 3;
    cb.mb_addr    = 2410;
    cb.fault_code = IQIT_FAULT_NONE;
    for (int r = 0; r < 8; r++)
        for (int c = 0; c < 8; c++) { cb.residual_u[r][c] = 5; cb.residual_v[r][c] = -10; }
    residual_chroma_meta_in.write(cb);

    // Run recon_adder_top — pred4x4_in is EMPTY, triggering the ratified §5.3 path
    recon_adder_top(residual_luma_in, residual_chroma_meta_in, tuser_in, pred_mb_in,
                    pred4x4_in, recon_feedback_out, recon_out, fault_out, done_token_out);

    CHECK(recon_feedback_out.empty(), "no recon_feedback traffic on ratified §5.3 path");
    CHECK(residual_luma_in.empty(), "residual luma beats drained on ratified §5.3 path");

    ReconstructedMb recon = recon_out.read();
    bool luma_ok = true;
    for (int r = 0; r < 16; r++)
        for (int c = 0; c < 16; c++)
            if (recon.recon_y[r][c] != 175) luma_ok = false;
    CHECK(luma_ok, "self-reconstructed luma passed through directly to recon_y (175)");

    bool chroma_ok = true;
    for (int r = 0; r < 8; r++)
        for (int c = 0; c < 8; c++) {
            if (recon.recon_u[r][c] != 55) chroma_ok = false;  // 50 + 5
            if (recon.recon_v[r][c] != 50) chroma_ok = false;  // 60 - 10
        }
    CHECK(chroma_ok, "chroma reconstructed normally (50+5=55, 60-10=50)");
    CHECK(recon.frame_num == 3 && recon.mb_addr == 2410, "identity fields match");

    MbDoneToken tok = done_token_out.read();
    CHECK(tok.valid && tok.mb_addr == 2410 && tok.mb_x == 10 && tok.mb_y == 20, "done token valid");
}

// ---------------------------------------------------------------------
int main() {
    test_add_clip();
    test_whole_block_luma();
    test_whole_block_chroma();
    test_block_scan_idx_to_origin();
    test_recon_block4x4();
    test_top_whole_mb_path();
    test_saturation_clamp_pass_through();
    test_top_i4x4_path();
    test_top_i4x4_ratified_path();

    std::printf("\n%d/%d checks passed\n", g_checks - g_failures, g_checks);
    return g_failures == 0 ? 0 : 1;
}