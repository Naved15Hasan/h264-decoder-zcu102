#include "dpb_engines.h"
#include <cstring>

// =====================================================================
// Deblock Write-Back Engine
// =====================================================================
DpbWriteBackEngine::DpbWriteBackEngine() {
    reset();
}

void DpbWriteBackEngine::reset() {
    bytes_written_ = 0;
    axi_bursts_ = 0;
    buf_cnt_ = 0;
    buf_my_ = 0;
    buf_start_mx_ = 0;
    buf_odd_start_ = false;
    buf_slot_base_ = 0;
}

void DpbWriteBackEngine::flush_strip(hls::burst_maxi<ap_uint<128>>& ddr4_mem) {
#pragma HLS INLINE off
    if (buf_cnt_ == 0) {
        return;
    }

    uint32_t cnt = (uint32_t)buf_cnt_;
    bool odd_start = buf_odd_start_;
    uint32_t total_c_halfmbs = cnt + (odd_start ? 1U : 0U);
    uint32_t cb_beats = (total_c_halfmbs + 1U) >> 1;
    bool odd_end = ((total_c_halfmbs & 1U) != 0U);
    ap_uint<10> slot_hi = ap_uint<10>(buf_slot_base_ >> 22);

    // Phase 1: Luma plane — up to 16 rows x 12 beats (AWLEN=11) with all 16 AWs pipelined
    ap_uint<18> y_row_base_words = ap_uint<18>(((uint32_t)buf_my_ * 16U * 120U) + (uint32_t)buf_start_mx_);

FLUSH_Y_ROWS:
    for (int r = 0; r < 16; r++) {
        ap_uint<18> y_off18 = y_row_base_words + ap_uint<18>((uint32_t)r * 120U);
        ap_uint<28> idx = (slot_hi, y_off18);
        ddr4_mem.write_request(idx, cnt);
    FLUSH_Y_BEATS:
        for (int k = 0; k < (int)cnt; k++) {
#pragma HLS PIPELINE II=1
#pragma HLS LOOP_TRIPCOUNT min=1 max=12
            ddr4_mem.write(luma_buf_[r][k]);
        }
        axi_bursts_++;
    }
FLUSH_Y_RESP:
    for (int r = 0; r < 16; r++) {
#pragma HLS PIPELINE II=1
        ddr4_mem.write_response();
    }

    // Phase 2: Chroma Cb + Cr planes — even-aligned 16B word base + per-halfword strobes
    ap_uint<18> c_even_mb_pair = ap_uint<18>((uint32_t)(buf_start_mx_ >> 1));
    ap_uint<18> cb_row_base_words = ap_uint<18>(DPB_SUBPLANE_OFFSET_CB >> 4)
                                  + ap_uint<18>((uint32_t)buf_my_ * 8U * 60U)
                                  + c_even_mb_pair;
    ap_uint<18> cr_row_base_words = ap_uint<18>(DPB_SUBPLANE_OFFSET_CR >> 4)
                                  + ap_uint<18>((uint32_t)buf_my_ * 8U * 60U)
                                  + c_even_mb_pair;

FLUSH_CB_ROWS:
    for (int r = 0; r < 8; r++) {
        ap_uint<18> cb_off18 = cb_row_base_words + ap_uint<18>((uint32_t)r * 60U);
        ap_uint<28> idx = (slot_hi, cb_off18);
        ddr4_mem.write_request(idx, cb_beats);
    FLUSH_CB_BEATS:
        for (int k = 0; k < (int)cb_beats; k++) {
#pragma HLS PIPELINE II=1
#pragma HLS LOOP_TRIPCOUNT min=1 max=6
            bool lo_en = !(odd_start && k == 0);
            bool hi_en = !(odd_end && k == (int)cb_beats - 1);
            ap_uint<16> ustrb = (hi_en ? ap_uint<16>(0xFF00U) : ap_uint<16>(0U))
                              | (lo_en ? ap_uint<16>(0x00FFU) : ap_uint<16>(0U));
            ddr4_mem.write(cb_buf_[r][k], (ap_int<16>)ustrb);
        }
        axi_bursts_++;
    }
FLUSH_CR_ROWS:
    for (int r = 0; r < 8; r++) {
        ap_uint<18> cr_off18 = cr_row_base_words + ap_uint<18>((uint32_t)r * 60U);
        ap_uint<28> idx = (slot_hi, cr_off18);
        ddr4_mem.write_request(idx, cb_beats);
    FLUSH_CR_BEATS:
        for (int k = 0; k < (int)cb_beats; k++) {
#pragma HLS PIPELINE II=1
#pragma HLS LOOP_TRIPCOUNT min=1 max=6
            bool lo_en = !(odd_start && k == 0);
            bool hi_en = !(odd_end && k == (int)cb_beats - 1);
            ap_uint<16> ustrb = (hi_en ? ap_uint<16>(0xFF00U) : ap_uint<16>(0U))
                              | (lo_en ? ap_uint<16>(0x00FFU) : ap_uint<16>(0U));
            ddr4_mem.write(cr_buf_[r][k], (ap_int<16>)ustrb);
        }
        axi_bursts_++;
    }
FLUSH_CHROMA_RESP:
    for (int r = 0; r < 16; r++) {
#pragma HLS PIPELINE II=1
        ddr4_mem.write_response();
    }

    buf_cnt_ = 0;
    buf_odd_start_ = false;
}

