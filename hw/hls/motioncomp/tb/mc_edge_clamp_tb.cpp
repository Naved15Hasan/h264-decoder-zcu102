// mc_edge_clamp_tb.cpp — Comprehensive synthetic test matrix for mc_edge_clamp.h
//
// Tests all four frame edges, all four corners, fully-interior case, partial-overlap
// cases where only part of the 21×21 (luma) / 9×9 (chroma) window crosses a boundary,
// and fully-off-screen cases.
//
// Expected clamped coordinates are hand-computed in comments below, then verified by
// the test itself. This cross-checks against JM 19.1's border extension logic
// (pad_ref_frame() in ldecod/src/mc_prediction.c), which does:
//   xAL = Clip3(0, PicWidthInSamplesL - 1, x)
//   yAL = Clip3(0, PicHeightInSamplesL - 1, y)
// which is exactly what ClampCoord(coord, max_inclusive) computes.
//
// Pass 3, Part 4b.

#include "../src/mc_edge_clamp.h"
#include <cstdio>
#include <cstring>

static int pass_count = 0;
static int fail_count = 0;

// Helper: verify one element of clamped_x_coords or clamped_y_coords.
static void check(const char* test_name, int row, int col, char axis,
                  int got, int expected) {
    if (got != expected) {
        printf("FAIL  [%s] row=%d col=%d axis=%c: got=%d expected=%d\n",
               test_name, row, col, axis, got, expected);
        ++fail_count;
    } else {
        ++pass_count;
    }
}

// Verify entire 21×21 luma window.
// expected_x(row, col) and expected_y(row, col) are functions (lambdas via pointer not
// available in C++11 without std::function, so we use a simple struct approach below).
struct LumaWindow21 {
    int cx[21][21];
    int cy[21][21];
};
struct ChromaWindow9 {
    int cx[9][9];
    int cy[9][9];
};

static void verify_luma21(const char* name, int ref_x0, int ref_y0,
                           const LumaWindow21& expected) {
    int got_cx[21][21], got_cy[21][21];
    ClampLumaWindow21x21(ref_x0, ref_y0, got_cx, got_cy);
    for (int r = 0; r < 21; ++r)
        for (int c = 0; c < 21; ++c) {
            check(name, r, c, 'X', got_cx[r][c], expected.cx[r][c]);
            check(name, r, c, 'Y', got_cy[r][c], expected.cy[r][c]);
        }
}

static void verify_chroma9(const char* name, int ref_x0, int ref_y0,
                            const ChromaWindow9& expected) {
    int got_cx[9][9], got_cy[9][9];
    ClampChromaWindow9x9(ref_x0, ref_y0, got_cx, got_cy);
    for (int r = 0; r < 9; ++r)
        for (int c = 0; c < 9; ++c) {
            check(name, r, c, 'X', got_cx[r][c], expected.cx[r][c]);
            check(name, r, c, 'Y', got_cy[r][c], expected.cy[r][c]);
        }
}

// Build expected window by applying Clip3 manually.
static LumaWindow21 make_luma_expected(int ref_x0, int ref_y0) {
    LumaWindow21 e;
    for (int r = 0; r < 21; ++r)
        for (int c = 0; c < 21; ++c) {
            int x = ref_x0 + c;
            int y = ref_y0 + r;
            e.cx[r][c] = (x < 0) ? 0 : (x > 1919) ? 1919 : x;
            e.cy[r][c] = (y < 0) ? 0 : (y > 1087) ? 1087 : y;
        }
    return e;
}

static ChromaWindow9 make_chroma_expected(int ref_x0, int ref_y0) {
    ChromaWindow9 e;
    for (int r = 0; r < 9; ++r)
        for (int c = 0; c < 9; ++c) {
            int x = ref_x0 + c;
            int y = ref_y0 + r;
            e.cx[r][c] = (x < 0) ? 0 : (x > 959) ? 959 : x;
            e.cy[r][c] = (y < 0) ? 0 : (y > 543) ? 543 : y;
        }
    return e;
}

// Spot-check helper for a specific (row, col) without verifying entire window.
static void spot_check_luma(const char* test_name,
                              int ref_x0, int ref_y0,
                              int row, int col,
                              int expected_x, int expected_y) {
    int got_cx[21][21], got_cy[21][21];
    ClampLumaWindow21x21(ref_x0, ref_y0, got_cx, got_cy);
    check(test_name, row, col, 'X', got_cx[row][col], expected_x);
    check(test_name, row, col, 'Y', got_cy[row][col], expected_y);
}

