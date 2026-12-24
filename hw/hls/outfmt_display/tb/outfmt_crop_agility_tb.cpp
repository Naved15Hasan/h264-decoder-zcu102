#include <iostream>
#include <vector>
#include <cassert>

#define _VSTR2(x) #x
#define _VSTR(x) _VSTR2(x)
#ifdef VERIF_ROOT
#define VERIF_PATH_ROOT _VSTR(VERIF_ROOT)
#else
#define VERIF_PATH_ROOT "../../../../verif"
#endif

#include "../../dpb_memsys/src/dpb_types.h"
#include "../src/outfmt_types.h"
#include "../src/outfmt_core.h"

// Helper to fill a dummy display stream with proper 1920x1088 framing
void fill_dummy_frame(hls::stream<DpbPixelBeat>& stream, int frame_num = 0, bool corrupt_sof = false, bool corrupt_eol = false) {
    for (int y = 0; y < CODED_FRAME_HEIGHT; y++) {
        for (int x = 0; x < CODED_FRAME_WIDTH; x++) {
            DpbPixelBeat beat;
            beat.pixel_y   = static_cast<uint8_t>((x + y) & 0xFF);
            beat.pixel_u   = 128;
            beat.pixel_v   = 128;
            beat.sof       = (y == 0 && x == 0);
            beat.eol       = (x == CODED_FRAME_WIDTH - 1);
            beat.eof       = (y == CODED_FRAME_HEIGHT - 1 && x == CODED_FRAME_WIDTH - 1);
            beat.frame_num = frame_num;
            beat.slot_id   = 0;

            if (corrupt_sof && y == 0 && x == 5) {
                beat.sof = true; // Illegal SOF perturbation
            }
            if (corrupt_eol && x == CODED_FRAME_WIDTH - 1) {
                beat.eol = false; // Missing EOL perturbation
            }

            stream.write(beat);
        }
    }
}