void DpbWriteBackEngine::write_macroblock(
    const DeblockedMb& mb,
    uint32_t slot_base_addr,
    hls::burst_maxi<ap_uint<128>>& ddr4_mem
) {
#pragma HLS BIND_STORAGE variable=luma_buf_ type=ram_2p impl=bram
#pragma HLS BIND_STORAGE variable=cb_buf_ type=ram_2p impl=lutram
#pragma HLS BIND_STORAGE variable=cr_buf_ type=ram_2p impl=lutram

    uint8_t mx = mb.mb_x;
    uint8_t my = mb.mb_y;

    if (buf_cnt_ > 0 &&
        (my != buf_my_ || mx != (uint8_t)(buf_start_mx_ + buf_cnt_) || slot_base_addr != buf_slot_base_)) {
        flush_strip(ddr4_mem);
    }

    if (buf_cnt_ == 0) {
        buf_my_ = my;
        buf_start_mx_ = mx;
        buf_odd_start_ = ((mx & 1U) != 0U);
        buf_slot_base_ = slot_base_addr;
    }

    uint8_t slot = buf_cnt_;
    uint8_t c_eff_slot = slot + (buf_odd_start_ ? 1 : 0);
    uint8_t c_slot = c_eff_slot >> 1;
    bool c_upper = ((c_eff_slot & 1) != 0);

    // Buffer 16 luma rows (16 bytes each -> 1 ap_uint<128> beat)
BUF_LUMA_ROWS:
    for (int r = 0; r < 16; r++) {
#pragma HLS PIPELINE II=1
        ap_uint<128> beat = 0;
        for (int i = 0; i < 16; i++) {
#pragma HLS UNROLL
            beat((i * 8) + 7, i * 8) = mb.pixel_y[r][i];
        }
        luma_buf_[r][slot] = beat;
    }

    // Buffer 8 chroma rows (pack even+odd MBs into 128-bit beat)
BUF_CHROMA_ROWS:
    for (int r = 0; r < 8; r++) {
#pragma HLS PIPELINE II=1
        ap_uint<64> cb64 = 0;
        ap_uint<64> cr64 = 0;
        for (int i = 0; i < 8; i++) {
#pragma HLS UNROLL
            cb64((i * 8) + 7, i * 8) = mb.pixel_u[r][i];
            cr64((i * 8) + 7, i * 8) = mb.pixel_v[r][i];
        }
        if (!c_upper) {
            ap_uint<128> beat_cb = 0;
            ap_uint<128> beat_cr = 0;
            beat_cb(63, 0) = cb64;
            beat_cr(63, 0) = cr64;
            cb_buf_[r][c_slot] = beat_cb;
            cr_buf_[r][c_slot] = beat_cr;
        } else {
            ap_uint<128> beat_cb = cb_buf_[r][c_slot];
            ap_uint<128> beat_cr = cr_buf_[r][c_slot];
            beat_cb(127, 64) = cb64;
            beat_cr(127, 64) = cr64;
            cb_buf_[r][c_slot] = beat_cb;
            cr_buf_[r][c_slot] = beat_cr;
        }
    }

    buf_cnt_++;
    bytes_written_ += 384;

    if ((buf_cnt_ + (buf_odd_start_ ? 1 : 0)) >= DPB_WB_STRIP_MBS || mb.is_last_mb) {
        flush_strip(ddr4_mem);
    }
}

#ifndef __SYNTHESIS__
void DpbWriteBackEngine::write_macroblock(
    const DeblockedMb& mb,
    uint32_t slot_base_addr,
    ap_uint<128>* ddr4_mem
) {
    hls::burst_maxi<ap_uint<128>> bm(ddr4_mem);
    write_macroblock(mb, slot_base_addr, bm);
}
#endif

// =====================================================================
// Display-Read Engine
// =====================================================================
DpbDisplayReadEngine::DpbDisplayReadEngine() {
    reset();
}

