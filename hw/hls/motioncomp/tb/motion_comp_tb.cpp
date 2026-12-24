// motion_comp_tb.cpp -- C-sim sanity tests for Module 09.
// Same caveat as Module 08's testbench: these check known analytic
// invariants (flat-field passthrough, full-pel exactness, median-predictor
// edge cases), not JM-19.1 bit-exactness. That needs real golden vectors.
//
// AREA-FIX PASS (2026-09): only test_mb_top_level_smoke changed, to match
// motion_comp_mb16x16_top's new raw-array / split-output signature. Every
// other test is unchanged -- ReconstructMv/Skip and the interpolation
// math itself were not touched by the area fix.
#include <cstdio>
#include <cstring>
#include "../src/motion_comp.h"

static int failures = 0;
static void check(bool cond, const char* msg) {
    if (!cond) { printf("FAIL: %s\n", msg); failures++; }
    else       { printf("pass: %s\n", msg); }
}

static MvPredInput mk(MotionVector a, int ra, MotionVector b, int rb,
                      MotionVector c, int rc, int cur, MotionVector mvd) {
    MvPredInput in{};
    in.mv_a = a; in.ref_a = ra;
    in.mv_b = b; in.ref_b = rb;
    in.mv_c = c; in.ref_c = rc;
    in.ref_current = cur;
    in.mvd = mvd;
    return in;
}

void test_mv_predictor_first_mb() {
    MvPredInput in = mk({0,0},-1, {0,0},-1, {0,0},-1, 0, {4,-2});
    MotionVector mv = ReconstructMv(in);
    check(mv.mvx == 4 && mv.mvy == -2, "MV predictor: no neighbors (all ref -1) -> zero matches -> median 0, mv=mvd");
}

void test_mv_predictor_left_only() {
    MvPredInput in = mk({8,8},0, {0,0},-1, {0,0},-1, 0, {0,0});
    MotionVector mv = ReconstructMv(in);
    check(mv.mvx == 8 && mv.mvy == 8, "MV predictor: only A matches ref -> predictor = mv_a (mb=4684 shape)");
}

void test_mv_predictor_median() {
    MvPredInput in = mk({0,0},0, {4,4},0, {8,8},0, 0, {0,0});
    MotionVector mv = ReconstructMv(in);
    check(mv.mvx == 4 && mv.mvy == 4, "MV predictor: all three match -> median(0,4,8) = 4");
}

void test_mv_predictor_top_right_substitution() {
    MvPredInput in = mk({0,0},0, {10,10},0, {20,20},0, 0, {0,0});
    MotionVector mv = ReconstructMv(in);
    check(mv.mvx == 10 && mv.mvy == 10, "MV predictor: C (post-substitution) participates in median(0,10,20)=10");
}

void test_mv_predictor_two_matches_median() {
    MvPredInput in = mk({6,6},0, {2,2},0, {0,0},-1, 0, {0,0});
    MotionVector mv = ReconstructMv(in);
    check(mv.mvx == 2 && mv.mvy == 2, "MV predictor: two matches -> median(6,2,0)=2, NOT single-neighbor");
}

void test_mv_predictor_single_match_overrides_median() {
    MvPredInput in = mk({50,50},0, {0,0},1, {10,10},1, 0, {0,0});
    MotionVector mv = ReconstructMv(in);
    check(mv.mvx == 50 && mv.mvy == 50, "MV predictor: single ref match on A overrides median");
}

void test_mv_predictor_single_match_on_b_with_mvd() {
    MvPredInput in = mk({9,9},1, {-6,10},0, {3,3},1, 0, {1,1});
    MotionVector mv = ReconstructMv(in);
    check(mv.mvx == -5 && mv.mvy == 11, "MV predictor: single match on B, mv = mv_b + mvd");
}

void test_mv_predictor_zero_matches_real_neighbors() {
    MvPredInput in = mk({8,8},1, {4,4},1, {0,0},-1, 0, {0,0});
    MotionVector mv = ReconstructMv(in);
    check(mv.mvx == 4 && mv.mvy == 4, "MV predictor: zero matches -> median(8,4,0)=4");
}

