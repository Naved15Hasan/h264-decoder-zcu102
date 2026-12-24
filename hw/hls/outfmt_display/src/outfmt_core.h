#ifndef OUTFMT_CORE_H
#define OUTFMT_CORE_H

#include <hls_stream.h>
#include "outfmt_types.h"

// =====================================================================
// SPS Cropping Calculation Utility (§7.1)
// =====================================================================
inline bool compute_active_crop_geometry(
    const SpsCropConfig& config,
    int& active_w,
    int& active_h,
    int& crop_l,
    int& crop_r,
    int& crop_t,
    int& crop_b
) {
    // For progressive YCbCr 4:2:0: CropUnitX = 2, CropUnitY = 2 per ITU-T H.264 §7.4.2.1.1
    const int CROP_UNIT_X = 2;
    const int CROP_UNIT_Y = 2;

    if (config.frame_cropping_flag) {
        crop_l = config.crop_left_offset * CROP_UNIT_X;
        crop_r = config.crop_right_offset * CROP_UNIT_X;
        crop_t = config.crop_top_offset * CROP_UNIT_Y;
        crop_b = config.crop_bottom_offset * CROP_UNIT_Y;
    } else {
        crop_l = 0;
        crop_r = 0;
        crop_t = 0;
        crop_b = 0;
    }

    active_w = CODED_FRAME_WIDTH - (crop_l + crop_r);
    active_h = CODED_FRAME_HEIGHT - (crop_t + crop_b);

    // Validity check (§7.6: OUTFMT_FAULT_CROP_PARAM_INVALID)
    if (active_w <= 0 || active_h <= 0 ||
        (crop_l + crop_r) >= CODED_FRAME_WIDTH ||
        (crop_t + crop_b) >= CODED_FRAME_HEIGHT) {
        return false;
    }
    return true;
}

// =====================================================================
// Output Formatter Display Engine Class (§7.1, §7.2, §7.3)
// =====================================================================
class OutfmtEngine {
public:
    OutfmtEngine();
    void reset();

    // Process a full coded frame from DPB Display-Read stream into cropped UG934 AXI4-Stream Video
    void process_frame(
        hls::stream<DpbPixelBeat>&      display_in,
        hls::stream<DpbVsyncToken>&     vsync_in,
        const SpsCropConfig&            crop_config,
        hls::stream<AxiVideoBeat>&      video_out,
        hls::stream<OutfmtFaultReport>& fault_out
    );

    // Handle graceful frame repeat on underrun (§7.2)
    void on_underrun_event();

    // Status queries
    uint32_t get_underrun_repeat_count() const { return underrun_repeat_count_; }
    uint32_t get_frames_displayed_count() const { return frames_displayed_count_; }
    uint32_t get_fault_count() const { return fault_count_; }
    OutfmtFaultCode get_last_fault_code() const { return last_fault_code_; }

private:
    uint32_t        underrun_repeat_count_;
    uint32_t        frames_displayed_count_;
    uint32_t        fault_count_;
    OutfmtFaultCode last_fault_code_;
};

// =====================================================================
// Synthesizable Top-Level Function Prototype for Vitis HLS
// =====================================================================
void outfmt_ip_top(
    hls::stream<DpbPixelBeat>&      display_in,
    hls::stream<DpbVsyncToken>&     vsync_in,
    const SpsCropConfig&            crop_config,
    hls::stream<AxiVideoBeat>&      video_out,
    hls::stream<OutfmtFaultReport>& fault_out,
    ap_uint<32>&                    underrun_repeat_count,
    ap_uint<32>&                    frames_displayed_count
);

#endif // OUTFMT_CORE_H