void DpbDisplayReadEngine::reset() {
    pixels_scanned_ = 0;
}

void DpbDisplayReadEngine::scan_frame(
    uint32_t slot_base_addr,
    uint32_t frame_num,
    uint8_t slot_id,
    const ap_uint<128>* ddr4_mem,
    hls::stream<DpbPixelBeat>& display_stream
) {
    ap_uint<128> row_y[120];
    ap_uint<128> row_cb[60];
    ap_uint<128> row_cr[60];
#pragma HLS BIND_STORAGE variable=row_y  type=ram_1p impl=bram
#pragma HLS BIND_STORAGE variable=row_cb type=ram_1p impl=bram
#pragma HLS BIND_STORAGE variable=row_cr type=ram_1p impl=bram

    // 1088 lines x 1920 pixels: row-burst DDR4 reads + II=1 pixel scanout.
    // Chroma lines are 4:2:0 subsampled and reused across even/odd luma row pairs.
    // Explicit unsigned (slot_hi, offset18) concatenation avoids Vivado 22-bit signed constant wrap on Cr (0x27D800).
    ap_uint<10> disp_slot_hi = ap_uint<10>(slot_base_addr >> 22);
    for (int y = 0; y < 1088; y++) {
        ap_uint<18> y_off18 = ap_uint<18>((uint32_t)y * 120U);
        ap_uint<28> y_base_idx = (disp_slot_hi, y_off18);
        READ_Y_ROW:
        for (int k = 0; k < 120; k++) {
#pragma HLS PIPELINE II=1
            row_y[k] = ddr4_mem[y_base_idx + (ap_uint<28>)k];
        }

        if ((y & 1) == 0) {
            uint32_t uv_y = (uint32_t)(y >> 1);
            ap_uint<18> uv_off18 = ap_uint<18>(uv_y * 60U);
            ap_uint<18> cb_off18 = ap_uint<18>(DPB_SUBPLANE_OFFSET_CB >> 4) + uv_off18;
            ap_uint<18> cr_off18 = ap_uint<18>(DPB_SUBPLANE_OFFSET_CR >> 4) + uv_off18;
            ap_uint<28> cb_base_idx = (disp_slot_hi, cb_off18);
            ap_uint<28> cr_base_idx = (disp_slot_hi, cr_off18);

            READ_CB_ROW:
            for (int k = 0; k < 60; k++) {
#pragma HLS PIPELINE II=1
                row_cb[k] = ddr4_mem[cb_base_idx + (ap_uint<28>)k];
            }
            READ_CR_ROW:
            for (int k = 0; k < 60; k++) {
#pragma HLS PIPELINE II=1
                row_cr[k] = ddr4_mem[cr_base_idx + (ap_uint<28>)k];
            }
        }

        STREAM_ROW:
        for (int px = 0; px < 1920; px++) {
#pragma HLS PIPELINE II=1
            ap_uint<128> beat_y  = row_y[px >> 4];
            ap_uint<128> beat_cb = row_cb[px >> 5];
            ap_uint<128> beat_cr = row_cr[px >> 5];

            int y_off  = px & 15;
            int uv_off = (px >> 1) & 15;

            DpbPixelBeat beat;
            beat.pixel_y   = beat_y((y_off * 8) + 7, y_off * 8);
            beat.pixel_u   = beat_cb((uv_off * 8) + 7, uv_off * 8);
            beat.pixel_v   = beat_cr((uv_off * 8) + 7, uv_off * 8);
            beat.sof       = (y == 0 && px == 0);
            beat.eol       = (px == 1919);
            beat.eof       = (y == 1087 && px == 1919);
            beat.frame_num = frame_num;
            beat.slot_id   = slot_id;

            display_stream.write(beat);
            pixels_scanned_++;
        }
    }
}

// =====================================================================
// 3x1 SmartConnect Crossbar Arbiter
// =====================================================================
SmartConnect3x1Arbiter::SmartConnect3x1Arbiter() {
    reset();
}

void SmartConnect3x1Arbiter::reset() {
    grants_display_ = 0;
    grants_mc_ = 0;
    grants_deblock_ = 0;
}

ArbiterMaster SmartConnect3x1Arbiter::arbitrate(bool req_display, bool req_mc, bool req_deblock) {
    // Strict priority: Display-Read > MC-Read > Deblock Write-Back (§6.4)
    if (req_display) {
        grants_display_++;
        return ARB_MASTER_DISPLAY_READ;
    }
    if (req_mc) {
        grants_mc_++;
        return ARB_MASTER_MC_READ;
    }
    if (req_deblock) {
        grants_deblock_++;
        return ARB_MASTER_DEBLOCK_WB;
    }
    return ARB_MASTER_NONE;
}
