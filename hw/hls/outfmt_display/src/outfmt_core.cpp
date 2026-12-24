#include "outfmt_core.h"

// =====================================================================
// OutfmtEngine Constructor & Reset
// =====================================================================
OutfmtEngine::OutfmtEngine() {
    reset();
}

void OutfmtEngine::reset() {
    underrun_repeat_count_  = 0;
    frames_displayed_count_ = 0;
    fault_count_            = 0;
    last_fault_code_        = OUTFMT_FAULT_NONE;
}

void OutfmtEngine::on_underrun_event() {
    underrun_repeat_count_++;
}

// =====================================================================
// OutfmtEngine::process_frame
// =====================================================================
void OutfmtEngine::process_frame(
    hls::stream<DpbPixelBeat>&      display_in,
    hls::stream<DpbVsyncToken>&     vsync_in,
    const SpsCropConfig&            crop_config,
    hls::stream<AxiVideoBeat>&      video_out,
    hls::stream<OutfmtFaultReport>& fault_out
) {
    // 1. Inspect VSYNC / Frame-Repeat status (§7.2)
    if (!vsync_in.empty()) {
        DpbVsyncToken token = vsync_in.read();
        if (token.frame_repeat) {
            on_underrun_event();
        }
    }

    // 2. Derive active crop parameters (§7.1)
    int active_w = 0, active_h = 0;
    int crop_l = 0, crop_r = 0, crop_t = 0, crop_b = 0;
    bool crop_valid = compute_active_crop_geometry(
        crop_config, active_w, active_h, crop_l, crop_r, crop_t, crop_b
    );

    if (!crop_valid) {
        last_fault_code_ = OUTFMT_FAULT_CROP_PARAM_INVALID;
        fault_count_++;
        OutfmtFaultReport rpt;
        rpt.frame_num  = 0;
        rpt.fault_code = OUTFMT_FAULT_CROP_PARAM_INVALID;
        fault_out.write(rpt);
        return;
    }

    // 3. Raster scan processing across 1920x1088 coded raster
    uint32_t current_frame = 0;
    bool has_desync_fault = false;

    CROP_ROW_LOOP:
    for (int y = 0; y < CODED_FRAME_HEIGHT; y++) {
        CROP_COL_LOOP:
        for (int x = 0; x < CODED_FRAME_WIDTH; x++) {
            if (display_in.empty()) {
                // Input starved unexpectedly during active frame scan (§7.6)
                last_fault_code_ = OUTFMT_FAULT_LINE_UNDERRUN;
                fault_count_++;
                OutfmtFaultReport rpt;
                rpt.frame_num  = current_frame;
                rpt.fault_code = OUTFMT_FAULT_LINE_UNDERRUN;
                fault_out.write(rpt);
                return;
            }

            DpbPixelBeat beat = display_in.read();
            current_frame = beat.frame_num;

            // SOF / EOL Framing integrity check (§7.6)
            bool expected_sof = (y == 0 && x == 0);
            bool expected_eol = (x == CODED_FRAME_WIDTH - 1);
            if ((beat.sof != expected_sof || beat.eol != expected_eol) && !has_desync_fault) {
                last_fault_code_ = OUTFMT_FAULT_SOF_EOL_DESYNC;
                fault_count_++;
                OutfmtFaultReport rpt;
                rpt.frame_num  = current_frame;
                rpt.fault_code = OUTFMT_FAULT_SOF_EOL_DESYNC;
                fault_out.write(rpt);
                has_desync_fault = true;
            }

            // Cropping window discrimination
            bool in_crop_x = (x >= crop_l && x < CODED_FRAME_WIDTH - crop_r);
            bool in_crop_y = (y >= crop_t && y < CODED_FRAME_HEIGHT - crop_b);

            if (in_crop_x && in_crop_y) {
                int out_x = x - crop_l;
                int out_y = y - crop_t;

                AxiVideoBeat vbeat;
                vbeat.tdata.range(7, 0)   = beat.pixel_y;
                vbeat.tdata.range(15, 8)  = beat.pixel_u;
                vbeat.tdata.range(23, 16) = beat.pixel_v;
                vbeat.tuser = (out_x == 0 && out_y == 0) ? 1 : 0; // SOF on active pixel (0,0)
                vbeat.tlast = (out_x == active_w - 1) ? 1 : 0;    // EOL on final column
                vbeat.tkeep = 0x7;
                vbeat.tstrb = 0x7;

                video_out.write(vbeat);
            }
        }
    }

    frames_displayed_count_++;
}

