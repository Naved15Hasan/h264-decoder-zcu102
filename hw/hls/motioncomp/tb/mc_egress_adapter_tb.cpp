// mc_egress_adapter_tb.cpp — Unit testbench for Module 09 streaming egress adapter
//
// Tests that motion_comp_egress_adapter:
// 1. Correctly invokes motion_comp_mb16x16_top.
// 2. Correctly serializes pred_y/pred_u/pred_v into PredictedMb stream.
// 3. Correctly produces MbTuser with is_intra=false, is_skip, coordinates, qp.
// 4. Correctly produces McOutTuser with partition MVs and part_shape.
//

#include "../src/mc_egress_adapter.h"
#include <cassert>
#include <cstdio>
#include <cstring>

static int total_passed = 0;

void test_16x16_adapter_smoke() {
    McMbMeta meta{42u, 125u}; // mb_x = 125%120=5, mb_y = 125/120=1
    MvPredInput mvp{};
    mvp.mvd = MotionVector{8, -12}; // full-pel (2, -3)
    mvp.mv_a = MotionVector{0, 0}; mvp.ref_a = -1;
    mvp.mv_b = MotionVector{0, 0}; mvp.ref_b = -1;
    mvp.mv_c = MotionVector{0, 0}; mvp.ref_c = -1;
    mvp.ref_current = 0;

    uint8_t ref_luma[MC_LUMA_TILE][MC_LUMA_TILE];
    uint8_t ref_u[MC_CHROMA_TILE][MC_CHROMA_TILE];
    uint8_t ref_v[MC_CHROMA_TILE][MC_CHROMA_TILE];
    std::memset(ref_luma, 150, sizeof(ref_luma));
    std::memset(ref_u, 80, sizeof(ref_u));
    std::memset(ref_v, 190, sizeof(ref_v));

    hls::stream<PredictedMb> pred_mb_out("pred_mb_out");
    hls::stream<MbTuser>     tuser_out("tuser_out");
    hls::stream<McOutTuser>  mc_tuser_out("mc_tuser_out");

    motion_comp_egress_adapter(
        meta, mvp, mvp, MC_PART_16x16, false, true, true,
        ref_luma, ref_u, ref_v, 28,
        pred_mb_out, tuser_out, mc_tuser_out
    );

    assert(!pred_mb_out.empty());
    assert(!tuser_out.empty());
    assert(!mc_tuser_out.empty());

    PredictedMb pmb = pred_mb_out.read();
    MbTuser tuser = tuser_out.read();
    McOutTuser mc_tuser = mc_tuser_out.read();

    // Verify PredictedMb content
    for (int r = 0; r < 16; r++) {
        for (int c = 0; c < 16; c++) {
            assert(pmb.pred_y[r][c] == 150);
        }
    }
    for (int r = 0; r < 8; r++) {
        for (int c = 0; c < 8; c++) {
            assert(pmb.pred_u[r][c] == 80);
            assert(pmb.pred_v[r][c] == 190);
        }
    }

    // Verify MbTuser content
    assert(!tuser.is_intra);
    assert(!tuser.is_skip);
    assert(!tuser.is_i16);
    assert(tuser.qp == 28);
    assert(tuser.mb_x == 5);
    assert(tuser.mb_y == 1);

    // Verify McOutTuser content
    assert(mc_tuser.frame_num == 42);
    assert(mc_tuser.mb_addr == 125);
    assert(!mc_tuser.is_intra);
    assert(!mc_tuser.is_skip);
    assert(mc_tuser.part_shape == 0); // MC_PART_16x16
    assert(mc_tuser.mv0_x == 8);
    assert(mc_tuser.mv0_y == -12);

    printf("PASS: test_16x16_adapter_smoke\n");
    total_passed++;
}

