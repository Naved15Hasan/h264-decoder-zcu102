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

#include "../../common/h264_common_types.h"
#define RECONSTRUCTED_MB_STRUCT_DEFINED
#include "../../recon/src/recon_adder.h"
#include "../src/deblock_filter.h"

int main() {
    std::cout << "\n=======================================================\n";
    std::cout << "GATE A DECOUPLED CO-SIMULATION: RECON ADDER -> DEBLOCK\n";
    std::cout << "=======================================================\n";

    std::string recon_bin = VERIF_PATH_ROOT "/tests/test_vectors/stream1_recon_in.bin";
    std::string meta_bin  = VERIF_PATH_ROOT "/tests/test_vectors/stream1_meta_in.bin";
    std::string gold_yuv  = VERIF_PATH_ROOT "/jm_verif/golden_traces/stream1_dec.yuv";

    std::ifstream f_recon(recon_bin, std::ios::binary);
    std::ifstream f_meta(meta_bin, std::ios::binary);
    std::ifstream f_golden(gold_yuv, std::ios::binary);

    if (!f_recon || !f_meta || !f_golden) {
        std::cerr << "ERROR: Failed to open test vector or golden file\n";
        return 1;
    }

    // Module 10 streams
    hls::stream<ResidualLuma4x4Beat>    residual_luma_in("residual_luma_in");
    hls::stream<ResidualChromaMetaBeat> residual_chroma_meta_in("residual_chroma_meta_in");
    hls::stream<MbTuser>                tuser_in("tuser_in");
    hls::stream<PredictedMb>             pred_mb_in("pred_mb_in");
    hls::stream<Pred4x4Block>            pred4x4_in("pred4x4_in");
    hls::stream<ReconFeedback4x4>         recon_feedback_out("recon_feedback_out");
    hls::stream<ReconstructedMb>          recon_adder_out("recon_adder_out");
    hls::stream<MbFaultReport>            recon_fault_out("recon_fault_out");
    hls::stream<MbDoneToken>              recon_done_token_out("recon_done_token_out");

    // Module 11 streams
    hls::stream<DeblockMbMetadata>  meta_stream("meta_stream");
    hls::stream<DeblockedMb>        deblock_out("deblock_out");
    hls::stream<DeblockFaultReport> deblock_fault_out("deblock_fault_out");
    hls::stream<DeblockDoneToken>   deblock_done_out("deblock_done_out");

    static uint8_t out_y[1088][1920];
    static uint8_t out_u[544][960];
    static uint8_t out_v[544][960];
    std::memset(out_y, 0, sizeof(out_y));
    std::memset(out_u, 0, sizeof(out_u));
    std::memset(out_v, 0, sizeof(out_v));

    std::cout << "Feeding 8160 macroblocks through chained Module 10 (Recon Adder) -> Module 11 (Deblock Filter)...\n";

    for (int mb = 0; mb < 8160; mb++) {
        uint32_t fn;
        uint16_t addr;
        uint8_t raw_y[16][16];
        uint8_t raw_u[8][8];
        uint8_t raw_v[8][8];

        f_recon.read(reinterpret_cast<char*>(&fn), 4);
        f_recon.read(reinterpret_cast<char*>(&addr), 2);
        f_recon.read(reinterpret_cast<char*>(raw_y), 256);
        f_recon.read(reinterpret_cast<char*>(raw_u), 64);
        f_recon.read(reinterpret_cast<char*>(raw_v), 64);

        DeblockMbMetadata meta{};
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

        // Feed Module 10 (Recon Adder)
        MbTuser tuser{};
        tuser.is_intra = false; // whole-block path test
        tuser.is_i16 = true;
        tuser.mb_x = meta.mb_x;
        tuser.mb_y = meta.mb_y;
        tuser_in.write(tuser);

        // Residual: 0, Pred: raw pixels -> Recon = raw pixels
        for (int blk = 0; blk < 16; blk++) {
            ResidualLuma4x4Beat rb{};
            rb.block_scan_idx = blk;
            residual_luma_in.write(rb);
        }

        ResidualChromaMetaBeat cb{};
        cb.frame_num = fn;
        cb.mb_addr = addr;
        cb.fault_code = IQIT_FAULT_NONE;
        residual_chroma_meta_in.write(cb);

        PredictedMb pmb{};
        for (int r = 0; r < 16; r++)
            for (int c = 0; c < 16; c++)
                pmb.pred_y[r][c] = raw_y[r][c];
        for (int r = 0; r < 8; r++)
            for (int c = 0; c < 8; c++) {
                pmb.pred_u[r][c] = raw_u[r][c];
                pmb.pred_v[r][c] = raw_v[r][c];
            }
        pred_mb_in.write(pmb);

        // Execute Recon Adder (Module 10)
        recon_adder_top(residual_luma_in, residual_chroma_meta_in, tuser_in,
                        pred_mb_in, pred4x4_in, recon_feedback_out,
                        recon_adder_out, recon_fault_out, recon_done_token_out);

        recon_fault_out.read();
        recon_done_token_out.read();

        // Feed Module 11 (Deblocking Filter) from Recon Adder egress
        meta_stream.write(meta);

        deblock_ip_top(recon_adder_out, meta_stream, deblock_out, deblock_fault_out, deblock_done_out);

        deblock_fault_out.read();

        while (!deblock_out.empty()) {
            DeblockedMb dmb = deblock_out.read();
            deblock_done_out.read();

            int mx = dmb.mb_x;
            int my = dmb.mb_y;
            for (int r = 0; r < 16; r++) {
                for (int c = 0; c < 16; c++) {
                    out_y[my * 16 + r][mx * 16 + c] = dmb.pixel_y[r][c];
                }
            }
            for (int r = 0; r < 8; r++) {
                for (int c = 0; c < 8; c++) {
                    out_u[my * 8 + r][mx * 8 + c] = dmb.pixel_u[r][c];
                    out_v[my * 8 + r][mx * 8 + c] = dmb.pixel_v[r][c];
                }
            }
        }
    }

    std::cout << "Co-simulation completed across all 8,160 macroblocks.\n";

    // Compare against golden output
    std::vector<uint8_t> gold_y(1920 * 1080);
    std::vector<uint8_t> gold_u(960 * 540);
    std::vector<uint8_t> gold_v(960 * 540);
    f_golden.read(reinterpret_cast<char*>(gold_y.data()), 1920 * 1080);
    f_golden.read(reinterpret_cast<char*>(gold_u.data()), 960 * 540);
    f_golden.read(reinterpret_cast<char*>(gold_v.data()), 960 * 540);

    int max_diff_y = 0, mismatches_y = 0;
    for (int r = 0; r < 1080; r++) {
        for (int c = 0; c < 1920; c++) {
            int diff = std::abs(static_cast<int>(out_y[r][c]) - static_cast<int>(gold_y[r * 1920 + c]));
            if (diff > max_diff_y) max_diff_y = diff;
            if (diff > 0) mismatches_y++;
        }
    }

    int max_diff_u = 0, mismatches_u = 0;
    for (int r = 0; r < 540; r++) {
        for (int c = 0; c < 960; c++) {
            int diff = std::abs(static_cast<int>(out_u[r][c]) - static_cast<int>(gold_u[r * 960 + c]));
            if (diff > max_diff_u) max_diff_u = diff;
            if (diff > 0) mismatches_u++;
        }
    }

    int max_diff_v = 0, mismatches_v = 0;
    for (int r = 0; r < 540; r++) {
        for (int c = 0; c < 960; c++) {
            int diff = std::abs(static_cast<int>(out_v[r][c]) - static_cast<int>(gold_v[r * 960 + c]));
            if (diff > max_diff_v) max_diff_v = diff;
            if (diff > 0) mismatches_v++;
        }
    }

    std::cout << "Co-Simulation Diff Results:\n";
    std::cout << "  Luma   (Y): Max Diff = " << max_diff_y << ", Mismatches = " << mismatches_y << " / 2,073,600\n";
    std::cout << "  Chroma (U): Max Diff = " << max_diff_u << ", Mismatches = " << mismatches_u << " / 518,400\n";
    std::cout << "  Chroma (V): Max Diff = " << max_diff_v << ", Mismatches = " << mismatches_v << " / 518,400\n";

    if (max_diff_y == 0 && max_diff_u == 0 && max_diff_v == 0) {
        std::cout << ">>> DECOUPLED CO-SIMULATION: 100% BIT-EXACT PASS! ZERO MISMATCHES! <<<\n";
        return 0;
    } else {
        std::cout << ">>> DECOUPLED CO-SIMULATION: FAILED! <<<\n";
        return 1;
    }
}