static MvSkipInput mks(bool aa, MotionVector a, int ra, bool ba, MotionVector b, int rb,
                       MotionVector c, int rc) {
    MvSkipInput s{};
    s.a_avail = aa; s.b_avail = ba;
    s.nb = mk(a, ra, b, rb, c, rc, 0, {0, 0});
    return s;
}
static bool skip_is(const MvSkipInput& s, int x, int y) {
    MotionVector mv = ReconstructMvSkip(s);
    return mv.mvx == x && mv.mvy == y;
}
void test_pskip() {
    check(skip_is(mks(false,{0,0},-1, true,{8,8},0, {4,4},0), 0, 0), "P_Skip: A unavailable -> zero MV");
    check(skip_is(mks(true,{8,8},0, false,{0,0},-1, {4,4},0), 0, 0), "P_Skip: B unavailable -> zero MV");
    check(skip_is(mks(true,{0,0},0, true,{8,8},0, {4,4},0), 0, 0),   "P_Skip: A ref0 mv0 -> zero (median would give 4)");
    check(skip_is(mks(true,{8,8},0, true,{0,0},0, {4,4},0), 0, 0),   "P_Skip: B ref0 mv0 -> zero (median would give 4)");
    check(skip_is(mks(true,{4,4},0, true,{8,8},0, {0,0},-1), 4, 4),  "P_Skip: two ref matches -> median(4,8,0)=4");
    check(skip_is(mks(true,{6,6},0, true,{0,0},-1, {0,0},-1), 6, 6), "P_Skip: single match on A -> mv_a");
    check(skip_is(mks(true,{0,0},-1, true,{9,9},0, {0,0},-1), 9, 9), "P_Skip: intra A is AVAILABLE (ref -1), not zero rule; single match on B");
    check(skip_is(mks(true,{3,3},1, true,{5,5},1, {7,7},1), 5, 5),   "P_Skip: no ref matches -> median(3,5,7)=5");
}

static RefTileLuma flat_luma(uint8_t v) {
    RefTileLuma t;
    for (int y = 0; y < MC_LUMA_TILE; y++)
        for (int x = 0; x < MC_LUMA_TILE; x++)
            t.px[y][x] = v;
    return t;
}
static RefTileChroma flat_chroma(uint8_t v) {
    RefTileChroma t;
    for (int y = 0; y < MC_CHROMA_TILE; y++)
        for (int x = 0; x < MC_CHROMA_TILE; x++)
            t.px[y][x] = v;
    return t;
}

static void to_raw_luma(const RefTileLuma& t, uint8_t out[MC_LUMA_TILE][MC_LUMA_TILE]) {
    for (int y = 0; y < MC_LUMA_TILE; y++)
        for (int x = 0; x < MC_LUMA_TILE; x++)
            out[y][x] = t.px[y][x];
}
static void to_raw_chroma(const RefTileChroma& t, uint8_t out[MC_CHROMA_TILE][MC_CHROMA_TILE]) {
    for (int y = 0; y < MC_CHROMA_TILE; y++)
        for (int x = 0; x < MC_CHROMA_TILE; x++)
            out[y][x] = t.px[y][x];
}

