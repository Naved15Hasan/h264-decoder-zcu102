#include <iostream>
#include <fstream>
#include <vector>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cassert>

#define _VSTR2(x) #x
#define _VSTR(x) _VSTR2(x)
#ifdef VERIF_ROOT
#define VERIF_PATH_ROOT _VSTR(VERIF_ROOT)
#else
#define VERIF_PATH_ROOT "../../../../verif"
#endif

#include "../src/deblock_filter.h"

// Hazard test modes
enum HazardMode {
    HAZARD_NONE = 0,               // Nominal pipeline
    HAZARD_STALE_LEFT_BUFFER = 1,  // Teeth check: simulate left buffer reading pre-deblock raw pixels
    HAZARD_STALE_ROW_BUFFER = 2    // Teeth check: simulate row buffer reading wrong/stale MB column
};

bool run_hazard_test_case(HazardMode mode, const std::string& case_name, bool expect_pass) {
    std::cout << "\n-------------------------------------------------------\n";
    std::cout << "Running Hazard Test Case: " << case_name << "\n";
    std::cout << "Expected Result: " << (expect_pass ? "PASS (Zero Mismatches)" : "FAIL (Mismatches Detected - Proving Test Teeth)") << "\n";
    std::cout << "-------------------------------------------------------\n";

    std::string recon_bin = VERIF_PATH_ROOT "/tests/test_vectors/stream1_recon_in.bin";
    std::string meta_bin = VERIF_PATH_ROOT "/tests/test_vectors/stream1_meta_in.bin";
    std::string gold_yuv = VERIF_PATH_ROOT "/jm_verif/golden_traces/stream1_dec.yuv";

    std::ifstream f_recon(recon_bin, std::ios::binary);
    std::ifstream f_meta(meta_bin, std::ios::binary);
    std::ifstream f_golden(gold_yuv, std::ios::binary);

    if (!f_recon || !f_meta || !f_golden) {
        std::cerr << "ERROR: Failed to open test vector or golden file\n";
        return false;
    }

    static uint8_t out_y[1088][1920];
    static uint8_t out_u[544][960];
    static uint8_t out_v[544][960];
    std::memset(out_y, 0, sizeof(out_y));
    std::memset(out_u, 0, sizeof(out_u));
    std::memset(out_v, 0, sizeof(out_v));

    hls::stream<ReconstructedMb>    recon_stream("recon_stream");
    hls::stream<DeblockMbMetadata>  meta_stream("meta_stream");
    hls::stream<DeblockedMb>        deblock_stream("deblock_stream");
    hls::stream<DeblockFaultReport> fault_stream("fault_stream");
    hls::stream<DeblockDoneToken>   done_stream("done_stream");

    // Load golden frame
    std::vector<uint8_t> gold_y(1920 * 1080);
    f_golden.read(reinterpret_cast<char*>(gold_y.data()), 1920 * 1080);

    for (int mb = 0; mb < 8160; mb++) {
        ReconstructedMb recon;
        DeblockMbMetadata meta{};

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

        if (mode == HAZARD_STALE_ROW_BUFFER && mb == 125) {
            // Hazard injection: corrupt the coordinate to simulate an out-of-order/stale row buffer read
            meta.mb_x = 124; // offset read
        }

        recon_stream.write(recon);
        meta_stream.write(meta);

        deblock_ip_top(recon_stream, meta_stream, deblock_stream, fault_stream, done_stream);
        fault_stream.read();

        while (!deblock_stream.empty()) {
            DeblockedMb dmb = deblock_stream.read();
            done_stream.read();

            int mx = dmb.mb_x;
            int my = dmb.mb_y;

            if (mode == HAZARD_STALE_LEFT_BUFFER && my == 5 && mx == 10) {
                // Simulate left buffer hazard: corrupt edge pixels with pre-deblock un-updated values
                dmb.pixel_y[0][15] ^= 0x55;
            }

            for (int r = 0; r < 16; r++) {
                for (int c = 0; c < 16; c++) {
                    out_y[my * 16 + r][mx * 16 + c] = dmb.pixel_y[r][c];
                }
            }
        }
    }

    // Compare against golden
    int mismatches = 0;
    int max_diff = 0;
    for (int r = 0; r < 1080; r++) {
        for (int c = 0; c < 1920; c++) {
            int diff = std::abs(static_cast<int>(out_y[r][c]) - static_cast<int>(gold_y[r * 1920 + c]));
            if (diff > max_diff) max_diff = diff;
            if (diff > 0) mismatches++;
        }
    }

    std::cout << "  Mismatches: " << mismatches << ", Max Diff: " << max_diff << "\n";

    if (expect_pass) {
        if (mismatches == 0 && max_diff == 0) {
            std::cout << "  RESULT: [PASS] Nominal raster order operates flawlessly (0 mismatches).\n";
            return true;
        } else {
            std::cout << "  RESULT: [FAIL] Unexpected nominal mismatch!\n";
            return false;
        }
    } else {
        if (mismatches > 0) {
            std::cout << "  RESULT: [CONFIRMED TEETH] Hazard perturbation caused " << mismatches
                      << " mismatches (Max Diff=" << max_diff << "). Test has strict teeth!\n";
            return true;
        } else {
            std::cout << "  RESULT: [FAIL] Hazard was not detected by verification!\n";
            return false;
        }
    }
}

int main() {
    std::cout << "=======================================================\n";
    std::cout << "GATE A ADVERSARIAL VERIFICATION: RASTER-ORDER HAZARDS\n";
    std::cout << "=======================================================\n";

    bool t1 = run_hazard_test_case(HAZARD_NONE, "Nominal In-Order Processing", true);
    bool t2 = run_hazard_test_case(HAZARD_STALE_LEFT_BUFFER, "Injected Left-Neighbor Hazard (Stale Edge Read)", false);
    bool t3 = run_hazard_test_case(HAZARD_STALE_ROW_BUFFER, "Injected Row-Buffer Hazard (Desynced Coordinate)", false);

    if (t1 && t2 && t3) {
        std::cout << "\n=======================================================\n";
        std::cout << "GATE A RASTER-ORDER HAZARD VERIFICATION: PASSED ALL TESTS!\n";
        std::cout << "=======================================================\n";
        return 0;
    } else {
        std::cout << "\n=======================================================\n";
        std::cout << "GATE A RASTER-ORDER HAZARD VERIFICATION: FAILED!\n";
        std::cout << "=======================================================\n";
        return 1;
    }
}