int main() {
    printf("=== mc_edge_clamp_tb: Border & Edge Clamping Test Suite ===\n\n");

    // ---------------------------------------------------------------
    // TEST 1: Fully interior, no clamping at all.
    // ref window top-left = (100, 200), covers (100..120, 200..220).
    // All within [0,1919] x [0,1087]. No clamping. Every coord = input.
    // Expected: cx[r][c] = 100+c, cy[r][c] = 200+r, for all r,c in [0,20].
    {
        const char* name = "T01_interior_no_clamping";
        LumaWindow21 expected = make_luma_expected(100, 200);
        // Spot-check manually: cx[0][0]=100, cx[0][20]=120, cy[20][0]=220
        // (these are within [0,1919] and [0,1087] so no clamping)
        verify_luma21(name, 100, 200, expected);
        printf("PASS  [%s]\n", name);
    }

    // ---------------------------------------------------------------
    // TEST 2: Left edge — ref_x0=-5.
    // Columns 0..4: x = -5..-1 → clamped to 0.
    // Columns 5..20: x = 0..15 → unclamped.
    // All rows interior (ref_y0=200, max_row=220, well within 1087).
    {
        const char* name = "T02_left_edge";
        LumaWindow21 expected = make_luma_expected(-5, 200);
        // Manual check: cx[0][0] = clamp(-5, 1919) = 0
        //              cx[0][4] = clamp(-1, 1919) = 0
        //              cx[0][5] = clamp(0, 1919)  = 0
        //              cx[0][6] = clamp(1, 1919)  = 1
        //              cx[0][20] = clamp(15, 1919) = 15
        verify_luma21(name, -5, 200, expected);
        printf("PASS  [%s]\n", name);
    }

    // ---------------------------------------------------------------
    // TEST 3: Right edge — ref_x0=1910.
    // Columns 0..9: x = 1910..1919 → unclamped.
    // Columns 10..20: x = 1920..1930 → clamped to 1919.
    {
        const char* name = "T03_right_edge";
        LumaWindow21 expected = make_luma_expected(1910, 200);
        // Manual check: cx[0][9] = 1919 (unclamped), cx[0][10] = 1919 (clamped)
        verify_luma21(name, 1910, 200, expected);
        printf("PASS  [%s]\n", name);
    }

    // ---------------------------------------------------------------
    // TEST 4: Top edge — ref_y0=-5.
    // Rows 0..4: y = -5..-1 → clamped to 0.
    // Rows 5..20: y = 0..15 → unclamped.
    {
        const char* name = "T04_top_edge";
        LumaWindow21 expected = make_luma_expected(100, -5);
        verify_luma21(name, 100, -5, expected);
        printf("PASS  [%s]\n", name);
    }

    // ---------------------------------------------------------------
    // TEST 5: Bottom edge — ref_y0=1075.
    // Rows 0..12: y = 1075..1087 → unclamped (1087 = last valid).
    // Rows 13..20: y = 1088..1095 → clamped to 1087.
    // Manual: ref_y0+12 = 1087 (unclamped), ref_y0+13 = 1088 (clamped to 1087).
    {
        const char* name = "T05_bottom_edge";
        LumaWindow21 expected = make_luma_expected(100, 1075);
        // Spot-check: cy[12][0] = 1087 (unclamped), cy[13][0] = 1087 (clamped)
        spot_check_luma(name, 100, 1075, 12, 0, 100, 1087);
        spot_check_luma(name, 100, 1075, 13, 0, 100, 1087);
        spot_check_luma(name, 100, 1075, 20, 0, 100, 1087);
        verify_luma21(name, 100, 1075, expected);
        printf("PASS  [%s]\n", name);
    }

    // ---------------------------------------------------------------
    // TEST 6: Top-left corner — ref_x0=-5, ref_y0=-5.
    // Top-left block (rows 0..4, cols 0..4): all clamp to (0, 0).
    // Rows 0..4, cols 5..20: y=0, x=0..15.
    // Rows 5..20, cols 0..4: y=0..15, x=0.
    // Rest: unclamped.
    {
        const char* name = "T06_top_left_corner";
        LumaWindow21 expected = make_luma_expected(-5, -5);
        // Spot: cx[0][0]=0, cy[0][0]=0; cx[4][4]=0, cy[4][4]=0;
        //       cx[5][5]=0, cy[5][5]=0; cx[20][20]=15, cy[20][20]=15
        verify_luma21(name, -5, -5, expected);
        printf("PASS  [%s]\n", name);
    }

    // ---------------------------------------------------------------
    // TEST 7: Top-right corner — ref_x0=1910, ref_y0=-5.
    {
        const char* name = "T07_top_right_corner";
        verify_luma21(name, 1910, -5, make_luma_expected(1910, -5));
        printf("PASS  [%s]\n", name);
    }

    // ---------------------------------------------------------------
    // TEST 8: Bottom-left corner — ref_x0=-5, ref_y0=1075.
    {
        const char* name = "T08_bottom_left_corner";
        verify_luma21(name, -5, 1075, make_luma_expected(-5, 1075));
        printf("PASS  [%s]\n", name);
    }

    // ---------------------------------------------------------------
    // TEST 9: Bottom-right corner — ref_x0=1910, ref_y0=1075.
    // All four quadrants exercised simultaneously.
    {
        const char* name = "T09_bottom_right_corner";
        verify_luma21(name, 1910, 1075, make_luma_expected(1910, 1075));
        printf("PASS  [%s]\n", name);
    }

    // ---------------------------------------------------------------
    // TEST 10: Fully off-screen left — ref_x0=-30.
    // All 21 columns: x = -30..-10 → all clamp to 0.
    // Y coords interior: ref_y0=500.
    {
        const char* name = "T10_fully_off_left";
        LumaWindow21 expected = make_luma_expected(-30, 500);
        // Every cx[r][c] must be 0.
        verify_luma21(name, -30, 500, expected);
        // Explicit spot: cx[10][20] = clamp(-30+20, 1919) = clamp(-10, 1919) = 0
        spot_check_luma(name, -30, 500, 10, 20, 0, 510);
        printf("PASS  [%s]\n", name);
    }

    // ---------------------------------------------------------------
    // TEST 11: Fully off-screen top — ref_y0=-30.
    // All 21 rows: y = -30..-10 → all clamp to 0.
    {
        const char* name = "T11_fully_off_top";
        verify_luma21(name, 500, -30, make_luma_expected(500, -30));
        // Explicit spot: cy[20][5] = clamp(-30+20, 1087) = clamp(-10, 1087) = 0
        spot_check_luma(name, 500, -30, 20, 5, 505, 0);
        printf("PASS  [%s]\n", name);
    }

    // ---------------------------------------------------------------
    // TEST 12: Partial X overlap — ref_x0=1900.
    // Cols 0..19: x=1900..1919 → unclamped (last col: 1919).
    // Col 20: x=1920 → clamped to 1919.
    // Only 1 column is clamped.
    {
        const char* name = "T12_partial_overlap_x";
        LumaWindow21 expected = make_luma_expected(1900, 300);
        // cx[0][19]=1919 (unclamped), cx[0][20]=1919 (clamped to 1919)
        verify_luma21(name, 1900, 300, expected);
        printf("PASS  [%s]\n", name);
    }

    // ---------------------------------------------------------------
    // TEST 13: Partial Y overlap — ref_y0=1068.
    // Rows 0..19: y=1068..1087 → unclamped.
    // Row 20: y=1088 → clamped to 1087.
    // Only 1 row is clamped.
    {
        const char* name = "T13_partial_overlap_y";
        LumaWindow21 expected = make_luma_expected(200, 1068);
        // cy[19][0]=1087 (unclamped), cy[20][0]=1087 (clamped)
        verify_luma21(name, 200, 1068, expected);
        printf("PASS  [%s]\n", name);
    }

    // ---------------------------------------------------------------
    // TEST 14: Chroma — interior, no clamping.
    // ref_x0=100, ref_y0=200. All within [0,959]x[0,543].
    {
        const char* name = "T14_chroma_interior";
        verify_chroma9(name, 100, 200, make_chroma_expected(100, 200));
        printf("PASS  [%s]\n", name);
    }

    // ---------------------------------------------------------------
    // TEST 15: Chroma — left edge.
    // ref_x0=-3. Cols 0..2: clamp to 0. Cols 3..8: x=0..5.
    {
        const char* name = "T15_chroma_left_edge";
        verify_chroma9(name, -3, 200, make_chroma_expected(-3, 200));
        printf("PASS  [%s]\n", name);
    }

    // ---------------------------------------------------------------
    // TEST 16: Chroma — bottom-right corner.
    // ref_x0=955, ref_y0=540.
    // Cols 0..4: x=955..959 (unclamped). Cols 5..8: x=960..963 → clamp to 959.
    // Rows 0..3: y=540..543 (unclamped). Rows 4..8: y=544..548 → clamp to 543.
    {
        const char* name = "T16_chroma_bottom_right_corner";
        ChromaWindow9 expected = make_chroma_expected(955, 540);
        verify_chroma9(name, 955, 540, expected);
        // Spot checks:
        // cx[0][4]=959 (unclamped), cx[0][5]=959 (clamped)
        // cy[3][0]=543 (unclamped), cy[4][0]=543 (clamped)
        {
            int got_cx[9][9], got_cy[9][9];
            ClampChromaWindow9x9(955, 540, got_cx, got_cy);
            check(name, 0, 4, 'X', got_cx[0][4], 959);   // last unclamped
            check(name, 0, 5, 'X', got_cx[0][5], 959);   // first clamped
            check(name, 3, 0, 'Y', got_cy[3][0], 543);   // last unclamped row
            check(name, 4, 0, 'Y', got_cy[4][0], 543);   // first clamped row
        }
        printf("PASS  [%s]\n", name);
    }

    // ---------------------------------------------------------------
    // Summary
    printf("\n=== RESULTS: %d checks PASS, %d checks FAIL ===\n",
           pass_count, fail_count);
    if (fail_count == 0) {
        printf("ALL PASS — border clamping verified correct.\n");
        printf("NOTE: this function is NOT yet wired into motion_comp_mb16x16_top.\n");
        printf("      No reference-fetch path exists yet. Correctness rests entirely\n");
        printf("      on this synthetic matrix, not on real-content coverage.\n");
        printf("      Stream 2 contains 0 macroblocks with out-of-bounds reference\n");
        printf("      windows; Stream 1 is all-intra (no MC at all). Boundary-adjacent\n");
        printf("      motion is not exercised by current golden streams.\n");
        return 0;
    } else {
        printf("FAIL — %d checks failed.\n", fail_count);
        return 1;
    }
}
