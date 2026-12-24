// intra_egress_adapter_tb.cpp — Unit testbench for Module 08 streaming egress adapter
//
// Tests that intra_pred_egress_adapter:
// 1. Correctly invokes intra_pred_mb_top.
// 2. Correctly serializes pred_y for I_16x16 into PredictedMb stream.
// 3. Correctly serializes self-reconstructed recon_y into PredictedMb.pred_y for I_4x4 per §5.3.
// 4. Correctly produces MbTuser with is_intra=true, is_i16, coordinates, qp.
//

#include "../src/intra_egress_adapter.h"
#include <cassert>
#include <cstdio>
#include <cstring>

static int total_passed = 0;

void test_i16_adapter_smoke() {
    MbId mb_id{1u, 125u}; // mb_x = 5, mb_y = 1
    IntraModeInfo mode_info{};
    mode_info.is_i16 = true;
    mode_info.i16_luma_mode = I16_DC;
    mode_info.chroma_mode = IC_DC;

    Neighbor16Ctx ctx16{};
    ctx16.top_avail = true;
    ctx16.left_avail = true;
    std::memset(ctx16.top, 60, sizeof(ctx16.top));
    std::memset(ctx16.left, 80, sizeof(ctx16.left));

    NeighborChroma8Ctx ctx_u{}, ctx_v{};
    ctx_u.top_avail = true; ctx_u.left_avail = true;
    std::memset(ctx_u.top, 90, sizeof(ctx_u.top));
    std::memset(ctx_u.left, 90, sizeof(ctx_u.left));
    ctx_v = ctx_u;

    int16_t res_y[16][16]{};

    hls::stream<PredictedMb> pred_mb_out("pred_mb_out");
    hls::stream<MbTuser>     tuser_out("tuser_out");

    intra_pred_egress_adapter(
        mb_id, mode_info, ctx16, ctx_u, ctx_v, res_y, IQIT_FAULT_NONE, 24,
        pred_mb_out, tuser_out
    );

    assert(!pred_mb_out.empty());
    assert(!tuser_out.empty());

    PredictedMb pmb = pred_mb_out.read();
    MbTuser tuser = tuser_out.read();

    // Verify PredictedMb content (DC of 60 and 80 is (60*16 + 80*16 + 16)>>5 = 70)
    for (int r = 0; r < 16; r++) {
        for (int c = 0; c < 16; c++) {
            assert(pmb.pred_y[r][c] == 70);
        }
    }
    for (int r = 0; r < 8; r++) {
        for (int c = 0; c < 8; c++) {
            assert(pmb.pred_u[r][c] == 90);
            assert(pmb.pred_v[r][c] == 90);
        }
    }

    // Verify MbTuser content
    assert(tuser.is_intra);
    assert(tuser.is_i16);
    assert(!tuser.is_skip);
    assert(tuser.qp == 24);
    assert(tuser.mb_x == 5);
    assert(tuser.mb_y == 1);

    printf("PASS: test_i16_adapter_smoke\n");
    total_passed++;
}

void test_i4_adapter_self_hosted_recon() {
    MbId mb_id{2u, 60u}; // mb_x = 60, mb_y = 0
    IntraModeInfo mode_info{};
    mode_info.is_i16 = false;
    for (int b = 0; b < 16; b++) mode_info.i4_luma_mode[b] = I4_DC;
    mode_info.chroma_mode = IC_DC;

    Neighbor16Ctx ctx16{};
    ctx16.top_avail = true; ctx16.left_avail = true;
    std::memset(ctx16.top, 100, sizeof(ctx16.top));
    std::memset(ctx16.left, 100, sizeof(ctx16.left));

    NeighborChroma8Ctx ctx_u{}, ctx_v{};
    ctx_u.top_avail = true; ctx_u.left_avail = true;
    std::memset(ctx_u.top, 50, sizeof(ctx_u.top));
    std::memset(ctx_u.left, 50, sizeof(ctx_u.left));
    ctx_v = ctx_u;

    int16_t res_y[16][16]{};
    // Inject residual +10 in block 0
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            res_y[r][c] = 10;
        }
    }

    hls::stream<PredictedMb> pred_mb_out("pred_mb_out");
    hls::stream<MbTuser>     tuser_out("tuser_out");

    intra_pred_egress_adapter(
        mb_id, mode_info, ctx16, ctx_u, ctx_v, res_y, IQIT_FAULT_NONE, 32,
        pred_mb_out, tuser_out
    );

    PredictedMb pmb = pred_mb_out.read();
    MbTuser tuser = tuser_out.read();

    // Verify §5.3: pred_mb.pred_y holds SELF-RECONSTRUCTED luma (100 pred + 10 res = 110 for block 0)
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            assert(pmb.pred_y[r][c] == 110);
        }
    }

    // Verify MbTuser content
    assert(tuser.is_intra);
    assert(!tuser.is_i16); // is_i16 == false identifies I_4x4
    assert(!tuser.is_skip);
    assert(tuser.qp == 32);
    assert(tuser.mb_x == 60);
    assert(tuser.mb_y == 0);

    printf("PASS: test_i4_adapter_self_hosted_recon\n");
    total_passed++;
}

int main() {
    printf("=== Starting Module 08 Streaming Egress Adapter Tests ===\n");
    test_i16_adapter_smoke();
    test_i4_adapter_self_hosted_recon();
    printf("=== All %d tests passed cleanly ===\n", total_passed);
    return 0;
}