int main() {
    std::cout << "\n=======================================================\n";
    std::cout << "GATE C MODULE 13 ADVERSARIAL: CROP AGILITY & FAULT INJECTION\n";
    std::cout << "=======================================================\n";

    OutfmtEngine outfmt;
    hls::stream<DpbPixelBeat> display_stream("display_stream");
    hls::stream<DpbVsyncToken> vsync_stream("vsync_stream");
    hls::stream<AxiVideoBeat> video_out("video_out");
    hls::stream<OutfmtFaultReport> fault_out("fault_out");

    // -------------------------------------------------------------
    // Test 1: Full Raster (No Crop, 1920x1088)
    // -------------------------------------------------------------
    std::cout << "Test 1: SPS Cropping Disabled (Pass-Through 1920x1088 coded raster)\n";
    SpsCropConfig cfg_nocrop;
    cfg_nocrop.frame_cropping_flag = false;
    cfg_nocrop.crop_left_offset   = 0;
    cfg_nocrop.crop_right_offset  = 0;
    cfg_nocrop.crop_top_offset    = 0;
    cfg_nocrop.crop_bottom_offset = 0;

    fill_dummy_frame(display_stream, 0);
    outfmt.process_frame(display_stream, vsync_stream, cfg_nocrop, video_out, fault_out);

    assert(fault_out.empty());
    assert(video_out.size() == 1920 * 1088);
    int sof_cnt = 0, eol_cnt = 0;
    while (!video_out.empty()) {
        AxiVideoBeat b = video_out.read();
        if (b.tuser == 1) sof_cnt++;
        if (b.tlast == 1) eol_cnt++;
    }
    assert(sof_cnt == 1);
    assert(eol_cnt == 1088);
    std::cout << "  [PASS] 1920x1088 uncapped raster: 2,088,960 beats, 1 SOF, 1088 EOLs\n";

    // -------------------------------------------------------------
    // Test 2: Custom 720p Window Crop (1280x720)
    // Proves crop engine is NOT hardcoded to 8-line bottom crop!
    // -------------------------------------------------------------
    std::cout << "\nTest 2: Arbitrary 720p Window Crop (1280x720 within 1920x1088)\n";
    // Width: 1920 - (160 + 160)*2 = 1920 - 640 = 1280
    // Height: 1088 - (92 + 92)*2 = 1088 - 368 = 720
    SpsCropConfig cfg_720p;
    cfg_720p.frame_cropping_flag = true;
    cfg_720p.crop_left_offset   = 160;
    cfg_720p.crop_right_offset  = 160;
    cfg_720p.crop_top_offset    = 92;
    cfg_720p.crop_bottom_offset = 92;

    fill_dummy_frame(display_stream, 1);
    outfmt.process_frame(display_stream, vsync_stream, cfg_720p, video_out, fault_out);

    assert(fault_out.empty());
    assert(video_out.size() == 1280 * 720);
    sof_cnt = 0; eol_cnt = 0;
    while (!video_out.empty()) {
        AxiVideoBeat b = video_out.read();
        if (b.tuser == 1) sof_cnt++;
        if (b.tlast == 1) eol_cnt++;
    }
    assert(sof_cnt == 1);
    assert(eol_cnt == 720);
    std::cout << "  [PASS] Dynamic 720p crop: 921,600 beats, 1 SOF, 720 EOLs (PROVING DYNAMIC AGILITY!)\n";

    // -------------------------------------------------------------
    // Fault Injection Test 1: OUTFMT_FAULT_CROP_PARAM_INVALID (Code 1)
    // -------------------------------------------------------------
    std::cout << "\nFault Injection 1: Invalid Crop Parameters (Implying Negative Visible Area)\n";
    SpsCropConfig cfg_invalid;
    cfg_invalid.frame_cropping_flag = true;
    cfg_invalid.crop_left_offset   = 0;
    cfg_invalid.crop_right_offset  = 0;
    cfg_invalid.crop_top_offset    = 0;
    cfg_invalid.crop_bottom_offset = 600; // 600 * 2 = 1200 lines cropped > 1088!

    fill_dummy_frame(display_stream, 2);
    outfmt.process_frame(display_stream, vsync_stream, cfg_invalid, video_out, fault_out);

    assert(!fault_out.empty());
    OutfmtFaultReport rpt1 = fault_out.read();
    assert(rpt1.fault_code == OUTFMT_FAULT_CROP_PARAM_INVALID);
    assert(outfmt.get_last_fault_code() == OUTFMT_FAULT_CROP_PARAM_INVALID);
    while (!display_stream.empty()) display_stream.read(); // Clean up
    std::cout << "  [PASS] Accurately caught OUTFMT_FAULT_CROP_PARAM_INVALID (Code 1)\n";

    // -------------------------------------------------------------
    // Fault Injection Test 2: OUTFMT_FAULT_LINE_UNDERRUN (Code 2)
    // -------------------------------------------------------------
    std::cout << "\nFault Injection 2: Mid-Frame Line Underrun / Stream Starvation\n";
    SpsCropConfig cfg_1080p;
    cfg_1080p.frame_cropping_flag = true;
    cfg_1080p.crop_left_offset   = 0;
    cfg_1080p.crop_right_offset  = 0;
    cfg_1080p.crop_top_offset    = 0;
    cfg_1080p.crop_bottom_offset = 4; // 1080p

    // Feed only 100 pixels then starve stream
    for (int p = 0; p < 100; p++) {
        DpbPixelBeat beat = {100, 128, 128, (p == 0), false, false, 3, 0};
        display_stream.write(beat);
    }
    outfmt.process_frame(display_stream, vsync_stream, cfg_1080p, video_out, fault_out);

    assert(!fault_out.empty());
    OutfmtFaultReport rpt2 = fault_out.read();
    assert(rpt2.fault_code == OUTFMT_FAULT_LINE_UNDERRUN);
    assert(outfmt.get_last_fault_code() == OUTFMT_FAULT_LINE_UNDERRUN);
    while (!video_out.empty()) video_out.read();
    std::cout << "  [PASS] Accurately caught OUTFMT_FAULT_LINE_UNDERRUN (Code 2)\n";

    // -------------------------------------------------------------
    // Fault Injection Test 3: OUTFMT_FAULT_SOF_EOL_DESYNC (Code 3)
    // -------------------------------------------------------------
    std::cout << "\nFault Injection 3: SOF / EOL Framing Desynchronization\n";
    fill_dummy_frame(display_stream, 4, true, false); // Injected SOF perturbation
    outfmt.process_frame(display_stream, vsync_stream, cfg_1080p, video_out, fault_out);

    assert(!fault_out.empty());
    OutfmtFaultReport rpt3 = fault_out.read();
    assert(rpt3.fault_code == OUTFMT_FAULT_SOF_EOL_DESYNC);
    assert(outfmt.get_last_fault_code() == OUTFMT_FAULT_SOF_EOL_DESYNC);
    while (!video_out.empty()) video_out.read();
    std::cout << "  [PASS] Accurately caught OUTFMT_FAULT_SOF_EOL_DESYNC (Code 3)\n";

    std::cout << "\n=======================================================\n";
    std::cout << "ALL CROP AGILITY AND FAULT INJECTION TESTS PASSED!\n";
    std::cout << "=======================================================\n";
    return 0;
}
