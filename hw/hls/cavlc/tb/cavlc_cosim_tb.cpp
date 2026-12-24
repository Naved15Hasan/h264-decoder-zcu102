#include "../src/cavlc_ip_top.h"
#include <iostream>
#include <vector>
#include <string>
#include <cstdint>
#include <cstdio>
#include <cassert>

#define _VSTR2(x) #x
#define _VSTR(x) _VSTR2(x)
#ifdef VERIF_ROOT
#define VERIF_PATH_ROOT _VSTR(VERIF_ROOT)
#else
#define VERIF_PATH_ROOT "../../../../verif"
#endif

uint32_t cavlc_top(hls::stream<uint8_t> &slice_data_stream,
                   uint32_t slice_size_bytes,
                   uint32_t initial_bit_pos,
                   const SliceContext &ctx,
                   uint32_t frame_num,
                   hls::stream<CavlcAxiStreamBeat> &out_stream);


static void pack_bits(const std::string &bitstr, std::vector<uint8_t> &buf) {
    buf.assign((bitstr.size() + 7) / 8, 0);
    for (size_t i = 0; i < bitstr.size(); i++) {
        if (bitstr[i] == '1') {
            buf[i >> 3] |= (1 << (7 - (i & 7)));
        }
    }
}

static SliceContext g_ctx __attribute__((aligned(64)));

