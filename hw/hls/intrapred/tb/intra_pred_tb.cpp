// intra_pred_tb.cpp -- C-sim sanity tests for Module 08 prediction math.
// This is NOT a substitute for JM-19.1 bit-exact conformance testing (the
// bar the rest of this project holds itself to). It
// checks that the implemented equations reproduce known-correct behavior
// for simple, hand-verifiable inputs. Real sign-off needs golden vectors.
#include <cstdio>
#include <cstring>
#include <cassert>
#include "../src/intra_pred.h"

static int failures = 0;

static void check(bool cond, const char* msg) {
    if (!cond) { printf("FAIL: %s\n", msg); failures++; }
    else       { printf("pass: %s\n", msg); }
}

static Neighbor4x4Ctx mk4(uint8_t topv, uint8_t leftv, uint8_t tl, uint8_t tr,
                           bool ta = true, bool la = true, bool tla = true, bool tra = true) {
    Neighbor4x4Ctx c;
    for (int i = 0; i < 4; i++) { c.top[i] = topv; c.left[i] = leftv; c.top_right[i] = tr; }
    c.top_left = tl;
    c.top_avail = ta; c.left_avail = la; c.top_left_avail = tla; c.top_right_avail = tra;
    return c;
}

void test_4x4_flat_modes() {
    Neighbor4x4Ctx c = mk4(100, 100, 100, 100);
    uint8_t out[4][4];

    Predict4x4(c, I4_VERTICAL, out);
    bool ok = true;
    for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) if (out[y][x] != 100) ok = false;
    check(ok, "4x4 VERTICAL on flat=100 neighbors -> all 100");

    Predict4x4(c, I4_HORIZONTAL, out);
    ok = true;
    for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) if (out[y][x] != 100) ok = false;
    check(ok, "4x4 HORIZONTAL on flat=100 neighbors -> all 100");

    Predict4x4(c, I4_DC, out);
    ok = true;
    for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) if (out[y][x] != 100) ok = false;
    check(ok, "4x4 DC on flat=100 neighbors -> all 100");
}

void test_4x4_vertical_gradient() {
    Neighbor4x4Ctx c = mk4(0, 0, 0, 0);
    c.top[0] = 10; c.top[1] = 20; c.top[2] = 30; c.top[3] = 40;
    uint8_t out[4][4];
    Predict4x4(c, I4_VERTICAL, out);
    bool ok = true;
    for (int y = 0; y < 4; y++)
        if (out[y][0] != 10 || out[y][1] != 20 || out[y][2] != 30 || out[y][3] != 40) ok = false;
    check(ok, "4x4 VERTICAL copies top row into every row");
}

void test_4x4_dc_top_only() {
    Neighbor4x4Ctx c = mk4(40, 0, 0, 0, /*ta*/true, /*la*/false, /*tla*/false, /*tra*/true);
    uint8_t out[4][4];
    Predict4x4(c, I4_DC, out);
    check(out[0][0] == 40 && out[3][3] == 40, "4x4 DC with only top available averages top only");
}

void test_4x4_dc_none_available() {
    Neighbor4x4Ctx c = mk4(0, 0, 0, 0, false, false, false, false);
    uint8_t out[4][4];
    Predict4x4(c, I4_DC, out);
    check(out[0][0] == 128, "4x4 DC with no neighbors -> 128");
}

void test_4x4_diag_down_right_corner_pixel() {
    // x==y case: pred = (top[0] + 2*corner + left[0] + 2) >> 2
    Neighbor4x4Ctx c = mk4(0, 0, 0, 0);
    c.top[0] = 60; c.left[0] = 20; c.top_left = 40;
    uint8_t out[4][4];
    Predict4x4(c, I4_DIAGONAL_DOWN_RIGHT, out);
    int expect = (60 + 2 * 40 + 20 + 2) >> 2; // = 40
    check(out[0][0] == expect, "4x4 DIAG_DOWN_RIGHT diagonal pixel matches spec formula");
}

static Neighbor16Ctx mk16(uint8_t topv, uint8_t leftv, uint8_t tl, bool ta = true, bool la = true, bool tla = true) {
    Neighbor16Ctx c;
    for (int i = 0; i < 16; i++) { c.top[i] = topv; c.left[i] = leftv; }
    c.top_left = tl;
    c.top_avail = ta; c.left_avail = la; c.top_left_avail = tla;
    return c;
}

void test_16x16_flat_dc() {
    Neighbor16Ctx c = mk16(77, 77, 77);
    uint8_t out[16][16];
    Predict16x16(c, I16_DC, out);
    bool ok = true;
    for (int y = 0; y < 16; y++) for (int x = 0; x < 16; x++) if (out[y][x] != 77) ok = false;
    check(ok, "16x16 DC on flat=77 -> all 77");
}

