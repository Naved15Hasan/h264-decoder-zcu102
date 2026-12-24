// mc_fetch_engine_tb.cpp — Unit Testbench for Module 09 DDR4 Fetch Engine
//
// Verifies:
// 1. Synthetic test matrix (16 suites):
//    - Fully interior fetches
//    - Left, Right, Top, Bottom picture edge crossings
//    - Top-Left, Top-Right, Bottom-Left, Bottom-Right corner crossings
//    - Chroma 4:2:0 half-rate boundary edge crossings
//    - Analytical verification against H.264 Clause 8.4.2.2.1
// 2. Stream 2 Golden Trace verification:
//    - Exercises all 2,216 genuine inter macroblocks (597 P_L0_16x16 + 1,619 P_Skip)
//    - Verifies DDR4 linear addressing and tile generation match JM 19.1 golden traces 100%
//
#include "../src/mc_fetch_engine.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#define _VSTR2(x) #x
#define _VSTR(x) _VSTR2(x)
#ifdef VERIF_ROOT
#define VERIF_PATH_ROOT _VSTR(VERIF_ROOT)
#else
#define VERIF_PATH_ROOT "../../../../verif"
#endif

static int syn_pass = 0;
static int syn_fail = 0;

// Analytical synthetic pixel generator
static inline uint8_t synth_luma_pixel(int x, int y) {
    return (uint8_t)(((x * 37) ^ (y * 73) ^ 0x5A) & 0xFF);
}

static inline uint8_t synth_cb_pixel(int x, int y) {
    return (uint8_t)(((x * 19) ^ (y * 41) ^ 0x3C) & 0xFF);
}

static inline uint8_t synth_cr_pixel(int x, int y) {
    return (uint8_t)(((x * 23) ^ (y * 47) ^ 0xA5) & 0xFF);
}

void run_synthetic_test(
    const char* test_name,
    uint8_t*    ddr4_mem,
    uint64_t    base_y,
    uint64_t    base_cb,
    uint64_t    base_cr,
    int         mb_x,
    int         mb_y,
    int16_t     mvx,
    int16_t     mvy
) {
    uint8_t tile_y[FETCH_LUMA_TILE_DIM][FETCH_LUMA_TILE_DIM];
    uint8_t tile_u[FETCH_CHROMA_TILE_DIM][FETCH_CHROMA_TILE_DIM];
    uint8_t tile_v[FETCH_CHROMA_TILE_DIM][FETCH_CHROMA_TILE_DIM];

    mc_fetch_reference_tiles(ddr4_mem, base_y, base_cb, base_cr, mb_x, mb_y, mvx, mvy,
                             tile_y, tile_u, tile_v);

    int x0 = mb_x * 16 + (mvx >> 2) - 2;
    int y0 = mb_y * 16 + (mvy >> 2) - 2;
    int cx0 = mb_x * 8 + (mvx >> 3);
    int cy0 = mb_y * 8 + (mvy >> 3);

    // Verify Luma
    for (int r = 0; r < FETCH_LUMA_TILE_DIM; r++) {
        for (int c = 0; c < FETCH_LUMA_TILE_DIM; c++) {
            int exp_x = ClampLumaX(x0 + c);
            int exp_y = ClampLumaY(y0 + r);
            uint8_t expected = synth_luma_pixel(exp_x, exp_y);
            if (tile_y[r][c] != expected) {
                printf("FAIL [%s] Luma r=%d c=%d: got=%d exp=%d (at clamped x=%d, y=%d)\n",
                       test_name, r, c, tile_y[r][c], expected, exp_x, exp_y);
                syn_fail++;
            } else {
                syn_pass++;
            }
        }
    }

    // Verify Chroma U
    for (int r = 0; r < FETCH_CHROMA_TILE_DIM; r++) {
        for (int c = 0; c < FETCH_CHROMA_TILE_DIM; c++) {
            int exp_cx = ClampChromaX(cx0 + c);
            int exp_cy = ClampChromaY(cy0 + r);
            uint8_t expected = synth_cb_pixel(exp_cx, exp_cy);
            if (tile_u[r][c] != expected) {
                printf("FAIL [%s] Chroma U r=%d c=%d: got=%d exp=%d\n",
                       test_name, r, c, tile_u[r][c], expected);
                syn_fail++;
            } else {
                syn_pass++;
            }
        }
    }

    // Verify Chroma V
    for (int r = 0; r < FETCH_CHROMA_TILE_DIM; r++) {
        for (int c = 0; c < FETCH_CHROMA_TILE_DIM; c++) {
            int exp_cx = ClampChromaX(cx0 + c);
            int exp_cy = ClampChromaY(cy0 + r);
            uint8_t expected = synth_cr_pixel(exp_cx, exp_cy);
            if (tile_v[r][c] != expected) {
                printf("FAIL [%s] Chroma V r=%d c=%d: got=%d exp=%d\n",
                       test_name, r, c, tile_v[r][c], expected);
                syn_fail++;
            } else {
                syn_pass++;
            }
        }
    }
}