static RefTileLuma ramp_luma(bool horizontal, int K) {
    RefTileLuma t;
    for (int y = 0; y < MC_LUMA_TILE; y++)
        for (int x = 0; x < MC_LUMA_TILE; x++)
            t.px[y][x] = (uint8_t)(8 * ((horizontal ? x : y) - 2) + K);
    return t;
}
static bool quarter_pel_ok(const RefTileLuma& t, int dx, int dy, bool horizontal, int want_off) {
    MotionVector mv{(int16_t)dx, (int16_t)dy};
    uint8_t o[4][4];
    InterpLuma4x4(t, 4, 4, mv, o);
    for (int by = 0; by < 4; by++)
        for (int bx = 0; bx < 4; bx++) {
            int coord = 4 + (horizontal ? bx : by);
            if (o[by][bx] != 8 * coord + want_off) return false;
        }
    return true;
}
void test_luma_quarter_pel_f_i_k_q() {
    RefTileLuma h = ramp_luma(true, 20), v = ramp_luma(false, 20);
    check(quarter_pel_ok(h, 2, 1, true, 24),  "Luma f (2,1), horizontal ramp: (b+j+1)>>1");
    check(quarter_pel_ok(h, 1, 2, true, 22),  "Luma i (1,2), horizontal ramp: (h+j+1)>>1");
    check(quarter_pel_ok(h, 3, 2, true, 26),  "Luma k (3,2), horizontal ramp: (j+m+1)>>1");
    check(quarter_pel_ok(h, 2, 3, true, 24),  "Luma q (2,3), horizontal ramp: (j+s+1)>>1");
    check(quarter_pel_ok(v, 2, 1, false, 22), "Luma f (2,1), vertical ramp: (b+j+1)>>1");
    check(quarter_pel_ok(v, 1, 2, false, 24), "Luma i (1,2), vertical ramp: (h+j+1)>>1");
    check(quarter_pel_ok(v, 3, 2, false, 24), "Luma k (3,2), vertical ramp: (j+m+1)>>1");
    check(quarter_pel_ok(v, 2, 3, false, 26), "Luma q (2,3), vertical ramp: (j+s+1)>>1");
}

void test_luma_fullpel_exact_copy() {
    RefTileLuma t = flat_luma(0);
    for (int y = 0; y < 4; y++)
        for (int x = 0; x < 4; x++)
            t.px[y + 2][x + 2] = (uint8_t)(10 * y + x);
    MotionVector mv{0, 0};
    uint8_t out[4][4];
    InterpLuma4x4(t, 0, 0, mv, out);
    bool ok = true;
    for (int y = 0; y < 4; y++)
        for (int x = 0; x < 4; x++)
            if (out[y][x] != (uint8_t)(10 * y + x)) ok = false;
    check(ok, "Luma full-pel (dx=0,dy=0) is an exact copy of the reference");
}

void test_luma_flat_field_invariant() {
    RefTileLuma t = flat_luma(123);
    bool ok = true;
    for (int dx = 0; dx < 4 && ok; dx++) {
        for (int dy = 0; dy < 4 && ok; dy++) {
            MotionVector mv{(int16_t)dx, (int16_t)dy};
            uint8_t out[4][4];
            InterpLuma4x4(t, 0, 0, mv, out);
            for (int y = 0; y < 4; y++)
                for (int x = 0; x < 4; x++)
                    if (out[y][x] != 123) ok = false;
        }
    }
    check(ok, "Luma interpolation on a flat=123 field reproduces 123 at all 16 sub-pel positions");
}

void test_chroma_flat_field_invariant() {
    RefTileChroma t = flat_chroma(200);
    bool ok = true;
    for (int mvx = 0; mvx < 8 && ok; mvx++) {
        for (int mvy = 0; mvy < 8 && ok; mvy++) {
            MotionVector mv{(int16_t)mvx, (int16_t)mvy};
            uint8_t out[4][4];
            InterpChroma4x4(t, 0, 0, mv, out);
            for (int y = 0; y < 4; y++)
                for (int x = 0; x < 4; x++)
                    if (out[y][x] != 200) ok = false;
        }
    }
    check(ok, "Chroma bilinear on a flat=200 field reproduces 200 at all 64 eighth-pel positions");
}

void test_chroma_bilinear_midpoint() {
    RefTileChroma t = flat_chroma(0);
    t.px[0][0] = 0; t.px[0][1] = 100; t.px[1][0] = 0; t.px[1][1] = 100;
    MotionVector mv{4, 0};
    uint8_t out[4][4];
    InterpChroma4x4(t, 0, 0, mv, out);
    check(out[0][0] == 50, "Chroma bilinear halfway between 0 and 100 horizontally -> 50");
}

