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
#include "../../dpb_memsys/src/dpb_fsm.h"
#include "../../dpb_memsys/src/dpb_engines.h"
#include "../src/outfmt_types.h"
#include "../src/outfmt_core.h"

int main() {
    std::cout << "\n=======================================================\n";
    std::cout << "GATE C MODULE 13 ADVERSARIAL VERIFICATION: UNDERRUN & FRAME-REPEAT\n";
    std::cout << "=======================================================\n";

    // 1. Setup simulated memory and DPB subsystem
    std::vector<uint8_t> ddr4_mem(16 * 1024 * 1024, 0x5A); // Test pattern
    DpbSlotFsm fsm;
    DpbDisplayReadEngine disp_engine;
    OutfmtEngine outfmt;

    SpsCropConfig crop_config;
    crop_config.frame_cropping_flag = true;
    crop_config.crop_left_offset   = 0;
    crop_config.crop_right_offset  = 0;
    crop_config.crop_top_offset    = 0;
    crop_config.crop_bottom_offset = 4; // 1088 -> 1080 lines

    hls::stream<DpbPixelBeat> display_stream("display_stream");
    hls::stream<DpbVsyncToken> vsync_stream("vsync_stream");
    hls::stream<AxiVideoBeat> video_out("video_out");
    hls::stream<OutfmtFaultReport> fault_out("fault_out");

    // -------------------------------------------------------------
    // Cycle 1: Frame 0 Nominal Decode & Scan-Out
    // -------------------------------------------------------------
    std::cout << "Cycle 1: Frame 0 Nominal Decode Completed -> Normal Scan-Out\n";
    fsm.on_frame_deblock_completed(0, true); // Frame 0 completes
    bool repeat = false;
    fsm.on_vsync_boundary(repeat);
    assert(!repeat);
    assert(fsm.get_active_display_slot() == 0);

    DpbVsyncToken token0 = {0, 0, true, false};
    vsync_stream.write(token0);
    disp_engine.scan_frame(0, 0, 0, ddr4_mem.data(), display_stream);
    outfmt.process_frame(display_stream, vsync_stream, crop_config, video_out, fault_out);

    assert(video_out.size() == 1920 * 1080);
    assert(fault_out.empty());
    assert(outfmt.get_underrun_repeat_count() == 0);
    assert(outfmt.get_frames_displayed_count() == 1);
    while (!video_out.empty()) video_out.read();
    std::cout << "  [PASS] Frame 0 displayed successfully. Repeat count = 0\n";

    // -------------------------------------------------------------
    // Cycle 2: Injected Underrun #1 (Decode Stalled) -> Graceful Repeat
    // -------------------------------------------------------------
    std::cout << "\nCycle 2: Injected Underrun #1 (Decoder stalled, Frame 1 not ready at VSYNC)\n";
    // Decoder did NOT call on_frame_deblock_completed
    fsm.on_vsync_boundary(repeat);
    assert(repeat); // Graceful repeat triggered!
    std::cout << "  DpbSlotFsm asserted repeat = true\n";

    DpbVsyncToken token1 = {0, 0, true, true}; // frame_repeat = true
    vsync_stream.write(token1);
    // Display read engine re-scans previous valid buffer (Slot 0)
    disp_engine.scan_frame(0, 0, 0, ddr4_mem.data(), display_stream);
    outfmt.process_frame(display_stream, vsync_stream, crop_config, video_out, fault_out);

    assert(video_out.size() == 1920 * 1080); // Exact full frame emitted
    assert(fault_out.empty());
    assert(outfmt.get_underrun_repeat_count() == 1); // Counter incremented!
    assert(outfmt.get_frames_displayed_count() == 2);
    while (!video_out.empty()) video_out.read();
    std::cout << "  [PASS] Graceful Frame Repeat #1 executed: Zero tearing, exact 1920x1080 beats, repeat_count = 1\n";

    // -------------------------------------------------------------
    // Cycle 3: Injected Underrun #2 (Second Consecutive Stall)
    // -------------------------------------------------------------
    std::cout << "\nCycle 3: Injected Underrun #2 (Second consecutive decode stall)\n";
    fsm.on_vsync_boundary(repeat);
    assert(repeat);

    DpbVsyncToken token2 = {0, 0, true, true};
    vsync_stream.write(token2);
    disp_engine.scan_frame(0, 0, 0, ddr4_mem.data(), display_stream);
    outfmt.process_frame(display_stream, vsync_stream, crop_config, video_out, fault_out);

    assert(video_out.size() == 1920 * 1080);
    assert(fault_out.empty());
    assert(outfmt.get_underrun_repeat_count() == 2); // Counter incremented to 2!
    assert(outfmt.get_frames_displayed_count() == 3);
    while (!video_out.empty()) video_out.read();
    std::cout << "  [PASS] Graceful Frame Repeat #2 executed: Zero tearing, repeat_count = 2\n";

    // -------------------------------------------------------------
    // Cycle 4: Frame 1 Decode Finally Finishes -> Normal Recovery
    // -------------------------------------------------------------
    std::cout << "\nCycle 4: Decoder recovers, Frame 1 finishes -> Normal Display Resume\n";
    fsm.on_frame_deblock_completed(1, false);
    fsm.on_vsync_boundary(repeat);
    assert(!repeat); // Recovered!

    DpbVsyncToken token3 = {1, static_cast<uint8_t>(fsm.get_active_display_slot()), true, false};
    vsync_stream.write(token3);
    disp_engine.scan_frame(fsm.get_display_slot_base_addr(), 1, token3.slot_id, ddr4_mem.data(), display_stream);
    outfmt.process_frame(display_stream, vsync_stream, crop_config, video_out, fault_out);

    assert(video_out.size() == 1920 * 1080);
    assert(fault_out.empty());
    assert(outfmt.get_underrun_repeat_count() == 2); // Repeat count frozen at 2
    assert(outfmt.get_frames_displayed_count() == 4);
    while (!video_out.empty()) video_out.read();
    std::cout << "  [PASS] Normal playback resumed. Diagnostic counter verified at 2.\n";

    std::cout << "\n=======================================================\n";
    std::cout << "ALL UNDERRUN & FRAME-REPEAT TESTS PASSED!\n";
    std::cout << "=======================================================\n";
    return 0;
}
