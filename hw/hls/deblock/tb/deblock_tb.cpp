#include <iostream>
#include <fstream>
#include <vector>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cassert>
#include <iomanip>

#define _VSTR2(x) #x
#define _VSTR(x) _VSTR2(x)
#ifdef VERIF_ROOT
#define VERIF_PATH_ROOT _VSTR(VERIF_ROOT)
#else
#define VERIF_PATH_ROOT "../../../../verif"
#endif

#include "../src/deblock_filter.h"

// Helper to load binary vectors
bool run_stream_test(
    const std::string& recon_bin_path,
    const std::string& meta_bin_path,
    const std::string& golden_bin_path,
    const std::string& stream_name,
    int total_frames
) {
    std::cout << "\n=======================================================\n";
    std::cout << "Starting Deblock Standalone Verification: " << stream_name << "\n";
    std::cout << "=======================================================\n";

    std::ifstream f_recon(recon_bin_path, std::ios::binary);
    std::ifstream f_meta(meta_bin_path, std::ios::binary);
    std::ifstream f_golden(golden_bin_path, std::ios::binary);

    if (!f_recon.is_open() || !f_meta.is_open() || !f_golden.is_open()) {
        std::cerr << "ERROR: Failed to open input files.\n";
        return false;
    }

    hls::stream<ReconstructedMb>    recon_stream("recon_stream");
    hls::stream<DeblockMbMetadata>  meta_stream("meta_stream");
    hls::stream<DeblockedMb>        deblock_stream("deblock_stream");
    hls::stream<DeblockFaultReport> fault_stream("fault_stream");
    hls::stream<DeblockDoneToken>   done_stream("done_stream");

    int total_mismatches_y = 0;
    int total_mismatches_u = 0;
    int total_mismatches_v = 0;
    int fault_count = 0;

    for (int frame_idx = 0; frame_idx < total_frames; frame_idx++) {
        int max_diff_y = 0, mismatches_y = 0;
        int max_diff_u = 0, mismatches_u = 0;
        int max_diff_v = 0, mismatches_v = 0;
        int mbs_emitted = 0;

        for (int mb = 0; mb < 8160; mb++) {
            ReconstructedMb recon{};
            DeblockMbMetadata meta{};

            // Read pixel beat
            f_recon.read(reinterpret_cast<char*>(&recon.frame_num), 4);
            f_recon.read(reinterpret_cast<char*>(&recon.mb_addr), 2);
            f_recon.read(reinterpret_cast<char*>(recon.recon_y), 256);
            f_recon.read(reinterpret_cast<char*>(recon.recon_u), 64);
            f_recon.read(reinterpret_cast<char*>(recon.recon_v), 64);

            // Read metadata beat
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

            // Execute top-level HLS core
            deblock_ip_top(recon_stream, meta_stream, deblock_stream, fault_stream, done_stream);

            DeblockFaultReport fr = fault_stream.read();
            if (fr.fault_code != DEBLOCK_FAULT_NONE) { std::cerr << "recon_fn=" << recon.frame_num << " recon_mb=" << recon.mb_addr << " meta_fn=" << meta.frame_num << " meta_mb=" << meta.mb_addr << "\n";
                std::cerr << "FAULT detected at Frame " << frame_idx << " MB " << mb << ": code " << fr.fault_code << "\n";
                fault_count++;
            }

            while (!deblock_stream.empty()) {
                DeblockedMb dmb = deblock_stream.read();
                DeblockDoneToken dt = done_stream.read();

                assert(dt.valid);
                assert(dmb.mb_addr == dt.mb_addr);

                // Read golden out
                uint32_t g_fn;
                uint16_t g_mb;
                uint8_t gold_y[16][16], gold_u[8][8], gold_v[8][8];
                f_golden.read(reinterpret_cast<char*>(&g_fn), 4);
                f_golden.read(reinterpret_cast<char*>(&g_mb), 2);
                f_golden.read(reinterpret_cast<char*>(gold_y), 256);
                f_golden.read(reinterpret_cast<char*>(gold_u), 64);
                f_golden.read(reinterpret_cast<char*>(gold_v), 64);

                assert(g_fn == dmb.frame_num);
                assert(g_mb == dmb.mb_addr);

                int mx = dmb.mb_x;
                int my = dmb.mb_y;

                for (int r = 0; r < 16; r++) {
                    for (int c = 0; c < 16; c++) {
                        int diff = std::abs((int)dmb.pixel_y[r][c] - (int)gold_y[r][c]);
                        if (diff > max_diff_y) max_diff_y = diff;
                        if (diff > 0) {
                            mismatches_y++;
                            if (mismatches_y < 10) {
                                std::cout << "Mismatch Y at Frame " << dmb.frame_num << " MB(" << mx << "," << my << ") "
                                          << "offset(" << c << "," << r << ") -> HW: " << (int)dmb.pixel_y[r][c] 
                                          << " SW: " << (int)gold_y[r][c] << "\n";
                            }
                        }
                    }
                }
                for (int r = 0; r < 8; r++) {
                    for (int c = 0; c < 8; c++) {
                        int diffu = std::abs((int)dmb.pixel_u[r][c] - (int)gold_u[r][c]);
                        if (diffu > max_diff_u) max_diff_u = diffu;
                        if (diffu > 0) mismatches_u++;

                        int diffv = std::abs((int)dmb.pixel_v[r][c] - (int)gold_v[r][c]);
                        if (diffv > max_diff_v) max_diff_v = diffv;
                        if (diffv > 0) mismatches_v++;
                    }
                }

                mbs_emitted++;
            }
        }
        
        std::cout << "Frame " << frame_idx << " Results:\n";
        std::cout << "  Luma   (Y): Max Diff = " << max_diff_y << ", Mismatches = " << mismatches_y << " / 2,088,960\n";
        std::cout << "  Chroma (U): Max Diff = " << max_diff_u << ", Mismatches = " << mismatches_u << " / 522,240\n";
        std::cout << "  Chroma (V): Max Diff = " << max_diff_v << ", Mismatches = " << mismatches_v << " / 522,240\n";
        
        total_mismatches_y += mismatches_y;
        total_mismatches_u += mismatches_u;
        total_mismatches_v += mismatches_v;
    }

    std::cout << ">>> " << stream_name << " TOTAL MISMATCHES Y: " << total_mismatches_y << " U: " << total_mismatches_u << " V: " << total_mismatches_v << " <<<\n";
    return (total_mismatches_y == 0 && total_mismatches_u == 0 && total_mismatches_v == 0);
}

