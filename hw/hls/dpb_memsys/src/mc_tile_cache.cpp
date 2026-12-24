#include "mc_tile_cache.h"
#include <cstring>
#include <algorithm>

// =====================================================================
// Naive Fetch Engine Implementation (Pre-Hardening Baseline)
// =====================================================================
McNaiveFetchEngine::McNaiveFetchEngine() {
    reset();
}

void McNaiveFetchEngine::reset() {
    std::memset(&stats_, 0, sizeof(stats_));
}

void McNaiveFetchEngine::fetch_window(
    uint32_t slot_base_addr,
    int ref_x, int ref_y,
    int window_w, int window_h,
    bool is_chroma,
    const uint8_t* ddr4_mem,
    uint8_t output_window[64][64]
) {
    int pic_width = is_chroma ? 960 : 1920;
    int pic_height = is_chroma ? 544 : 1088;
    uint32_t plane_offset = is_chroma ? DPB_SUBPLANE_OFFSET_CB : DPB_SUBPLANE_OFFSET_Y;

    // Naive fetch: Issues 1 separate narrow AXI read burst PER ROW of the window!
    for (int r = 0; r < window_h; r++) {
        int py = ref_y + r;
        if (py < 0) py = 0;
        if (py >= pic_height) py = pic_height - 1;

        stats_.total_axi_transactions++;

        // AXI4 bus is 128-bit (16 bytes). A transfer of window_w bytes (e.g. 21 bytes)
        // takes ceil(21 / 16) = 2 beats
        int beats = (window_w + 15) / 16;
        stats_.total_burst_beats += beats;
        stats_.total_bytes_transferred += (beats * 16);

        for (int c = 0; c < window_w; c++) {
            int px = ref_x + c;
            if (px < 0) px = 0;
            if (px >= pic_width) px = pic_width - 1;

            uint32_t addr = slot_base_addr + plane_offset + py * pic_width + px;
            output_window[r][c] = ddr4_mem[addr];
        }
    }
}

// =====================================================================
// Hardened On-Chip Tile Cache Implementation (§6.5 Resolution)
// =====================================================================
McHardenedTileCache::McHardenedTileCache() {
    reset();
}

void McHardenedTileCache::reset() {
    std::memset(&stats_, 0, sizeof(stats_));
    cached_slot_base_ = 0xFFFFFFFF;
    cached_luma_x_ = -9999;
    cached_luma_y_ = -9999;
    cached_chroma_x_ = -9999;
    cached_chroma_y_ = -9999;
    luma_valid_ = false;
    chroma_valid_ = false;
    std::memset(luma_cache_, 0, sizeof(luma_cache_));
    std::memset(chroma_cache_, 0, sizeof(chroma_cache_));
}

void McHardenedTileCache::fetch_window(
    uint32_t slot_base_addr,
    int ref_x, int ref_y,
    int window_w, int window_h,
    bool is_chroma,
    const uint8_t* ddr4_mem,
    uint8_t output_window[64][64]
) {
    int pic_width = is_chroma ? 960 : 1920;
    int pic_height = is_chroma ? 544 : 1088;
    int tile_w = is_chroma ? 32 : 64;
    int tile_h = is_chroma ? 16 : 32;
    int margin = is_chroma ? 4 : 8;
    uint32_t plane_offset = is_chroma ? DPB_SUBPLANE_OFFSET_CB : DPB_SUBPLANE_OFFSET_Y;

    int& cached_x = is_chroma ? cached_chroma_x_ : cached_luma_x_;
    int& cached_y = is_chroma ? cached_chroma_y_ : cached_luma_y_;
    bool& is_valid = is_chroma ? chroma_valid_ : luma_valid_;

    // Check cache hit: window must be completely contained in cached tile
    bool in_cache = false;
    if (is_valid && slot_base_addr == cached_slot_base_) {
        if (ref_x >= (cached_x + margin) && (ref_x + window_w) <= (cached_x + tile_w) &&
            ref_y >= (cached_y + margin) && (ref_y + window_h) <= (cached_y + tile_h)) {
            in_cache = true;
        }
    }

    if (in_cache) {
        stats_.cache_hits++;
        for (int r = 0; r < window_h; r++) {
            int py = ref_y + r;
            if (py < 0) py = 0;
            if (py >= pic_height) py = pic_height - 1;
            int ty = py - cached_y;
            if (ty < 0) ty = 0; if (ty >= tile_h) ty = tile_h - 1;

            for (int c = 0; c < window_w; c++) {
                int px = ref_x + c;
                if (px < 0) px = 0;
                if (px >= pic_width) px = pic_width - 1;
                int tx = px - cached_x;
                if (tx < 0) tx = 0; if (tx >= tile_w) tx = tile_w - 1;

                if (!is_chroma) {
                    output_window[r][c] = luma_cache_[ty][tx];
                } else {
                    output_window[r][c] = chroma_cache_[ty][tx];
                }
            }
        }
        return;
    }

    // Cache Miss!
    stats_.cache_misses++;
    cached_slot_base_ = slot_base_addr;

    // Anchor tile so requested window is centered with margin
    cached_x = ref_x - margin;
    cached_y = ref_y - margin;

    // Aligned 128-byte AXI4 bursts (§6.5)
    // 32x32 luma = 1024 bytes = 8 bursts of 128B
    // 16x16 chroma = 256 bytes = 2 bursts of 128B
    int burst_len_beats = 8; // 8 beats * 16B = 128B
    int total_bytes = tile_w * tile_h;
    int num_bursts = total_bytes / 128;

    for (int b = 0; b < num_bursts; b++) {
        stats_.total_axi_transactions++;
        stats_.total_burst_beats += burst_len_beats;
        stats_.total_bytes_transferred += 128;
    }

    // Populate tile from DDR4
    for (int r = 0; r < tile_h; r++) {
        int py = cached_y + r;
        if (py < 0) py = 0;
        if (py >= pic_height) py = pic_height - 1;

        for (int c = 0; c < tile_w; c++) {
            int px = cached_x + c;
            if (px < 0) px = 0;
            if (px >= pic_width) px = pic_width - 1;

            uint32_t addr = slot_base_addr + plane_offset + py * pic_width + px;
            uint8_t val = ddr4_mem[addr];

            if (!is_chroma) {
                luma_cache_[r][c] = val;
            } else {
                chroma_cache_[r][c] = val;
            }
        }
    }
    is_valid = true;

    // Return requested window
    for (int r = 0; r < window_h; r++) {
        int py = ref_y + r;
        if (py < 0) py = 0;
        if (py >= pic_height) py = pic_height - 1;
        int ty = py - cached_y;
        if (ty < 0) ty = 0; if (ty >= tile_h) ty = tile_h - 1;

        for (int c = 0; c < window_w; c++) {
            int px = ref_x + c;
            if (px < 0) px = 0;
            if (px >= pic_width) px = pic_width - 1;
            int tx = px - cached_x;
            if (tx < 0) tx = 0; if (tx >= tile_w) tx = tile_w - 1;

            if (!is_chroma) {
                output_window[r][c] = luma_cache_[ty][tx];
            } else {
                output_window[r][c] = chroma_cache_[ty][tx];
            }
        }
    }
}
