#include "../src/iqit_ip_top.h"
#include <iostream>
#include <iomanip>
#include <cstdint>
#include <cassert>
#include <cstring>

void iqit_top(hls::stream<CavlcAxiStreamBeat> &in_stream,
              uint32_t frame_num,
              int8_t chroma_qp_index_offset,
              MacroblockResidual &out_res);

struct ExpectedMB {
    int mb;
    int qp;
    int delta;
    int l0;
    int l1;
    int16_t exp_res01;
    int16_t exp_res23;
    const char* desc;
};

static ExpectedMB EXPECTED_TABLE[] = {
    { 0, 31,  +5,   +1,   -2,   -1,    +4, "Positive delta (+5)" },
    { 1, 24,  -7,   -2,   +3,   +1,    -3, "Negative delta (-7)" },
    { 2, 49, +25,   +8,   -8,    0,  +176, "Near legal positive extreme (+25)" },
    { 3,  1,  +4,   +3,   -2,    0,     0, "Wraparound past 51 boundary (49 + 4 -> 1)" },
    { 4, 50,  -3,  -12,  +15,  +39,  -351, "Wraparound below 0 boundary (1 - 3 -> 50)" },
    { 5, 24, -26,   +5,   -4,   +1,    +6, "Legal negative extreme (-26)" },
    { 6,  0, -24,   -1,   +2,    0,     0, "Drive to lower boundary 0 (24 - 24 -> 0)" },
    { 7, 51,  -1, +250, -180, +980, +6020, "Direct wraparound 0 -> 51 (STRESS LEVEL)" },
    { 8,  0,  +1,   +4,   -3,    0,     0, "Direct wraparound 51 -> 0" }
};

static MacroblockResidual g_res __attribute__((aligned(512)));

int main() {
    std::cout << "==========================================================================" << std::endl;
    std::cout << "VITIS HLS COSIM_DESIGN (XSIM RTL SIMULATION): IQIT_TOP TESTBENCH" << std::endl;
    std::cout << "==========================================================================" << std::endl;

    int passed_mbs = 0;

    // Test 1: P_Skip MB (single beat, TUSER[20]=1, zero coeffs)
    {
        hls::stream<CavlcAxiStreamBeat> in_stream;
        CavlcAxiStreamBeat beat;
        for (int k = 0; k < 16; k++) beat.coeffs[k] = 0;
        beat.tuser = make_cavlc_tuser(0, 0, 0, false, true, 26, false, true);
        beat.tlast = true;
        in_stream.write(beat);

        memset(&g_res, 0, sizeof(g_res));
        iqit_top(in_stream, 0, 0, g_res);

        std::cout << "DEBUG: g_res.frame_num=" << g_res.frame_num 
                  << " mb_addr=" << g_res.mb_addr 
                  << " y[0][0]=" << g_res.residual_y[0][0] 
                  << " y[0][8]=" << g_res.residual_y[0][8] << std::endl;

        bool all_zero = true;
        for (int y = 0; y < 16; y++)
            for (int x = 0; x < 16; x++)
                if (g_res.residual_y[y][x] != 0) all_zero = false;

        std::cout << "Test P_Skip: " << (all_zero ? "PASS (residual all zero)" : "FAIL") << std::endl;
        if (!all_zero) return 1;
    }

    // Test 2: Varying QP dequantization test (9 macroblocks from EXPECTED_TABLE)
    for (int mb = 0; mb < 9; mb++) {
        const auto &exp = EXPECTED_TABLE[mb];

        hls::stream<CavlcAxiStreamBeat> in_stream;
        CavlcAxiStreamBeat beat;
        for (int k = 0; k < 16; k++) beat.coeffs[k] = 0;

        // Block 0 is luma DC (intra 16x16 DC or luma 4x4)
        // Set L0 and L1 coefficients
        beat.coeffs[0] = exp.l0;
        beat.coeffs[1] = exp.l1;
        beat.tuser = make_cavlc_tuser(0, mb, 0, true, false, exp.qp, true, true);
        beat.tlast = true;
        in_stream.write(beat);

        memset(&g_res, 0, sizeof(g_res));
        iqit_top(in_stream, 0, 0, g_res);

        int16_t obs_col01 = g_res.residual_y[0][0];
        int16_t obs_col23 = g_res.residual_y[0][8];

        int sample_errors = 0;
        for (int y = 0; y < 16; y++) {
            for (int x = 0; x < 16; x++) {
                int16_t expected_val = (x < 8) ? exp.exp_res01 : exp.exp_res23;
                if (g_res.residual_y[y][x] != expected_val) {
                    sample_errors++;
                }
            }
        }

        bool match = (sample_errors == 0) && (obs_col01 == exp.exp_res01) && (obs_col23 == exp.exp_res23);

        std::cout << "MB " << mb << " (QP=" << exp.qp << ", delta=" << exp.delta << ") "
                  << exp.desc << ": "
                  << "Observed=(" << obs_col01 << ", " << obs_col23 << ") "
                  << "Expected=(" << exp.exp_res01 << ", " << exp.exp_res23 << ") -> "
                  << (match ? "PASS" : "FAIL") << std::endl;

        if (match) passed_mbs++;
    }

    std::cout << "==========================================================================" << std::endl;
    std::cout << "IQIT_TOP RTL CO-SIMULATION RESULT: " << passed_mbs << " / 9 PASSED" << std::endl;
    std::cout << "==========================================================================" << std::endl;

    return (passed_mbs == 9) ? 0 : 2;
}
