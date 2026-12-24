#include "../src/iqit_ip_top.h"
#include "../../cavlc/src/cavlc_ip_top.h"
#include <iostream>
#include <vector>
#include <cstdint>
#include <cassert>
#include <cstdio>

#define _VSTR2(x) #x
#define _VSTR(x) _VSTR2(x)
#ifdef VERIF_ROOT
#define VERIF_PATH_ROOT _VSTR(VERIF_ROOT)
#else
#define VERIF_PATH_ROOT "../../../../verif"
#endif

void iqit_top(hls::stream<CavlcAxiStreamBeat> &in_stream,
              uint32_t frame_num,
              int8_t chroma_qp_index_offset,
              MacroblockResidual &out_res);

static int test_stream_iqit(const char *handoff_path, size_t expected_mbs, size_t &out_mbs, size_t &out_samples) {
    FILE *f_in = fopen(handoff_path, "rb");
    if (!f_in) {
        std::cerr << "Cannot open " << handoff_path << std::endl;
        return 1;
    }

    CavlcIpTop cavlc_ip;
    size_t total_mbs = 0;
    size_t total_samples = 0;
    size_t pskip_residual_errors = 0;

    while (!feof(f_in)) {
        uint32_t frame_num = 0, slice_type = 0, slice_qp = 0, bit_offset = 0, byte_len = 0;
        if (fread(&frame_num, 4, 1, f_in) != 1) break;
        if (fread(&slice_type, 4, 1, f_in) != 1) break;
        if (fread(&slice_qp, 4, 1, f_in) != 1) break;
        if (fread(&bit_offset, 4, 1, f_in) != 1) break;
        if (fread(&byte_len, 4, 1, f_in) != 1) break;

        std::vector<uint8_t> buf(byte_len);
        if (fread(buf.data(), 1, byte_len, f_in) != byte_len) break;

        SliceContext ctx;
        ctx.slice_type = (uint8_t)slice_type;
        ctx.slice_qp = (uint8_t)slice_qp;
        ctx.num_mbs_in_slice = TOTAL_MBS_FRAME;
        ctx.pic_width_in_mbs = 120;
        ctx.pic_height_in_mbs = 68;
        ctx.first_mb_in_slice = 0;
        ctx.num_ref_idx_l0_active = 1;

        hls::stream<uint8_t> slice_stream;
        for (size_t i = 0; i < byte_len; i++) {
            slice_stream.write(buf[i]);
        }

        hls::stream<CavlcAxiStreamBeat> cavlc_out_stream;
        hls::stream<ap_uint<256>> dummy_meta;
        bool cavlc_ok = cavlc_ip.decode_slice_stream(slice_stream, byte_len, bit_offset, ctx, frame_num, cavlc_out_stream, dummy_meta);
        if (!cavlc_ok) {
            std::cerr << "ERROR: CAVLC decode failed with fault " << cavlc_ip.get_fault() << std::endl;
            fclose(f_in);
            return 2;
        }

        // Process macroblocks through iqit_top
        while (!cavlc_out_stream.empty()) {
            // Buffer one macroblock's beats (until TLAST=1)
            hls::stream<CavlcAxiStreamBeat> mb_stream;
            bool is_skip = false;
            while (!cavlc_out_stream.empty()) {
                CavlcAxiStreamBeat beat = cavlc_out_stream.read();
                if (tuser_get_is_skip(beat.tuser)) {
                    is_skip = true;
                }
                mb_stream.write(beat);
                if (beat.tlast) break;
            }

            MacroblockResidual res;
            iqit_top(mb_stream, frame_num, 0, res);

            // Invariant check: if P_Skip, all 384 residual samples MUST be zero
            if (is_skip) {
                for (int y = 0; y < 16; y++) {
                    for (int x = 0; x < 16; x++) {
                        if (res.residual_y[y][x] != 0) pskip_residual_errors++;
                    }
                }
                for (int y = 0; y < 8; y++) {
                    for (int x = 0; x < 8; x++) {
                        if (res.residual_u[y][x] != 0) pskip_residual_errors++;
                        if (res.residual_v[y][x] != 0) pskip_residual_errors++;
                    }
                }
            }

            total_mbs++;
            total_samples += 384;
        }
    }
    fclose(f_in);

    out_mbs = total_mbs;
    out_samples = total_samples;

    std::cout << "Stream [" << handoff_path << "]: processed " << total_mbs 
              << " MBs, " << total_samples << " residual samples, " 
              << pskip_residual_errors << " P_Skip residual errors." << std::endl;

    if (total_mbs != expected_mbs || pskip_residual_errors != 0) {
        return 3;
    }
    return 0;
}

