#ifndef DPB_ENGINES_H
#define DPB_ENGINES_H

#include "dpb_types.h"
#include <hls_stream.h>
#include <hls_burst_maxi.h>

static const int DPB_WB_STRIP_MBS = 12; // 120 / 12 = 10 strips/row; <= max_write_burst_length=16

// =====================================================================
// Deblock Write-Back Engine
// =====================================================================
class DpbWriteBackEngine {
public:
    DpbWriteBackEngine();
    void reset();

    // Write one macroblock into planar DDR4 memory (strip-buffered multi-beat bursts)
    void write_macroblock(
        const DeblockedMb& mb,
        uint32_t slot_base_addr,
        hls::burst_maxi<ap_uint<128>>& ddr4_mem
    );

#ifndef __SYNTHESIS__
    void write_macroblock(
        const DeblockedMb& mb,
        uint32_t slot_base_addr,
        ap_uint<128>* ddr4_mem
    );
#endif

    uint64_t get_total_bytes_written() const { return bytes_written_; }
    uint64_t get_total_axi_bursts() const    { return axi_bursts_; }

private:
    void flush_strip(hls::burst_maxi<ap_uint<128>>& ddr4_mem);

    uint64_t     bytes_written_;
    uint64_t     axi_bursts_;
    ap_uint<128> luma_buf_[16][DPB_WB_STRIP_MBS];
    ap_uint<128> cb_buf_[8][DPB_WB_STRIP_MBS / 2];
    ap_uint<128> cr_buf_[8][DPB_WB_STRIP_MBS / 2];
    uint8_t      buf_cnt_;
    uint8_t      buf_my_;
    uint8_t      buf_start_mx_;
    bool         buf_odd_start_;
    uint32_t     buf_slot_base_;
};

// =====================================================================
// Display-Read Engine
// =====================================================================
class DpbDisplayReadEngine {
public:
    DpbDisplayReadEngine();
    void reset();

    // Read full 1088p frame in raster order and push to display stream
    void scan_frame(
        uint32_t slot_base_addr,
        uint32_t frame_num,
        uint8_t slot_id,
        const ap_uint<128>* ddr4_mem,
        hls::stream<DpbPixelBeat>& display_stream
    );

    uint64_t get_total_pixels_scanned() const { return pixels_scanned_; }

private:
    uint64_t pixels_scanned_;
};

// =====================================================================
// 3x1 SmartConnect Crossbar Arbiter (§6.4)
// Priority: Display-Read > MC-Read > Deblock Write-Back
// =====================================================================
enum ArbiterMaster {
    ARB_MASTER_NONE         = 0,
    ARB_MASTER_DISPLAY_READ = 1, // Highest Priority
    ARB_MASTER_MC_READ      = 2, // Medium Priority
    ARB_MASTER_DEBLOCK_WB   = 3  // Lowest Priority
};

class SmartConnect3x1Arbiter {
public:
    SmartConnect3x1Arbiter();
    void reset();

    // Request grant given active request flags
    ArbiterMaster arbitrate(bool req_display, bool req_mc, bool req_deblock);

    uint64_t get_grants_display() const { return grants_display_; }
    uint64_t get_grants_mc() const      { return grants_mc_; }
    uint64_t get_grants_deblock() const { return grants_deblock_; }

private:
    uint64_t grants_display_;
    uint64_t grants_mc_;
    uint64_t grants_deblock_;
};

#endif // DPB_ENGINES_H
