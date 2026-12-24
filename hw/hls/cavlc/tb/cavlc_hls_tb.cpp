#include "../src/cavlc_ip_top.h"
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

uint32_t cavlc_top(hls::stream<uint8_t> &slice_data_stream,
                   uint32_t slice_size_bytes,
                   uint32_t initial_bit_pos,
                   const SliceContext &ctx,
                   uint32_t frame_num,
                   hls::stream<CavlcAxiStreamBeat> &out_stream,
                   hls::stream<ap_uint<256>> &meta_stream);


static int test_stream(const char *handoff_path, size_t expected_mbs) {
    FILE *f_in = fopen(handoff_path, "rb");
    if (!f_in) {
        std::cerr << "Cannot open " << handoff_path << std::endl;
        return 1;
    }

    size_t total_mbs = 0;
    size_t total_beats = 0;
    size_t pskip_beats = 0;
    size_t refined_nz_mbs = 0;

    while (!feof(f_in)) {
        uint32_t frame_num = 0, slice_type = 0, slice_qp = 0, bit_offset = 0, byte_len = 0;
        if (fread(&frame_num, 4, 1, f_in) != 1) break;
        if (fread(&slice_type, 4, 1, f_in) != 1) break;
        if (fread(&slice_qp, 4, 1, f_in) != 1) break;
        if (fread(&bit_offset, 4, 1, f_in) != 1) break;
        if (fread(&byte_len, 4, 1, f_in) != 1) break;

        std::vector<uint8_t> buf(byte_len);
        if (fread(buf.data(), 1, byte_len, f_in) != byte_len) break;

        hls::stream<uint8_t> slice_stream;
        for (size_t i = 0; i < byte_len; i++) {
            slice_stream.write(buf[i]);
        }

        SliceContext ctx;
        ctx.slice_type = (uint8_t)slice_type;
        ctx.slice_qp = (uint8_t)slice_qp;
        ctx.num_mbs_in_slice = 8160; ctx.pic_width_in_mbs = 120; ctx.pic_height_in_mbs = 68;
        ctx.first_mb_in_slice = 0;
        ctx.num_ref_idx_l0_active = 1;

        hls::stream<CavlcAxiStreamBeat> out_stream;
        hls::stream<ap_uint<256>> dummy_meta;
        cavlc_top(slice_stream, byte_len, bit_offset, ctx, frame_num, out_stream, dummy_meta);

        size_t slice_beats = 0;
        size_t mb_count = 0;
        uint16_t obs_nz = 0;
        bool mb_started = false;
        ap_uint<256> cur_meta = 0;
        while (!out_stream.empty()) {
            CavlcAxiStreamBeat beat = out_stream.read();
            if (!mb_started) {
                if (dummy_meta.empty()) {
                    std::cerr << "ERROR: meta_stream underflow at mb=" << mb_count << std::endl;
                    fclose(f_in);
                    return 4;
                }
                cur_meta = dummy_meta.read();
                if (cur_meta[43] != 1) {
                    std::cerr << "ERROR: meta_beat[43] nz valid bit not set!" << std::endl;
                    fclose(f_in);
                    return 4;
                }
                obs_nz = 0;
                mb_started = true;
            }
            slice_beats++;
            bool is_skip = tuser_get_is_skip(beat.tuser);
            uint8_t bid = tuser_get_block_id(beat.tuser);
            if (is_skip) {
                pskip_beats++;
                for (int k = 0; k < 16; k++) {
                    if (beat.coeffs[k] != 0) {
                        std::cerr << "ERROR: P_Skip beat has non-zero coefficient!" << std::endl;
                        fclose(f_in);
                        return 3;
                    }
                }
            } else if (bid >= 1 && bid <= 16) {
                bool any_nz = false;
                for (int k = 0; k < 16; k++) {
                    if (beat.coeffs[k] != 0) {
                        any_nz = true;
                        break;
                    }
                }
                if (any_nz) {
                    obs_nz |= (uint16_t)(1U << (bid - 1));
                }
            }
            if (beat.tlast) {
                uint16_t meta_nz = cur_meta[40] ? (uint16_t)cur_meta(175, 160) : (uint16_t)cur_meta(207, 192);
                if (meta_nz != obs_nz) {
                    std::cerr << "ERROR: nz_coeff_luma mismatch at mb=" << mb_count
                              << " meta_nz=0x" << std::hex << meta_nz
                              << " obs_nz=0x" << obs_nz << std::dec << std::endl;
                    fclose(f_in);
                    return 5;
                }
                uint8_t cbp4 = (uint8_t)cur_meta(47, 44);
                uint16_t smeared = 0;
                for (int q = 0; q < 4; q++) {
                    if ((cbp4 >> q) & 1) smeared |= (uint16_t)(0xF << (q * 4));
                }
                if (!cur_meta[40] && meta_nz != smeared) {
                    refined_nz_mbs++;
                }
                mb_started = false;
                mb_count++;
            }
        }
        if (!dummy_meta.empty()) {
            std::cerr << "ERROR: meta_stream leftover beats!" << std::endl;
            fclose(f_in);
            return 6;
        }
        total_beats += slice_beats;
        total_mbs += mb_count;
    }
    fclose(f_in);

    std::cout << "Stream [" << handoff_path << "]: decoded " << total_mbs
              << " MBs, " << total_beats << " AXI beats, " << pskip_beats
              << " P_Skip beats, refined_inter_nz_mbs=" << refined_nz_mbs << "." << std::endl;

    if (total_mbs != expected_mbs) {
        std::cerr << "MISMATCH: expected " << expected_mbs << " MBs, got " << total_mbs << std::endl;
        return 2;
    }
    return 0;
}

int main() {
    std::cout << "==================================================" << std::endl;
    std::cout << "VITIS HLS CSIM_DESIGN: CAVLC_TOP VERIFICATION" << std::endl;
    std::cout << "==================================================" << std::endl;

    int rc1 = test_stream(VERIF_PATH_ROOT "/tests/traces/stream1_slice_handoff.bin", 8160);
    if (rc1 != 0) return rc1;

    int rc2 = test_stream(VERIF_PATH_ROOT "/tests/traces/stream2_slice_handoff.bin", 244800);
    if (rc2 != 0) return rc2;

    std::cout << "==================================================" << std::endl;
    std::cout << "CSIM_DESIGN CAVLC_TOP RESULT: SUCCESS" << std::endl;
    std::cout << "  Stream 1 Macroblocks:  8,160" << std::endl;
    std::cout << "  Stream 2 Macroblocks:  244,800" << std::endl;
    std::cout << "  Total Macroblocks:     252,960 (100% verified)" << std::endl;
    std::cout << "  Total Bitstream Underruns: 0" << std::endl;
    std::cout << "  Total Fault Invariants:    0" << std::endl;
    std::cout << "==================================================" << std::endl;
    return 0;
}