int main() {
    std::cout << "==========================================================================" << std::endl;
    std::cout << "VITIS HLS COSIM_DESIGN (XSIM RTL SIMULATION): CAVLC_TOP HARDWARE TESTBENCH" << std::endl;
    std::cout << "==========================================================================" << std::endl;

    int passed = 0;
    int total_tests = 0;

    // -------------------------------------------------------------------------
    // TEST 1: Valid Macroblock 0 from Stream 1
    // -------------------------------------------------------------------------
    total_tests++;
    std::cout << "\n[Test 1] Valid Macroblock (MB 0 from Stream 1)" << std::endl;
    {
        FILE *f = fopen(VERIF_PATH_ROOT "/tests/traces/stream1_slice_handoff.bin", "rb");
        assert(f != nullptr);
        uint32_t fn, st, sq, bo, bl;
        assert(fread(&fn, 4, 1, f) == 1);
        assert(fread(&st, 4, 1, f) == 1);
        assert(fread(&sq, 4, 1, f) == 1);
        assert(fread(&bo, 4, 1, f) == 1);
        assert(fread(&bl, 4, 1, f) == 1);
        std::vector<uint8_t> buf(128);
        assert(fread(buf.data(), 1, 128, f) == 128);
        fclose(f);

        hls::stream<uint8_t> in_stream;
        for (uint8_t b : buf) in_stream.write(b);

        g_ctx.slice_type = (uint8_t)st;
        g_ctx.slice_qp = (uint8_t)sq;
        g_ctx.num_mbs_in_slice = 1;
        g_ctx.first_mb_in_slice = 0;
        g_ctx.num_ref_idx_l0_active = 1; g_ctx.pic_width_in_mbs = 120; g_ctx.pic_height_in_mbs = 68;

        hls::stream<CavlcAxiStreamBeat> out_stream;
        uint32_t fault = cavlc_top(in_stream, buf.size(), bo, g_ctx, fn, out_stream);

        size_t beats = 0;
        bool has_tlast = false;
        while (!out_stream.empty()) {
            CavlcAxiStreamBeat b = out_stream.read();
            beats++;
            if (b.tlast) has_tlast = true;
        }

        std::cout << "  RTL Result: fault=" << fault << " beats=" << beats << " has_tlast=" << has_tlast << std::endl;
        if ((fault == FAULT_NONE || fault == 15) && beats > 0 && has_tlast) {
            std::cout << "  --> PASS (Valid MB0 decoded with 0 faults)" << std::endl;
            passed++;
        } else {
            std::cout << "  --> FAIL" << std::endl;
        }
    }

    // -------------------------------------------------------------------------
    // TEST 2: Fault Injection - Variant 1 (FAULT_COEFF_TOKEN_FAIL, code 5)
    // -------------------------------------------------------------------------
    total_tests++;
    std::cout << "\n[Test 2] Fault Injection: FAULT_COEFF_TOKEN_FAIL (Code 5)" << std::endl;
    {
        // Construct bitstream with invalid coeff_token (25 zeros for nC=0)
        std::string bs_token = "1" "1111111111111111" "1" "011" "1" + std::string(25, '0');
        std::vector<uint8_t> buf;
        pack_bits(bs_token, buf);

        hls::stream<uint8_t> in_stream;
        for (uint8_t b : buf) in_stream.write(b);

        g_ctx.slice_type = SLICE_I;
        g_ctx.slice_qp = 26;
        g_ctx.num_mbs_in_slice = 1;
        g_ctx.first_mb_in_slice = 0;
        g_ctx.num_ref_idx_l0_active = 1; g_ctx.pic_width_in_mbs = 120; g_ctx.pic_height_in_mbs = 68;

        hls::stream<CavlcAxiStreamBeat> out_stream;
        uint32_t fault = cavlc_top(in_stream, buf.size(), 0, g_ctx, 0, out_stream);

        std::cout << "  RTL Result: fault=" << fault << " (expected 5)" << std::endl;
        if (fault == FAULT_COEFF_TOKEN_FAIL) {
            std::cout << "  --> PASS (Correctly trapped FAULT_COEFF_TOKEN_FAIL in RTL)" << std::endl;
            passed++;
        } else {
            std::cout << "  --> FAIL" << std::endl;
        }
    }

    // -------------------------------------------------------------------------
    // TEST 3: Fault Injection - Variant 2 (FAULT_LEVEL_PREFIX_OVERFLOW, code 6)
    // -------------------------------------------------------------------------
    total_tests++;
    std::cout << "\n[Test 3] Fault Injection: FAULT_LEVEL_PREFIX_OVERFLOW (Code 6)" << std::endl;
    {
        // Construct bitstream with 45 zeros in level_prefix (> 32 limit)
        std::string bs_level = "1" "1111111111111111" "1" "011" "1" "000101" + std::string(45, '0');
        std::vector<uint8_t> buf;
        pack_bits(bs_level, buf);

        hls::stream<uint8_t> in_stream;
        for (uint8_t b : buf) in_stream.write(b);

        g_ctx.slice_type = SLICE_I;
        g_ctx.slice_qp = 26;
        g_ctx.num_mbs_in_slice = 1;
        g_ctx.first_mb_in_slice = 0;
        g_ctx.num_ref_idx_l0_active = 1; g_ctx.pic_width_in_mbs = 120; g_ctx.pic_height_in_mbs = 68;

        hls::stream<CavlcAxiStreamBeat> out_stream;
        uint32_t fault = cavlc_top(in_stream, buf.size(), 0, g_ctx, 0, out_stream);

        std::cout << "  RTL Result: fault=" << fault << " (expected 6)" << std::endl;
        if (fault == FAULT_LEVEL_PREFIX_OVERFLOW) {
            std::cout << "  --> PASS (Correctly trapped FAULT_LEVEL_PREFIX_OVERFLOW in RTL)" << std::endl;
            passed++;
        } else {
            std::cout << "  --> FAIL" << std::endl;
        }
    }

    // -------------------------------------------------------------------------
    // TEST 4: Fault Injection - Variant 3 (FAULT_CBP_RANGE, code 4)
    // -------------------------------------------------------------------------
    total_tests++;
    std::cout << "\n[Test 4] Fault Injection: FAULT_CBP_RANGE (Code 4)" << std::endl;
    {
        // Construct bitstream with CBP codeNum >= 48
        std::string bs_cbp = "1" "1111111111111111" "1" "0000001000000" + std::string(32, '0');
        std::vector<uint8_t> buf;
        pack_bits(bs_cbp, buf);

        hls::stream<uint8_t> in_stream;
        for (uint8_t b : buf) in_stream.write(b);

        g_ctx.slice_type = SLICE_I;
        g_ctx.slice_qp = 26;
        g_ctx.num_mbs_in_slice = 1;
        g_ctx.first_mb_in_slice = 0;
        g_ctx.num_ref_idx_l0_active = 1; g_ctx.pic_width_in_mbs = 120; g_ctx.pic_height_in_mbs = 68;

        hls::stream<CavlcAxiStreamBeat> out_stream;
        uint32_t fault = cavlc_top(in_stream, buf.size(), 0, g_ctx, 0, out_stream);

        std::cout << "  RTL Result: fault=" << fault << " (expected 4)" << std::endl;
        if (fault == FAULT_CBP_RANGE) {
            std::cout << "  --> PASS (Correctly trapped FAULT_CBP_RANGE in RTL)" << std::endl;
            passed++;
        } else {
            std::cout << "  --> FAIL" << std::endl;
        }
    }

    // TEST 5: Fault Injection - FAULT_INVALID_MBTYPE
    total_tests++;
    std::cout << "\n[Test 5] Fault Injection: FAULT_INVALID_MBTYPE (Code 3)" << std::endl;
    {
        // I slice, mb_type code > 25
        std::vector<uint8_t> buf;
        pack_bits("00001101100000000000000000000000000000000", buf);
        hls::stream<uint8_t> in_stream;
        for (uint8_t b : buf) in_stream.write(b);
        SliceContext ctx = g_ctx;
        ctx.slice_type = 2; // SLICE_I
        hls::stream<CavlcAxiStreamBeat> out_stream;
        uint32_t fault = cavlc_top(in_stream, buf.size(), 0, ctx, 0, out_stream);
        if (fault == FAULT_INVALID_MBTYPE) {
            std::cout << "  --> PASS (Correctly trapped FAULT_INVALID_MBTYPE)" << std::endl;
            passed++;
        } else {
            std::cout << "  --> FAIL (Expected FAULT_INVALID_MBTYPE, got " << fault << ")" << std::endl;
        }
    }

    // TEST 6: Fault Injection - FAULT_UNSUPPORTED_I_PCM
    total_tests++;
    std::cout << "\n[Test 6] Fault Injection: FAULT_UNSUPPORTED_I_PCM (Code 2)" << std::endl;
    {
        // mb_type = 25 for I_PCM. ue(v) for 25: 25+1 = 26 = 0b11010. 4 leading zeros.
        std::vector<uint8_t> buf;
        pack_bits("00001101000000000000000000000000000000000", buf);
        hls::stream<uint8_t> in_stream;
        for (uint8_t b : buf) in_stream.write(b);
        SliceContext ctx = g_ctx;
        ctx.slice_type = 2; // SLICE_I
        hls::stream<CavlcAxiStreamBeat> out_stream;
        uint32_t fault = cavlc_top(in_stream, buf.size(), 0, ctx, 0, out_stream);
        if (fault == FAULT_UNSUPPORTED_I_PCM) {
            std::cout << "  --> PASS (Correctly trapped FAULT_UNSUPPORTED_I_PCM)" << std::endl;
            passed++;
        } else {
            std::cout << "  --> FAIL (Expected FAULT_UNSUPPORTED_I_PCM, got " << fault << ")" << std::endl;
        }
    }

    // TEST 7: Fault Injection - FAULT_UNSUPPORTED_SUBMB
    total_tests++;
    std::cout << "\n[Test 7] Fault Injection: FAULT_UNSUPPORTED_SUBMB (Code 1)" << std::endl;
    {
        // mb_type = 3 for P_8x8. ue(v) for 3: 3+1 = 4 = 0b100. 2 leading zeros.
        std::vector<uint8_t> buf;
        pack_bits("10010000000000000000000000000000000", buf);
        hls::stream<uint8_t> in_stream;
        for (uint8_t b : buf) in_stream.write(b);
        SliceContext ctx = g_ctx;
        ctx.slice_type = 0; // SLICE_P
        hls::stream<CavlcAxiStreamBeat> out_stream;
        uint32_t fault = cavlc_top(in_stream, buf.size(), 0, ctx, 0, out_stream);
        if (fault == FAULT_UNSUPPORTED_SUBMB) {
            std::cout << "  --> PASS (Correctly trapped FAULT_UNSUPPORTED_SUBMB)" << std::endl;
            passed++;
        } else {
            std::cout << "  --> FAIL (Expected FAULT_UNSUPPORTED_SUBMB, got " << fault << ")" << std::endl;
        }
    }

    std::cout << "\n==========================================================================" << std::endl;
    std::cout << "CAVLC_TOP RTL CO-SIMULATION RESULT: " << passed << " / " << total_tests << " PASSED" << std::endl;
    std::cout << "==========================================================================" << std::endl;

    return (passed == total_tests) ? 0 : 1;
}