void test_mb_top_level_smoke() {
    McMbMeta mb{};
    mb.frame_num = 5; mb.mb_addr = 100;
    MvPredInput mvin{};
    mvin.mvd = {0, 0};

    RefTileLuma tl = flat_luma(64);
    RefTileChroma tu = flat_chroma(70), tv = flat_chroma(80);

    uint8_t raw_luma[MC_LUMA_TILE][MC_LUMA_TILE];
    uint8_t raw_cu[MC_CHROMA_TILE][MC_CHROMA_TILE];
    uint8_t raw_cv[MC_CHROMA_TILE][MC_CHROMA_TILE];
    to_raw_luma(tl, raw_luma);
    to_raw_chroma(tu, raw_cu);
    to_raw_chroma(tv, raw_cv);

    uint8_t pred_y[16][16], pred_u[8][8], pred_v[8][8];
    uint32_t frame_num_out;
    uint16_t mb_addr_out;
    bool is_intra_out;
    MotionVector mvout, mvout_p1;

    motion_comp_mb16x16_top(mb, mvin, mvin, MC_PART_16x16, false, true, true, raw_luma, raw_cu, raw_cv,
                             pred_y, pred_u, pred_v,
                             frame_num_out, mb_addr_out, is_intra_out, mvout, mvout_p1);

    bool ok = true;
    for (int y = 0; y < 16; y++) for (int x = 0; x < 16; x++) if (pred_y[y][x] != 64) ok = false;
    for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++)
        if (pred_u[y][x] != 70 || pred_v[y][x] != 80) ok = false;
    check(ok && mb_addr_out == 100 && !is_intra_out,
          "MC top-level: zero-MV flat reference reproduces flat prediction MB-wide (post area-fix signature)");
}

void test_mb_top_level_pskip_smoke() {
    McMbMeta mb{};
    mb.frame_num = 6; mb.mb_addr = 101;
    MvPredInput mvin{};
    mvin.mv_a = {0, 0}; mvin.ref_a = 0;
    mvin.mv_b = {8, 8}; mvin.ref_b = 0;

    RefTileLuma tl = flat_luma(50);
    RefTileChroma tu = flat_chroma(60), tv = flat_chroma(70);
    uint8_t raw_luma[MC_LUMA_TILE][MC_LUMA_TILE];
    uint8_t raw_cu[MC_CHROMA_TILE][MC_CHROMA_TILE];
    uint8_t raw_cv[MC_CHROMA_TILE][MC_CHROMA_TILE];
    to_raw_luma(tl, raw_luma);
    to_raw_chroma(tu, raw_cu);
    to_raw_chroma(tv, raw_cv);

    uint8_t pred_y[16][16], pred_u[8][8], pred_v[8][8];
    uint32_t frame_num_out;
    uint16_t mb_addr_out;
    bool is_intra_out;
    MotionVector mvout, mvout_p1;

    // Test A ref0 mv0 -> zero MV skip derivation through top-level
    motion_comp_mb16x16_top(mb, mvin, mvin, MC_PART_16x16, true, true, true, raw_luma, raw_cu, raw_cv,
                             pred_y, pred_u, pred_v,
                             frame_num_out, mb_addr_out, is_intra_out, mvout, mvout_p1);

    check(mvout.mvx == 0 && mvout.mvy == 0 && mb_addr_out == 101 && !is_intra_out,
          "MC top-level P_Skip smoke: A ref0 mv0 derives zero MV through top-level call path");
}