int main() {
    bool p1 = run_stream_test(
        VERIF_PATH_ROOT "/tests/test_vectors/stream1_all_recon_in.bin",
        VERIF_PATH_ROOT "/tests/test_vectors/stream1_all_meta_in.bin",
        VERIF_PATH_ROOT "/tests/test_vectors/stream1_all_golden_out.yuv",
        "STREAM 1 (1080p Baseline IDR)",
        1
    );

    const char* fast_cosim = std::getenv("FAST_COSIM");
    if (fast_cosim) {
        if (p1) {
            std::cout << "\n=======================================================\n";
            std::cout << "MODULE 11 STANDALONE VERIFICATION (FAST COSIM): PASSED\n";
            std::cout << "=======================================================\n";
            return 0;
        } else {
            return 1;
        }
    }

    bool p2 = run_stream_test(
        VERIF_PATH_ROOT "/tests/test_vectors/stream2_all_recon_in.bin",
        VERIF_PATH_ROOT "/tests/test_vectors/stream2_all_meta_in.bin",
        VERIF_PATH_ROOT "/tests/test_vectors/stream2_all_golden_out.yuv",
        "STREAM 2 (1080p 30 Frames)",
        30
    );

    // v4 targeted sanity checks: chroma_qp_index_offset != 0 + P_8x8 mv2/mv3 edge
    bool p_v4_unit = false;
    {
        auto run_unit = [](int8_t cqp_off, uint8_t pshape, int16_t mv2x, int16_t mv3x,
                           uint8_t &out_u3, uint8_t &out_y_row12) {
            hls::stream<ReconstructedMb> rs; hls::stream<DeblockMbMetadata> ms;
            hls::stream<DeblockedMb> ds; hls::stream<DeblockFaultReport> fs; hls::stream<DeblockDoneToken> ts;
            for (int m = 0; m < 120; m++) {
                ReconstructedMb r{}; DeblockMbMetadata md{};
                r.frame_num = 0; r.mb_addr = m;
                md.frame_num = 0; md.mb_addr = m; md.mb_x = m; md.mb_y = 0; md.qp = 36;
                md.chroma_qp_index_offset = cqp_off;
                if (m == 0) {
                    md.part_shape = pshape; md.mv2_x = mv2x; md.mv3_x = mv3x;
                    for (int row = 0; row < 16; row++)
                        for (int col = 0; col < 16; col++) r.recon_y[row][col] = (col < 8) ? 80 : 120;
                    for (int row = 0; row < 8; row++)
                        for (int col = 0; col < 8; col++) r.recon_u[row][col] = (col < 4) ? 100 : 114;
                }
                rs.write(r); ms.write(md);
                deblock_ip_top(rs, ms, ds, fs, ts);
                fs.read();
                while (!ds.empty()) {
                    DeblockedMb d = ds.read(); ts.read();
                    if (d.mb_x == 0 && d.mb_y == 0) {
                        out_u3 = d.pixel_u[6][3];
                        out_y_row12 = d.pixel_y[12][7];
                    }
                }
            }
            for (int r = 1; r < 68; r++) {
                for (int c = 0; c < 120; c++) {
                    ReconstructedMb rec{}; DeblockMbMetadata md{};
                    rec.frame_num = 0; rec.mb_addr = r * 120 + c;
                    md.frame_num = 0; md.mb_addr = rec.mb_addr; md.mb_x = c; md.mb_y = r; md.qp = 26;
                    rs.write(rec); ms.write(md);
                    deblock_ip_top(rs, ms, ds, fs, ts);
                    fs.read();
                    while (!ds.empty()) {
                        DeblockedMb d = ds.read(); ts.read();
                        if (d.mb_x == 0 && d.mb_y == 0) {
                            out_u3 = d.pixel_u[6][3];
                            out_y_row12 = d.pixel_y[12][7];
                        }
                    }
                }
            }
        };
        uint8_t u3_off0 = 0, u3_offm12 = 0, u3_dummy = 0, y_same = 0, y_diff = 0, y_dummy = 0;
        run_unit(0, 3, 0, 8, u3_off0, y_diff);
        run_unit(-12, 3, 0, 8, u3_offm12, y_dummy);
        run_unit(-12, 3, 0, 0, u3_dummy, y_same);
        p_v4_unit = (u3_off0 != u3_offm12) && (u3_offm12 == 100) && (y_diff != y_same);
        std::cout << "v4 Deblock unit: chroma_off(0 vs -12) u3=" << (int)u3_off0 << " vs " << (int)u3_offm12
                  << ", P_8x8 mv2/mv3 y[12][7]=" << (int)y_diff << " vs " << (int)y_same
                  << " => " << (p_v4_unit ? "PASS" : "FAIL") << "\n";
    }

    if (p1 && p2 && p_v4_unit) {
        std::cout << "\n=======================================================\n";
        std::cout << "MODULE 11 STANDALONE VERIFICATION: ALL STREAMS PASSED\n";
        std::cout << "=======================================================\n";
        return 0;
    } else {
        std::cout << "\n=======================================================\n";
        std::cout << "MODULE 11 STANDALONE VERIFICATION: FAILED!\n";
        std::cout << "=======================================================\n";
        return 1;
    }
}