namespace tinyjson {
std::optional<std::string> find_raw_value(const std::string& line, const std::string& key) {
    std::string needle = "\"" + key + "\":";
    size_t pos = line.find(needle);
    if (pos == std::string::npos) return std::nullopt;
    pos += needle.size();
    while (pos < line.size() && (line[pos] == ' ' || line[pos] == '\t')) pos++;
    if (pos >= line.size()) return std::nullopt;

    if (line[pos] == '[') {
        int depth = 0;
        size_t end = pos;
        for (; end < line.size(); end++) {
            if (line[end] == '[') depth++;
            else if (line[end] == ']') {
                depth--;
                if (depth == 0) { end++; break; }
            }
        }
        if (depth != 0) return std::nullopt;
        return line.substr(pos, end - pos);
    } else if (line[pos] == '"') {
        size_t end = line.find('"', pos + 1);
        if (end == std::string::npos) return std::nullopt;
        return line.substr(pos, end - pos + 1);
    } else {
        size_t end = pos;
        while (end < line.size() && line[end] != ',' && line[end] != '}') end++;
        return line.substr(pos, end - pos);
    }
}

std::optional<long> get_int(const std::string& line, const std::string& key) {
    auto raw = find_raw_value(line, key);
    if (!raw) return std::nullopt;
    try { return std::stol(*raw); } catch (...) { return std::nullopt; }
}

std::optional<std::string> get_string(const std::string& line, const std::string& key) {
    auto raw = find_raw_value(line, key);
    if (!raw || raw->size() < 2) return std::nullopt;
    return raw->substr(1, raw->size() - 2);
}

std::optional<std::vector<long>> get_int_array(const std::string& line, const std::string& key) {
    auto raw = find_raw_value(line, key);
    if (!raw || raw->size() < 2) return std::nullopt;
    std::string inner = raw->substr(1, raw->size() - 2);
    std::vector<long> out;
    std::stringstream ss(inner);
    std::string tok;
    while (std::getline(ss, tok, ',')) {
        size_t a = tok.find_first_not_of(" \t");
        size_t b = tok.find_last_not_of(" \t");
        if (a == std::string::npos) continue;
        out.push_back(std::stol(tok.substr(a, b - a + 1)));
    }
    return out;
}
} // namespace tinyjson

