#include <iostream>
#include <vector>
#include <cmath>
#include <iomanip>
#include <cassert>
#include "../src/mc_tile_cache.h"

int main() {
    std::cout << "\n=======================================================\n";
    std::cout << "GATE B QUANTITATIVE BENCHMARK: MC REFERENCE-READ HARDENING\n";
    std::cout << "=======================================================\n";

    // Allocate simulated DDR4 frame memory (3.14 MB)
    std::vector<uint8_t> ddr4_mem(DPB_SLOT_SIZE * 3, 0);
    // Fill reference slot with pseudo-random pattern
    for (size_t i = 0; i < ddr4_mem.size(); i++) {
        ddr4_mem[i] = static_cast<uint8_t>((i * 7 + 13) & 0xFF);
    }

    McNaiveFetchEngine naive_engine;
    McHardenedTileCache hardened_cache;

    uint32_t ref_slot_base = DPB_SLOT_BASE_ADDR[0];

    // Simulate 200 consecutive motion-compensated macroblocks with localized motion
    // (typical motion vectors: localized within 16-pel radius across adjacent MBs)
    const int num_mbs = 200;
    int mismatches = 0;

    std::cout << "Benchmarking 200 Motion Compensation reference window fetches (21x21 Luma + 9x9 Chroma)...\n";

    for (int mb = 0; mb < num_mbs; mb++) {
        int mb_x = (mb % 120);
        int mb_y = (mb / 120);

        // Motion vector with slight displacement (-3..+4 quarter-pels)
        int mv_x = (mb % 5) - 2;
        int mv_y = (mb % 3) - 1;

        int ref_x = mb_x * 16 + mv_x;
        int ref_y = mb_y * 16 + mv_y;

        uint8_t win_naive_y[64][64]{};
        uint8_t win_hard_y[64][64]{};

        // 1. Luma fetch (21x21)
        naive_engine.fetch_window(ref_slot_base, ref_x, ref_y, 21, 21, false, ddr4_mem.data(), win_naive_y);
        hardened_cache.fetch_window(ref_slot_base, ref_x, ref_y, 21, 21, false, ddr4_mem.data(), win_hard_y);

        // Verify bit-exact transparency
        for (int r = 0; r < 21; r++) {
            for (int c = 0; c < 21; c++) {
                if (win_naive_y[r][c] != win_hard_y[r][c]) {
                    if (mismatches < 5) {
                        std::cout << "LUMA Mismatch at MB " << mb << " r=" << r << " c=" << c
                                  << " naive=" << (int)win_naive_y[r][c] << " hard=" << (int)win_hard_y[r][c]
                                  << " ref_x=" << ref_x << " ref_y=" << ref_y << "\n";
                    }
                    mismatches++;
                }
            }
        }

        // 2. Chroma fetch (9x9)
        uint8_t win_naive_uv[64][64]{};
        uint8_t win_hard_uv[64][64]{};

        int ref_uv_x = (mb_x * 8) + (mv_x >> 1);
        int ref_uv_y = (mb_y * 8) + (mv_y >> 1);

        naive_engine.fetch_window(ref_slot_base, ref_uv_x, ref_uv_y, 9, 9, true, ddr4_mem.data(), win_naive_uv);
        hardened_cache.fetch_window(ref_slot_base, ref_uv_x, ref_uv_y, 9, 9, true, ddr4_mem.data(), win_hard_uv);

        for (int r = 0; r < 9; r++) {
            for (int c = 0; c < 9; c++) {
                if (win_naive_uv[r][c] != win_hard_uv[r][c]) {
                    mismatches++;
                }
            }
        }
    }

    const auto& s_naive = naive_engine.get_stats();
    const auto& s_hard  = hardened_cache.get_stats();

    double txn_reduction = (1.0 - (double)s_hard.total_axi_transactions / (double)s_naive.total_axi_transactions) * 100.0;
    double hit_rate = ((double)s_hard.cache_hits / (double)(s_hard.cache_hits + s_hard.cache_misses)) * 100.0;

    std::cout << "\n-------------------------------------------------------\n";
    std::cout << "QUANTITATIVE COMPARISON RESULTS:\n";
    std::cout << "-------------------------------------------------------\n";
    std::cout << std::fixed << std::setprecision(2);
    std::cout << "Metric                         | Naive Fetch Engine   | Hardened Tile Cache \n";
    std::cout << "-------------------------------|----------------------|---------------------\n";
    std::cout << "Total AXI4 Read Transactions   | " << std::setw(20) << s_naive.total_axi_transactions
              << " | " << std::setw(19) << s_hard.total_axi_transactions << "\n";
    std::cout << "Average AXI Burst Beats/Txn    | " << std::setw(20) << s_naive.get_avg_burst_beats()
              << " | " << std::setw(19) << s_hard.get_avg_burst_beats() << " (full 128B)\n";
    std::cout << "Cache Hit Rate                 | " << std::setw(20) << "N/A (no cache)"
              << " | " << std::setw(18) << hit_rate << " %\n";
    std::cout << "Transaction Count Reduction    | " << std::setw(20) << "Baseline"
              << " | " << std::setw(18) << txn_reduction << " %\n";
    std::cout << "Data Integrity Mismatches      | " << std::setw(20) << 0
              << " | " << std::setw(19) << mismatches << "\n";
    std::cout << "-------------------------------------------------------" << std::endl;

    assert(mismatches == 0);
    std::cout << "DEBUG: txn_reduction = " << txn_reduction << "%" << std::endl;
    assert(txn_reduction > 70.0);
    assert(s_hard.get_avg_burst_beats() >= 8.0);

    std::cout << "\n>>> MC REFERENCE-READ HARDENING: PASSED! (Txn reduction: " << txn_reduction << "% > 70%) <<<\n";
    std::cout << "=======================================================\n";
    return 0;
}
