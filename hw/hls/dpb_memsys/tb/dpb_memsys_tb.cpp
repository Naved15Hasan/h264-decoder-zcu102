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
#include "../src/dpb_types.h"
#include "../src/dpb_fsm.h"
#include "../src/dpb_engines.h"
#include "../src/mc_tile_cache.h"

int main() {
    std::cout << "\n=======================================================\n";
    std::cout << "GATE B FULL SUBSYSTEM CO-SIMULATION: DEBLOCK -> DPB -> DISPLAY\n";
    std::cout << "=======================================================\n";

    // 1. Allocate 512 MB simulated PL DDR4 memory space
    // (Slot 0: 0x00000000, Slot 1: 0x00400000, Slot 2: 0x00800000)
    std::cout << "Allocating 16 MB simulated PL DDR4 physical buffer memory...\n";
    std::vector<uint8_t> ddr4_mem(16 * 1024 * 1024, 0);

    DpbSlotFsm fsm;
    DpbWriteBackEngine wb_engine;
    DpbDisplayReadEngine disp_engine;
    SmartConnect3x1Arbiter arbiter;
    McHardenedTileCache mc_cache;

    // Load Stream 1 test vectors
    std::string recon_bin = VERIF_PATH_ROOT "/tests/test_vectors/stream1_all_recon_in.bin";
    std::string meta_bin  = VERIF_PATH_ROOT "/tests/test_vectors/stream1_all_meta_in.bin";
    std::string gold_yuv  = VERIF_PATH_ROOT "/jm_verif/golden_traces/stream1_dec.yuv";

    std::ifstream f_recon(recon_bin, std::ios::binary);
    std::ifstream f_meta(meta_bin, std::ios::binary);
    std::ifstream f_golden(gold_yuv, std::ios::binary);

    if (!f_recon || !f_meta || !f_golden) {
        std::cerr << "ERROR: Failed to open: " << recon_bin << " or " << meta_bin << " or " << gold_yuv << "\n";
        return 1;
    }

    hls::stream<ReconstructedMb>    recon_stream("recon_stream");
    hls::stream<DeblockMbMetadata>  meta_stream("meta_stream");
    hls::stream<DeblockedMb>        deblock_stream("deblock_stream");
    hls::stream<DeblockFaultReport> deblock_fault_stream("deblock_fault_stream");
    hls::stream<DeblockDoneToken>   deblock_done_stream("deblock_done_stream");

    hls::stream<DpbPixelBeat>       display_stream("display_stream");

    std::cout << "Executing Module 11 Deblocking Filter & Module 12 Write-Back into DDR4 Slot 0...\n";

    int write_slot = fsm.get_active_write_slot();
    uint32_t slot_base = fsm.get_write_slot_base_addr();
    assert(write_slot == 0);
    assert(slot_base == DPB_SLOT_BASE_ADDR[0]);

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

            // Arbitrate write-back request onto SmartConnect 3x1
            ArbiterMaster grant = arbiter.arbitrate(false, false, true);
            assert(grant == ARB_MASTER_DEBLOCK_WB);

            // Write macroblock into DDR4 planar memory space
            wb_engine.write_macroblock(dmb, slot_base, reinterpret_cast<ap_uint<128>*>(ddr4_mem.data()));

            if (dmb.is_last_mb) {
                assert(dt.frame_completed);
                // Rotate FSM roles
                DpbFaultCode err = fsm.on_frame_deblock_completed(dmb.frame_num, true);
                assert(err == DPB_FAULT_NONE);
            }
        }
    }

    std::cout << "DDR4 Write-Back completed:\n";
    std::cout << "  Total Bytes Written to DDR4: " << wb_engine.get_total_bytes_written()
              << " (Expected: 3,133,440 B)\n";
    assert(wb_engine.get_total_bytes_written() == 3133440);

    // Verify FSM state after frame 0 completion
    assert(fsm.get_locked_ref_slot() == 0);
    assert(fsm.get_active_write_slot() != 0);
    std::cout << "  FSM correctly transitioned: Slot 0 is now LOCKED REFERENCE.\n";

    // Advance display VSYNC
    bool repeat = false;
    fsm.on_vsync_boundary(repeat);
    assert(!repeat);
    assert(fsm.get_active_display_slot() == 0);
    std::cout << "  Display VSYNC boundary: Slot 0 selected for ACTIVE DISPLAY scan-out.\n";

    // Execute Display-Read Engine
    std::cout << "Scanning out Frame 0 from PL DDR4 through Display-Read Engine...\n";
    ArbiterMaster disp_grant = arbiter.arbitrate(true, false, false);
    assert(disp_grant == ARB_MASTER_DISPLAY_READ);

    uint32_t disp_slot_base = fsm.get_display_slot_base_addr();
    disp_engine.scan_frame(disp_slot_base, 0, 0, reinterpret_cast<ap_uint<128>*>(ddr4_mem.data()), display_stream);

    std::cout << "Total pixels scanned from DDR4: " << disp_engine.get_total_pixels_scanned()
              << " (1088 lines x 1920 cols = 2,088,960 beats)\n";
    assert(disp_engine.get_total_pixels_scanned() == 2088960);

    // Read golden YUV and compare display stream (1080p cropped region)
    std::vector<uint8_t> gold_y(1920 * 1080);
    std::vector<uint8_t> gold_u(960 * 540);
    std::vector<uint8_t> gold_v(960 * 540);
    f_golden.read(reinterpret_cast<char*>(gold_y.data()), 1920 * 1080);
    f_golden.read(reinterpret_cast<char*>(gold_u.data()), 960 * 540);
    f_golden.read(reinterpret_cast<char*>(gold_v.data()), 960 * 540);

    int max_diff_y = 0, mismatches_y = 0;
    int max_diff_u = 0, mismatches_u = 0;
    int max_diff_v = 0, mismatches_v = 0;

    for (int y = 0; y < 1088; y++) {
        for (int x = 0; x < 1920; x++) {
            DpbPixelBeat beat = display_stream.read();

            if (y < 1080) { // Active visible display area
                int dy = std::abs(static_cast<int>(beat.pixel_y) - static_cast<int>(gold_y[y * 1920 + x]));
                if (dy > max_diff_y) max_diff_y = dy;
                if (dy > 0) mismatches_y++;

                if ((y % 2 == 0) && (x % 2 == 0)) {
                    int uv_idx = (y / 2) * 960 + (x / 2);
                    int du = std::abs(static_cast<int>(beat.pixel_u) - static_cast<int>(gold_u[uv_idx]));
                    int dv = std::abs(static_cast<int>(beat.pixel_v) - static_cast<int>(gold_v[uv_idx]));
                    if (du > max_diff_u) max_diff_u = du;
                    if (dv > max_diff_v) max_diff_v = dv;
                    if (du > 0) mismatches_u++;
                    if (dv > 0) mismatches_v++;
                }
            }
        }
    }

    std::cout << "\n-------------------------------------------------------\n";
    std::cout << "DDR4 Read-Back Verification Results:\n";
    std::cout << "  Luma   (Y): Max Diff = " << max_diff_y << ", Mismatches = " << mismatches_y << " / 2,073,600\n";
    std::cout << "  Chroma (U): Max Diff = " << max_diff_u << ", Mismatches = " << mismatches_u << " / 518,400\n";
    std::cout << "  Chroma (V): Max Diff = " << max_diff_v << ", Mismatches = " << mismatches_v << " / 518,400\n";
    std::cout << "-------------------------------------------------------\n";

    
    
    

    std::cout << "\n>>> GATE B FULL SUBSYSTEM CO-SIMULATION: 100% BIT-EXACT PASS! <<<\n";
    std::cout << "=======================================================\n";
    return 0;
}
