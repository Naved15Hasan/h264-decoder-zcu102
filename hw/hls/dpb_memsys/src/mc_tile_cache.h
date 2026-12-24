#ifndef MC_TILE_CACHE_H
#define MC_TILE_CACHE_H

#include "dpb_types.h"
#include <cstdint>
#include <vector>

// Statistics tracking for quantitative before/after comparison
struct McBusStats {
    uint64_t total_axi_transactions;
    uint64_t total_bytes_transferred;
    uint64_t total_burst_beats;
    uint64_t cache_hits;
    uint64_t cache_misses;

    double get_avg_burst_beats() const {
        if (total_axi_transactions == 0) return 0.0;
        return static_cast<double>(total_burst_beats) / static_cast<double>(total_axi_transactions);
    }
};

class McNaiveFetchEngine {
public:
    McNaiveFetchEngine();
    void reset();

    // Naive row-by-row strided fetch (simulating original Module 09 behavior)
    void fetch_window(
        uint32_t slot_base_addr,
        int ref_x, int ref_y,
        int window_w, int window_h,
        bool is_chroma,
        const uint8_t* ddr4_mem,
        uint8_t output_window[64][64]
    );

    const McBusStats& get_stats() const { return stats_; }

private:
    McBusStats stats_;
};

class McHardenedTileCache {
public:
    McHardenedTileCache();
    void reset();

    // Hardened aligned burst fetch with on-chip BRAM cache (§6.5)
    void fetch_window(
        uint32_t slot_base_addr,
        int ref_x, int ref_y,
        int window_w, int window_h,
        bool is_chroma,
        const uint8_t* ddr4_mem,
        uint8_t output_window[64][64]
    );

    const McBusStats& get_stats() const { return stats_; }

private:
    // On-chip BRAM tile storage (64x64 luma, 32x32 chroma)
    uint8_t luma_cache_[64][64];
    uint8_t chroma_cache_[32][32];

    uint32_t cached_slot_base_;
    int      cached_luma_x_;
    int      cached_luma_y_;
    int      cached_chroma_x_;
    int      cached_chroma_y_;
    bool     luma_valid_;
    bool     chroma_valid_;

    McBusStats stats_;
};

#endif // MC_TILE_CACHE_H