void test_part_reconstruct_rules() {
    // 16x8 part 0: B matches ref_current -> directional predictor is B
    MvPredInput in0{};
    in0.mv_b = {12, -4}; in0.ref_b = 0; in0.ref_current = 0;
    in0.mv_a = {4, 4};   in0.ref_a = 1;
    in0.mvd = {2, 1};
    MotionVector mv0 = ReconstructMvPart(in0, MC_PART_16x8, 0);
    check(mv0.mvx == 14 && mv0.mvy == -3, "16x8 part 0: B matches ref -> pred=B, mv=B+mvd");

    // 16x8 part 1: A matches ref_current -> directional predictor is A
    MvPredInput in1{};
    in1.mv_a = {16, 8};  in1.ref_a = 0; in1.ref_current = 0;
    in1.mv_b = {0, 0};   in1.ref_b = 1;
    in1.mvd = {-1, 2};
    MotionVector mv1 = ReconstructMvPart(in1, MC_PART_16x8, 1);
    check(mv1.mvx == 15 && mv1.mvy == 10, "16x8 part 1: A matches ref -> pred=A, mv=A+mvd");

    // 8x16 part 0: A matches ref_current -> directional predictor is A
    MotionVector mv8_0 = ReconstructMvPart(in1, MC_PART_8x16, 0);
    check(mv8_0.mvx == 15 && mv8_0.mvy == 10, "8x16 part 0: A matches ref -> pred=A, mv=A+mvd");

    // 8x16 part 1: C matches ref_current -> directional predictor is C
    MvPredInput in8_1{};
    in8_1.mv_c = {-8, 12}; in8_1.ref_c = 0; in8_1.ref_current = 0;
    in8_1.mvd = {0, 0};
    MotionVector mv8_1 = ReconstructMvPart(in8_1, MC_PART_8x16, 1);
    check(mv8_1.mvx == -8 && mv8_1.mvy == 12, "8x16 part 1: C matches ref -> pred=C, mv=C+mvd");
}

void test_mb_top_level_part_smoke() {
    McMbMeta mb{};
    mb.frame_num = 7; mb.mb_addr = 102;
    MvPredInput in0{}, in1{};
    in0.mv_b = {12, 12}; in0.ref_b = 0; in0.ref_current = 0; in0.mvd = {0, 0};
    in1.mv_a = {24, 24}; in1.ref_a = 0; in1.ref_current = 0; in1.mvd = {0, 0};

    RefTileLuma tl = flat_luma(100);
    RefTileChroma tu = flat_chroma(110), tv = flat_chroma(120);
    uint8_t raw_luma[MC_LUMA_TILE][MC_LUMA_TILE];
    uint8_t raw_cu[MC_CHROMA_TILE][MC_CHROMA_TILE];
    uint8_t raw_cv[MC_CHROMA_TILE][MC_CHROMA_TILE];
    to_raw_luma(tl, raw_luma);
    to_raw_chroma(tu, raw_cu);
    to_raw_chroma(tv, raw_cv);

    uint8_t pred_y[16][16], pred_u[8][8], pred_v[8][8];
    uint32_t frame_num_out;
    uint16_t mb_addr_out;
    bool is_intra_out;
    MotionVector got0, got1;

    motion_comp_mb16x16_top(mb, in0, in1, MC_PART_16x8, false, true, true, raw_luma, raw_cu, raw_cv,
                             pred_y, pred_u, pred_v,
                             frame_num_out, mb_addr_out, is_intra_out, got0, got1);

    check(got0.mvx == 12 && got0.mvy == 12 && got1.mvx == 24 && got1.mvy == 24 && mb_addr_out == 102,
          "MC top-level 16x8 smoke: derives separate MVs for part 0 and part 1");
}

int main() {
    test_mv_predictor_first_mb();
    test_mv_predictor_left_only();
    test_mv_predictor_median();
    test_mv_predictor_top_right_substitution();
    test_mv_predictor_two_matches_median();
    test_mv_predictor_single_match_overrides_median();
    test_mv_predictor_single_match_on_b_with_mvd();
    test_mv_predictor_zero_matches_real_neighbors();
    test_pskip();
    test_part_reconstruct_rules();
    test_luma_fullpel_exact_copy();
    test_luma_quarter_pel_f_i_k_q();
    test_luma_flat_field_invariant();
    test_chroma_flat_field_invariant();
    test_chroma_bilinear_midpoint();
    test_mb_top_level_smoke();
    test_mb_top_level_pskip_smoke();
    test_mb_top_level_part_smoke();
    printf("\n%d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}