void test_pskip_adapter() {
    McMbMeta meta{10u, 240u}; // mb_x = 0, mb_y = 2
    MvPredInput mvp{};
    mvp.mv_a = MotionVector{0, 0}; mvp.ref_a = 0; // Trigger P_Skip zero MV rule
    mvp.ref_current = 0;

    uint8_t ref_luma[MC_LUMA_TILE][MC_LUMA_TILE];
    uint8_t ref_u[MC_CHROMA_TILE][MC_CHROMA_TILE];
    uint8_t ref_v[MC_CHROMA_TILE][MC_CHROMA_TILE];
    std::memset(ref_luma, 100, sizeof(ref_luma));
    std::memset(ref_u, 110, sizeof(ref_u));
    std::memset(ref_v, 120, sizeof(ref_v));

    hls::stream<PredictedMb> pred_mb_out("pred_mb_out");
    hls::stream<MbTuser>     tuser_out("tuser_out");
    hls::stream<McOutTuser>  mc_tuser_out("mc_tuser_out");

    motion_comp_egress_adapter(
        meta, mvp, mvp, MC_PART_16x16, true, true, true,
        ref_luma, ref_u, ref_v, 26,
        pred_mb_out, tuser_out, mc_tuser_out
    );

    PredictedMb pmb = pred_mb_out.read();
    MbTuser tuser = tuser_out.read();
    McOutTuser mc_tuser = mc_tuser_out.read();

    assert(tuser.is_skip);
    assert(!tuser.is_intra);
    assert(tuser.mb_x == 0);
    assert(tuser.mb_y == 2);

    assert(mc_tuser.is_skip);
    assert(mc_tuser.mv0_x == 0);
    assert(mc_tuser.mv0_y == 0);

    printf("PASS: test_pskip_adapter\n");
    total_passed++;
}

void test_partition_16x8_adapter() {
    McMbMeta meta{1u, 50u};
    MvPredInput p0{}, p1{};
    p0.mvd = MotionVector{4, 4};
    p0.mv_b = MotionVector{16, 20}; p0.ref_b = 0; p0.ref_current = 0;

    p1.mvd = MotionVector{-4, 8};
    p1.mv_a = MotionVector{8, 12}; p1.ref_a = 0; p1.ref_current = 0;

    uint8_t ref_luma[MC_LUMA_TILE][MC_LUMA_TILE];
    uint8_t ref_u[MC_CHROMA_TILE][MC_CHROMA_TILE];
    uint8_t ref_v[MC_CHROMA_TILE][MC_CHROMA_TILE];
    std::memset(ref_luma, 64, sizeof(ref_luma));
    std::memset(ref_u, 128, sizeof(ref_u));
    std::memset(ref_v, 128, sizeof(ref_v));

    hls::stream<PredictedMb> pred_mb_out("pred_mb_out");
    hls::stream<MbTuser>     tuser_out("tuser_out");
    hls::stream<McOutTuser>  mc_tuser_out("mc_tuser_out");

    motion_comp_egress_adapter(
        meta, p0, p1, MC_PART_16x8, false, true, true,
        ref_luma, ref_u, ref_v, 30,
        pred_mb_out, tuser_out, mc_tuser_out
    );

    PredictedMb pmb = pred_mb_out.read();
    MbTuser tuser = tuser_out.read();
    McOutTuser mc_tuser = mc_tuser_out.read();

    assert(tuser.qp == 30);
    assert(mc_tuser.part_shape == 1); // MC_PART_16x8
    assert(mc_tuser.mv0_x == 20); // 16 + 4
    assert(mc_tuser.mv0_y == 24); // 20 + 4
    assert(mc_tuser.mv1_x == 4);  // 8 - 4
    assert(mc_tuser.mv1_y == 20); // 12 + 8

    printf("PASS: test_partition_16x8_adapter\n");
    total_passed++;
}

int main() {
    printf("=== Starting Module 09 Streaming Egress Adapter Tests ===\n");
    test_16x16_adapter_smoke();
    test_pskip_adapter();
    test_partition_16x8_adapter();
    printf("=== All %d tests passed cleanly ===\n", total_passed);
    return 0;
}