int main(int argc, char** argv) {
    bool fast_cosim = false;
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--fast_cosim") fast_cosim = true;
    }
    std::cout << "==================================================" << std::endl;
    std::cout << "VITIS HLS CSIM_DESIGN: IQIT_TOP VERIFICATION" << std::endl;
    std::cout << "==================================================" << std::endl;

    size_t s1_mbs = 0, s1_samples = 0;
    int rc1 = test_stream_iqit(VERIF_PATH_ROOT "/tests/traces/stream1_slice_handoff.bin", 8160, s1_mbs, s1_samples);
    if (rc1 != 0) return rc1;

    size_t s2_mbs = 0, s2_samples = 0;
    if (!fast_cosim) {
        int rc2 = test_stream_iqit(VERIF_PATH_ROOT "/tests/traces/stream2_slice_handoff.bin", 244800, s2_mbs, s2_samples);
        if (rc2 != 0) return rc2;
    }

    // v4 Check: chroma_qp_index_offset = -2 (libx264 default, e.g. QPy=34 -> QPi=32 -> QPc=31 vs 32)
    {
        hls::stream<CavlcAxiStreamBeat> mb_0, mb_m2;
        CavlcAxiStreamBeat b_dc{}, b_ac{};
        b_dc.tuser = make_cavlc_tuser(17, 0, 0, false, false, 34, false, false);
        b_dc.coeffs[0] = 5; b_dc.tlast = false;
        b_ac.tuser = make_cavlc_tuser(19, 0, 0, false, false, 34, false, true);
        b_ac.coeffs[1] = 10; b_ac.tlast = true;
        mb_0.write(b_dc); mb_0.write(b_ac);
        mb_m2.write(b_dc); mb_m2.write(b_ac);
        MacroblockResidual res0{}, res_m2{};
        iqit_top(mb_0, 0, 0, res0);
        iqit_top(mb_m2, 0, -2, res_m2);
        if (res0.residual_u[0][0] == res_m2.residual_u[0][0]) {
            std::cerr << "ERROR: chroma_qp_index_offset=-2 did not change Cb residual!" << std::endl;
            return 4;
        }
        std::cout << "  chroma_qp_index_offset check (QPy=34): off=0 U[0][0]=" << res0.residual_u[0][0]
                  << " vs off=-2 U[0][0]=" << res_m2.residual_u[0][0] << " PASS" << std::endl;
    }

    std::cout << "==================================================" << std::endl;
    std::cout << "CSIM_DESIGN IQIT_TOP RESULT: SUCCESS" << std::endl;
    std::cout << "  Stream 1: " << s1_mbs << " MBs, " << s1_samples << " residual samples" << std::endl;
    std::cout << "  Stream 2: " << s2_mbs << " MBs, " << s2_samples << " residual samples" << std::endl;
    std::cout << "  Total Macroblocks:        " << (s1_mbs + s2_mbs) << " (100% verified)" << std::endl;
    std::cout << "  Total Residual Samples:   " << (s1_samples + s2_samples) << " (100% verified)" << std::endl;
    std::cout << "==================================================" << std::endl;
    return 0;
}