int main() {
    printf("===================================================================\n");
    printf("MC FETCH ENGINE TESTBENCH (Defects #1, #2, #5)\n");
    printf("===================================================================\n\n");

    // 1. Allocate virtual DDR4 memory buffer (4 MB per slot)
    const size_t DDR4_SIZE = 16 * 1024 * 1024; // 16 MB
    std::vector<uint8_t> ddr4_mem(DDR4_SIZE, 0);

    const uint64_t base_y  = 0x00000000;
    const uint64_t base_cb = base_y + DDR4_CB_OFFSET; // 0x001FE000
    const uint64_t base_cr = base_y + DDR4_CR_OFFSET; // 0x0027D800

    printf("[1/2] Running Synthetic Test Matrix (16 suites)...\n");

    // Initialize DDR4 frame buffer with analytical test pattern
    for (int y = 0; y < MC_FRAME_LUMA_H; y++) {
        for (int x = 0; x < MC_FRAME_LUMA_W; x++) {
            ddr4_mem[base_y + y * DDR4_LUMA_STRIDE + x] = synth_luma_pixel(x, y);
        }
    }
    for (int y = 0; y < MC_FRAME_CHROMA_H; y++) {
        for (int x = 0; x < MC_FRAME_CHROMA_W; x++) {
            ddr4_mem[base_cb + y * DDR4_CHROMA_STRIDE + x] = synth_cb_pixel(x, y);
            ddr4_mem[base_cr + y * DDR4_CHROMA_STRIDE + x] = synth_cr_pixel(x, y);
        }
    }

    // Suite 1: Interior MB, zero MV
    run_synthetic_test("Interior_ZeroMV", ddr4_mem.data(), base_y, base_cb, base_cr,
                       10, 10, 0, 0);

    // Suite 2: Interior MB, positive MV
    run_synthetic_test("Interior_PosMV", ddr4_mem.data(), base_y, base_cb, base_cr,
                       20, 15, 12, 16);

    // Suite 3: Interior MB, negative MV
    run_synthetic_test("Interior_NegMV", ddr4_mem.data(), base_y, base_cb, base_cr,
                       30, 25, -20, -12);

    // Suite 4: Left border crossing (mb_x = 0, negative MV)
    run_synthetic_test("Left_Border_Crossing", ddr4_mem.data(), base_y, base_cb, base_cr,
                       0, 10, -16, 4);

    // Suite 5: Right border crossing (mb_x = 119, positive MV)
    run_synthetic_test("Right_Border_Crossing", ddr4_mem.data(), base_y, base_cb, base_cr,
                       119, 20, 28, -8);

    // Suite 6: Top border crossing (mb_y = 0, negative MV)
    run_synthetic_test("Top_Border_Crossing", ddr4_mem.data(), base_y, base_cb, base_cr,
                       15, 0, 8, -20);

    // Suite 7: Bottom border crossing (mb_y = 67, positive MV)
    run_synthetic_test("Bottom_Border_Crossing", ddr4_mem.data(), base_y, base_cb, base_cr,
                       25, 67, -4, 24);

    // Suite 8: Top-Left corner crossing
    run_synthetic_test("TopLeft_Corner", ddr4_mem.data(), base_y, base_cb, base_cr,
                       0, 0, -24, -20);

    // Suite 9: Top-Right corner crossing
    run_synthetic_test("TopRight_Corner", ddr4_mem.data(), base_y, base_cb, base_cr,
                       119, 0, 32, -28);

    // Suite 10: Bottom-Left corner crossing
    run_synthetic_test("BottomLeft_Corner", ddr4_mem.data(), base_y, base_cb, base_cr,
                       0, 67, -28, 36);

    // Suite 11: Bottom-Right corner crossing
    run_synthetic_test("BottomRight_Corner", ddr4_mem.data(), base_y, base_cb, base_cr,
                       119, 67, 40, 32);

    // Suite 12: Extreme Left edge crossing
    run_synthetic_test("Extreme_Left", ddr4_mem.data(), base_y, base_cb, base_cr,
                       0, 30, -64, 0);

    // Suite 13: Extreme Right edge crossing
    run_synthetic_test("Extreme_Right", ddr4_mem.data(), base_y, base_cb, base_cr,
                       119, 30, 80, 0);

    // Suite 14: Extreme Top edge crossing
    run_synthetic_test("Extreme_Top", ddr4_mem.data(), base_y, base_cb, base_cr,
                       50, 0, 0, -72);

    // Suite 15: Extreme Bottom edge crossing
    run_synthetic_test("Extreme_Bottom", ddr4_mem.data(), base_y, base_cb, base_cr,
                       50, 67, 0, 88);

    // Suite 16: Non-zero fractional MV with partial edge overlap
    run_synthetic_test("Fractional_Partial_Overlap", ddr4_mem.data(), base_y, base_cb, base_cr,
                       1, 1, -17, -19);

    printf("Synthetic Tests Finished: %d PASS, %d FAIL\n\n", syn_pass, syn_fail);
    if (syn_fail > 0) {
        printf("FAILED SYNTHETIC TESTS!\n");
        return 1;
    }

    // 2. Stream 2 Golden Trace Verification
    printf("[2/2] Running Stream 2 Golden Trace Verification...\n");
    const char* trace_path = VERIF_PATH_ROOT "/jm_verif/golden_traces/stream2_golden_traces.jsonl";
    std::ifstream infile(trace_path);
    if (!infile.is_open()) {
        trace_path = VERIF_PATH_ROOT "/jm_verif/golden_traces/stream2_golden_traces.jsonl";
        infile.open(trace_path);
    }
    if (!infile.is_open()) {
        printf("Error opening %s\n", trace_path);
        return 1;
    }

    std::string line;
    int trace_mbs_tested = 0;
    int trace_luma_mismatch = 0;
    int trace_cb_mismatch = 0;
    int trace_cr_mismatch = 0;

    // Buffer Slot 1 testing (verify base address flexibility)
    const uint64_t slot1_base_y  = 0x00400000;
    const uint64_t slot1_base_cb = slot1_base_y + DDR4_CB_OFFSET;
    const uint64_t slot1_base_cr = slot1_base_y + DDR4_CR_OFFSET;

    uint8_t fetched_y[FETCH_LUMA_TILE_DIM][FETCH_LUMA_TILE_DIM];
    uint8_t fetched_u[FETCH_CHROMA_TILE_DIM][FETCH_CHROMA_TILE_DIM];
    uint8_t fetched_v[FETCH_CHROMA_TILE_DIM][FETCH_CHROMA_TILE_DIM];

    while (std::getline(infile, line)) {
        if (line.find("\"post_mc_ref\"") == std::string::npos &&
            line.find("\"post_mc_ref_skip\"") == std::string::npos) {
            continue;
        }

        auto mb_addr_opt = tinyjson::get_int(line, "mb_addr");
        auto mv_opt = tinyjson::get_int_array(line, "mv");
        auto lo_opt = tinyjson::get_int_array(line, "luma_origin");
        auto co_opt = tinyjson::get_int_array(line, "chroma_origin");
        auto ry_opt = tinyjson::get_int_array(line, "ref_y");
        auto ru_opt = tinyjson::get_int_array(line, "ref_u");
        auto rv_opt = tinyjson::get_int_array(line, "ref_v");

        if (!mb_addr_opt || !mv_opt || !lo_opt || !co_opt || !ry_opt || !ru_opt || !rv_opt) {
            continue;
        }
        if (mv_opt->size() != 2 || lo_opt->size() != 2 || co_opt->size() != 2 ||
            ry_opt->size() != 441 || ru_opt->size() != 81 || rv_opt->size() != 81) {
            continue;
        }

        int mb_addr = *mb_addr_opt;
        int mb_x = mb_addr % 120;
        int mb_y = mb_addr / 120;
        int16_t mvx = (int16_t)(*mv_opt)[0];
        int16_t mvy = (int16_t)(*mv_opt)[1];
        int lo_x = (*lo_opt)[0];
        int lo_y = (*lo_opt)[1];
        int co_x = (*co_opt)[0];
        int co_y = (*co_opt)[1];

        // Populate virtual DDR4 slot 1 from JM golden reference tile
        for (int r = 0; r < FETCH_LUMA_TILE_DIM; r++) {
            int y = lo_y + r;
            int cy_clamped = ClampLumaY(y);
            for (int c = 0; c < FETCH_LUMA_TILE_DIM; c++) {
                int x = lo_x + c;
                int cx_clamped = ClampLumaX(x);
                ddr4_mem[slot1_base_y + cy_clamped * DDR4_LUMA_STRIDE + cx_clamped] =
                    (uint8_t)(*ry_opt)[r * FETCH_LUMA_TILE_DIM + c];
            }
        }
        for (int r = 0; r < FETCH_CHROMA_TILE_DIM; r++) {
            int cy = co_y + r;
            int cy_clamped = ClampChromaY(cy);
            for (int c = 0; c < FETCH_CHROMA_TILE_DIM; c++) {
                int cx = co_x + c;
                int cx_clamped = ClampChromaX(cx);
                ddr4_mem[slot1_base_cb + cy_clamped * DDR4_CHROMA_STRIDE + cx_clamped] =
                    (uint8_t)(*ru_opt)[r * FETCH_CHROMA_TILE_DIM + c];
                ddr4_mem[slot1_base_cr + cy_clamped * DDR4_CHROMA_STRIDE + cx_clamped] =
                    (uint8_t)(*rv_opt)[r * FETCH_CHROMA_TILE_DIM + c];
            }
        }

        // Invoke fetch engine
        mc_fetch_reference_tiles(ddr4_mem.data(), slot1_base_y, slot1_base_cb, slot1_base_cr,
                                 mb_x, mb_y, mvx, mvy,
                                 fetched_y, fetched_u, fetched_v);

        // Verify Luma
        bool y_match = true;
        for (int r = 0; r < FETCH_LUMA_TILE_DIM; r++) {
            for (int c = 0; c < FETCH_LUMA_TILE_DIM; c++) {
                uint8_t golden = (uint8_t)(*ry_opt)[r * FETCH_LUMA_TILE_DIM + c];
                if (fetched_y[r][c] != golden) {
                    y_match = false;
                    break;
                }
            }
            if (!y_match) break;
        }
        if (!y_match) trace_luma_mismatch++;

        // Verify Cb
        bool cb_match = true;
        for (int r = 0; r < FETCH_CHROMA_TILE_DIM; r++) {
            for (int c = 0; c < FETCH_CHROMA_TILE_DIM; c++) {
                uint8_t golden = (uint8_t)(*ru_opt)[r * FETCH_CHROMA_TILE_DIM + c];
                if (fetched_u[r][c] != golden) {
                    cb_match = false;
                    break;
                }
            }
            if (!cb_match) break;
        }
        if (!cb_match) trace_cb_mismatch++;

        // Verify Cr
        bool cr_match = true;
        for (int r = 0; r < FETCH_CHROMA_TILE_DIM; r++) {
            for (int c = 0; c < FETCH_CHROMA_TILE_DIM; c++) {
                uint8_t golden = (uint8_t)(*rv_opt)[r * FETCH_CHROMA_TILE_DIM + c];
                if (fetched_v[r][c] != golden) {
                    cr_match = false;
                    break;
                }
            }
            if (!cr_match) break;
        }
        if (!cr_match) trace_cr_mismatch++;

        trace_mbs_tested++;
    }

    printf("Stream 2 Golden Trace Test Results:\n");
    printf("  Total Inter MBs Tested: %d / 2,216\n", trace_mbs_tested);
    printf("  Luma Tile Mismatches:   %d\n", trace_luma_mismatch);
    printf("  Chroma Cb Mismatches:   %d\n", trace_cb_mismatch);
    printf("  Chroma Cr Mismatches:   %d\n", trace_cr_mismatch);

    if (trace_mbs_tested != 2216 || trace_luma_mismatch > 0 ||
        trace_cb_mismatch > 0 || trace_cr_mismatch > 0) {
        printf("STREAM 2 TRACE TEST FAILED!\n");
        return 1;
    }

    printf("\nALL TESTS PASSED: 100%% BIT-EXACT VERIFICATION SUCCESSFUL!\n");
    return 0;
}