// =====================================================================
// Synthesizable Top-Level Function for Vitis HLS
// =====================================================================
void outfmt_ip_top(
    hls::stream<DpbPixelBeat>&      display_in,
    hls::stream<DpbVsyncToken>&     vsync_in,
    const SpsCropConfig&            crop_config,
    hls::stream<AxiVideoBeat>&      video_out,
    hls::stream<OutfmtFaultReport>& fault_out,
    ap_uint<32>&                    underrun_repeat_count,
    ap_uint<32>&                    frames_displayed_count
) {
#pragma HLS INTERFACE axis port=display_in
#pragma HLS INTERFACE axis port=vsync_in
#pragma HLS INTERFACE axis port=video_out
#pragma HLS INTERFACE axis port=fault_out
#pragma HLS INTERFACE s_axilite port=crop_config bundle=control
#pragma HLS INTERFACE s_axilite port=underrun_repeat_count bundle=control
#pragma HLS INTERFACE s_axilite port=frames_displayed_count bundle=control
#pragma HLS INTERFACE s_axilite port=return bundle=control

    static uint32_t repeat_count_reg  = 0;
    static uint32_t displayed_count_reg = 0;

    // Check VSYNC token
    if (!vsync_in.empty()) {
#pragma HLS PIPELINE II=1
        DpbVsyncToken token = vsync_in.read();
        if (token.frame_repeat) {
            repeat_count_reg++;
        }
    }

    int active_w = 0, active_h = 0;
    int crop_l = 0, crop_r = 0, crop_t = 0, crop_b = 0;
    bool crop_valid = compute_active_crop_geometry(
        crop_config, active_w, active_h, crop_l, crop_r, crop_t, crop_b
    );

    if (!crop_valid) {
        OutfmtFaultReport rpt;
        rpt.frame_num  = 0;
        rpt.fault_code = OUTFMT_FAULT_CROP_PARAM_INVALID;
        fault_out.write(rpt);
        underrun_repeat_count  = repeat_count_reg;
        frames_displayed_count = displayed_count_reg;
        return;
    }

    bool has_desync_fault = false;

    if (display_in.empty()) {
        // Idle poll before a frame arrives: return cleanly without raising a spurious underrun fault
        underrun_repeat_count  = repeat_count_reg;
        frames_displayed_count = displayed_count_reg;
        return;
    }

    // F6: Resynchronize to first beat.sof == 1 before emitting AXI4-Stream video framing
    DpbPixelBeat first_beat = display_in.read();
    if (!first_beat.sof) {
        OutfmtFaultReport rpt;
        rpt.frame_num  = first_beat.frame_num;
        rpt.fault_code = OUTFMT_FAULT_SOF_EOL_DESYNC;
        fault_out.write(rpt);
        has_desync_fault = true;
    SOF_RESYNC_LOOP:
        while (!first_beat.sof) {
#pragma HLS PIPELINE II=1
#pragma HLS LOOP_TRIPCOUNT min=1 max=2088960
            if (display_in.empty()) {
                underrun_repeat_count  = repeat_count_reg;
                frames_displayed_count = displayed_count_reg;
                return;
            }
            first_beat = display_in.read();
        }
    }

    PIXEL_LOOP:
    for (int y = 0; y < CODED_FRAME_HEIGHT; y++) {
        for (int x = 0; x < CODED_FRAME_WIDTH; x++) {
#pragma HLS PIPELINE II=1
            DpbPixelBeat beat = (y == 0 && x == 0) ? first_beat : display_in.read();

            bool expected_sof = (y == 0 && x == 0);
            bool expected_eol = (x == CODED_FRAME_WIDTH - 1);
            if ((beat.sof != expected_sof || beat.eol != expected_eol) && !has_desync_fault) {
                OutfmtFaultReport rpt;
                rpt.frame_num  = beat.frame_num;
                rpt.fault_code = OUTFMT_FAULT_SOF_EOL_DESYNC;
                fault_out.write(rpt);
                has_desync_fault = true;
            }

            bool in_crop_x = (x >= crop_l && x < CODED_FRAME_WIDTH - crop_r);
            bool in_crop_y = (y >= crop_t && y < CODED_FRAME_HEIGHT - crop_b);

            if (in_crop_x && in_crop_y) {
                int out_x = x - crop_l;
                int out_y = y - crop_t;

                AxiVideoBeat vbeat;
                vbeat.tdata.range(7, 0)   = beat.pixel_y;
                vbeat.tdata.range(15, 8)  = beat.pixel_u;
                vbeat.tdata.range(23, 16) = beat.pixel_v;
                vbeat.tuser = (out_x == 0 && out_y == 0) ? 1 : 0;
                vbeat.tlast = (out_x == active_w - 1) ? 1 : 0;
                vbeat.tkeep = 0x7;
                vbeat.tstrb = 0x7;

                video_out.write(vbeat);
            }
        }
    }

    displayed_count_reg++;
    underrun_repeat_count  = repeat_count_reg;
    frames_displayed_count = displayed_count_reg;
}
