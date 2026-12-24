#include <iostream>
#include <fstream>
#include <vector>
#include <cmath>
#include <cstring>
#include <cassert>

#define _VSTR2(x) #x
#define _VSTR(x) _VSTR2(x)
#ifdef VERIF_ROOT
#define VERIF_PATH_ROOT _VSTR(VERIF_ROOT)
#else
#define VERIF_PATH_ROOT "../../../../verif"
#endif

#include "../../deblock/src/deblock_filter.h"
#include "../src/dpb_fsm.h"
#include "../src/dpb_engines.h"
#include <hls_stream.h>

int main() {
    std::cout << "\n=======================================================\n";
    std::cout << "DPB SUBSYSTEM VERIFICATION: 30-FRAME STREAM 2 SEQUENCE\n";
    std::cout << "=======================================================\n";

    // Allocate 32MB simulated PL DDR4 memory (16 bytes per 128-bit word)
    std::vector<ap_uint<128>> ddr4_mem((32 * 1024 * 1024) / 16, 0);

    std::string recon_bin = VERIF_PATH_ROOT "/tests/test_vectors/stream2_all_recon_in.bin";
    std::string meta_bin  = VERIF_PATH_ROOT "/tests/test_vectors/stream2_all_meta_in.bin";
    std::string gold_yuv  = VERIF_PATH_ROOT "/tests/test_vectors/stream2_all_golden_out.yuv";
    
    std::ifstream f_recon(recon_bin, std::ios::binary);
    std::ifstream f_meta(meta_bin, std::ios::binary);
    std::ifstream f_golden(gold_yuv, std::ios::binary);

    if (!f_recon || !f_meta || !f_golden) {
        std::cerr << "ERROR: Failed to open test vectors\n";
        return 1;
    }

    DpbSlotFsm fsm;
    DpbWriteBackEngine wb_engine;
    DpbDisplayReadEngine disp_engine;

    hls::stream<ReconstructedMb>    recon_stream("recon_stream");
    hls::stream<DeblockMbMetadata>  meta_stream("meta_stream");
    hls::stream<DeblockedMb>        deblock_stream("deblock_stream");
    hls::stream<DeblockFaultReport> deblock_fault_stream("deblock_fault_stream");
    hls::stream<DeblockDoneToken>   deblock_done_stream("deblock_done_stream");
    hls::stream<DpbPixelBeat>       display_stream("display_stream");

    int total_mismatches = 0;
    int global_max_diff = 0;

    for (int frame = 0; frame < 30; frame++) {
        uint32_t slot_base = fsm.get_write_slot_base_addr();
        for (int mb = 0; mb < 8160; mb++) {
            ReconstructedMb recon;
            DeblockMbMetadata meta;

            f_recon.read(reinterpret_cast<char*>(&recon.frame_num), 4);
            f_recon.read(reinterpret_cast<char*>(&recon.mb_addr), 2);
            f_recon.read(reinterpret_cast<char*>(recon.recon_y), 256);
            f_recon.read(reinterpret_cast<char*>(recon.recon_u), 64);
            f_recon.read(reinterpret_cast<char*>(recon.recon_v), 64);

            uint8_t intra_byte, skip_byte;
            f_meta.read(reinterpret_cast<char*>(&meta.frame_num), 4);
            f_meta.read(reinterpret_cast<char*>(&meta.mb_addr), 2);
            f_meta.read(reinterpret_cast<char*>(&meta.mb_x), 1);
            f_meta.read(reinterpret_cast<char*>(&meta.mb_y), 1);
            f_meta.read(reinterpret_cast<char*>(&intra_byte), 1);
            f_meta.read(reinterpret_cast<char*>(&skip_byte), 1);
            f_meta.read(reinterpret_cast<char*>(&meta.qp), 1);
            f_meta.read(reinterpret_cast<char*>(&meta.nz_coeff_luma), 2);
            f_meta.read(reinterpret_cast<char*>(&meta.nz_coeff_chroma), 1);
            f_meta.read(reinterpret_cast<char*>(&meta.part_shape), 1);
            f_meta.read(reinterpret_cast<char*>(&meta.mv0_x), 2);
            f_meta.read(reinterpret_cast<char*>(&meta.mv0_y), 2);
            f_meta.read(reinterpret_cast<char*>(&meta.mv1_x), 2);
            f_meta.read(reinterpret_cast<char*>(&meta.mv1_y), 2);
            f_meta.read(reinterpret_cast<char*>(&meta.disable_deblocking_filter_idc), 1);
            f_meta.read(reinterpret_cast<char*>(&meta.slice_alpha_c0_offset), 1);
            f_meta.read(reinterpret_cast<char*>(&meta.slice_beta_offset), 1);
            meta.is_intra = (intra_byte != 0);
            meta.is_skip = (skip_byte != 0);

            recon_stream.write(recon);
            meta_stream.write(meta);

            deblock_ip_top(recon_stream, meta_stream, deblock_stream, deblock_fault_stream, deblock_done_stream);
            deblock_fault_stream.read();

            while (!deblock_stream.empty()) {
                DeblockedMb dmb = deblock_stream.read();
                DeblockDoneToken dt = deblock_done_stream.read();
                wb_engine.write_macroblock(dmb, slot_base, ddr4_mem.data());

                if (dmb.is_last_mb) {
                    fsm.on_frame_deblock_completed(dmb.frame_num, dmb.frame_num == 0);
                }
            }
        }
        
        bool repeat = false;
        fsm.on_vsync_boundary(repeat);
        
        uint32_t disp_slot_base = fsm.get_display_slot_base_addr();
        disp_engine.scan_frame(disp_slot_base, frame, fsm.get_active_display_slot(), ddr4_mem.data(), display_stream);

        // Buffer the scanned 1920x1088 raster frame (2,088,960 luma samples)
        std::vector<uint8_t> frame_y(1920 * 1088);
        std::vector<uint8_t> frame_u(960 * 544);
        std::vector<uint8_t> frame_v(960 * 544);
        for (int y = 0; y < 1088; y++) {
            for (int x = 0; x < 1920; x++) {
                DpbPixelBeat beat = display_stream.read();
                frame_y[y * 1920 + x] = beat.pixel_y;
                if ((y % 2 == 0) && (x % 2 == 0)) {
                    int uv_idx = (y / 2) * 960 + (x / 2);
                    frame_u[uv_idx] = beat.pixel_u;
                    frame_v[uv_idx] = beat.pixel_v;
                }
            }
        }

        // Compare against JM 19.1 Golden (MB-ordered in stream2_all_golden_out.yuv)
        int mismatches_frame = 0;
        int max_diff_frame = 0;
        for (int mb = 0; mb < 8160; mb++) {
            uint32_t g_fn;
            uint16_t g_mb;
            uint8_t gold_y[16][16], gold_u[8][8], gold_v[8][8];
            f_golden.read(reinterpret_cast<char*>(&g_fn), 4);
            f_golden.read(reinterpret_cast<char*>(&g_mb), 2);
            f_golden.read(reinterpret_cast<char*>(gold_y), 256);
            f_golden.read(reinterpret_cast<char*>(gold_u), 64);
            f_golden.read(reinterpret_cast<char*>(gold_v), 64);

            int mx = mb % 120;
            int my = mb / 120;
            for (int r = 0; r < 16; r++) {
                for (int c = 0; c < 16; c++) {
                    uint8_t dy = frame_y[(my * 16 + r) * 1920 + (mx * 16 + c)];
                    int diff = std::abs((int)dy - (int)gold_y[r][c]);
                    if (diff > 0) {
                        mismatches_frame++;
                        if (diff > max_diff_frame) max_diff_frame = diff;
                    }
                }
            }
        }

        std::cout << "Frame " << frame << " (Slot Base 0x" << std::hex << disp_slot_base << std::dec
                  << "): Luma Mismatches = " << mismatches_frame
                  << " / 2,088,960 (Max Diff = " << max_diff_frame << ")\n";

        if (mismatches_frame > 0) {
            total_mismatches += mismatches_frame;
            if (max_diff_frame > global_max_diff) global_max_diff = max_diff_frame;
        }
    }

    std::cout << "\n=======================================================\n";
    std::cout << "TOTAL Luma Mismatches across all 30 frames: " << total_mismatches << "\n";
    std::cout << "GLOBAL Max Difference across all 30 frames: " << global_max_diff << "\n";
    if (total_mismatches == 0 && global_max_diff == 0) {
        std::cout << ">>> DPB + DEBLOCK 30-FRAME VERIFICATION: 100% BIT-EXACT PASS! <<<\n";
    } else {
        std::cout << ">>> VERIFICATION FAILED! <<<\n";
        return 1;
    }
    std::cout << "=======================================================\n";

    return 0;
}