void test_16x16_plane_flat_is_flat() {
    // A perfectly flat neighborhood should produce a flat plane (H=V=0).
    Neighbor16Ctx c = mk16(150, 150, 150);
    uint8_t out[16][16];
    Predict16x16(c, I16_PLANE, out);
    bool ok = true;
    for (int y = 0; y < 16; y++) for (int x = 0; x < 16; x++) if (out[y][x] != 150) ok = false;
    check(ok, "16x16 PLANE on perfectly flat neighbors reproduces flat value");
}

static NeighborChroma8Ctx mk8c(uint8_t topv, uint8_t leftv, uint8_t tl, bool ta = true, bool la = true) {
    NeighborChroma8Ctx c;
    for (int i = 0; i < 8; i++) { c.top[i] = topv; c.left[i] = leftv; }
    c.top_left = tl;
    c.top_avail = ta; c.left_avail = la; c.top_left_avail = ta && la;
    return c;
}

void test_chroma_dc_flat() {
    NeighborChroma8Ctx c = mk8c(90, 90, 90);
    uint8_t out[8][8];
    PredictChroma8x8(c, IC_DC, out);
    bool ok = true;
    for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) if (out[y][x] != 90) ok = false;
    check(ok, "chroma 8x8 DC on flat=90 -> all 90");
}

void test_chroma_dc_no_neighbors() {
    NeighborChroma8Ctx c = mk8c(0, 0, 0, false, false);
    uint8_t out[8][8];
    PredictChroma8x8(c, IC_DC, out);
    bool ok = true;
    for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) if (out[y][x] != 128) ok = false;
    check(ok, "chroma 8x8 DC with no neighbors -> all 128");
}

void test_streaming_top_i16() {
    // CHANGED: was 'MacroblockResidual mb{}; mb.frame_num = 1; mb.mb_addr = 42;'
    // intra_pred_mb_top's top-level signature now takes MbId, not the full
    // residual struct -- see the note in intra_pred.h on
    // why Module 08 never needed residual_y/u/v in the first place.
    MbId mb_id{};
    mb_id.frame_num = 1; mb_id.mb_addr = 42;
    IntraModeInfo mi{};
    mi.is_i16 = true;
    mi.i16_luma_mode = I16_DC;
    mi.chroma_mode = IC_DC;
        Neighbor16Ctx c16 = mk16(60, 60, 60);
    NeighborChroma8Ctx cu = mk8c(60, 60, 60);
    NeighborChroma8Ctx cv = mk8c(60, 60, 60);
    int16_t residual_y[16][16] = {};   // unused for I_16x16 path, but still a required port
    uint8_t recon_y_out[16][16] = {};  // untouched for I_16x16; not read in this check
    MbPrediction pred{};
    intra_pred_mb_top(mb_id, mi, c16, cu, cv, residual_y, IQIT_FAULT_NONE, pred, recon_y_out);
    check(pred.mb_addr == 42 && pred.pred_y[0][0] == 60 && pred.pred_u[0][0] == 60,
          "streaming top-level: I_16x16 path populates MbPrediction correctly");
}

void test_streaming_top_i4x4_handshake() {
    // CHANGED: was 'MacroblockResidual mb{}; mb.frame_num = 2; mb.mb_addr = 7;'
    MbId mb_id{};
    mb_id.frame_num = 2; mb_id.mb_addr = 7;
    IntraModeInfo mi{};
    mi.is_i16 = false;
    mi.chroma_mode = IC_DC;
    for (int i = 0; i < 16; i++) mi.i4_luma_mode[i] = I4_DC;
        Neighbor16Ctx c16 = mk16(50, 50, 50);
    NeighborChroma8Ctx cu = mk8c(50, 50, 50);
    NeighborChroma8Ctx cv = mk8c(50, 50, 50);

    // Zero residual so recon == pred exactly; lets this test check the
    // prediction math the same way the old handshake version did.
    int16_t residual_y[16][16] = {};
    uint8_t recon_y_out[16][16] = {};

    MbPrediction pred{};
    intra_pred_mb_top(mb_id, mi, c16, cu, cv, residual_y, IQIT_FAULT_NONE, pred, recon_y_out);

    bool ok = true;
    for (int y = 0; y < 16; y++) for (int x = 0; x < 16; x++) if (pred.pred_y[y][x] != 50) ok = false;
    check(ok, "I_4x4 path on flat=50 neighborhood predicts flat=50 throughout");

    bool recon_ok = true;
    for (int y = 0; y < 16; y++) for (int x = 0; x < 16; x++) if (recon_y_out[y][x] != 50) recon_ok = false;
    check(recon_ok, "I_4x4 path with zero residual reconstructs flat=50 throughout");
}

int main() {
    test_4x4_flat_modes();
    test_4x4_vertical_gradient();
    test_4x4_dc_top_only();
    test_4x4_dc_none_available();
    test_4x4_diag_down_right_corner_pixel();
    test_16x16_flat_dc();
    test_16x16_plane_flat_is_flat();
    test_chroma_dc_flat();
    test_chroma_dc_no_neighbors();
    test_streaming_top_i16();
    test_streaming_top_i4x4_handshake();

    printf("\n%d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}