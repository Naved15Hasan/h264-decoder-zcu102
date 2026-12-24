#include "dpb_engines.h"
#include "dpb_fsm.h"
#include <hls_stream.h>

// ---------------------------------------------------------
// Sub-task: Deblock Write-Back & FSM Coordinator
// ---------------------------------------------------------
void dpb_write_back_task(
    hls::stream<DeblockedMb>& deblock_stream,
    hls::stream<int>& new_display_slot_stream, // To display task
    hls::stream<int>& active_display_slot_stream, // From display task (ack)
    hls::burst_maxi<ap_uint<128>> m_axi_wb,
    uint32_t& out_ref_slot_base,
    DpbFaultCode& fault_out
) {
    static DpbSlotFsm fsm;
    static DpbWriteBackEngine wb_engine;
    static bool initialized = false;
    static bool write_active = false;
    if (!initialized) {
        fsm.reset();
        wb_engine.reset();
        initialized = true;
        write_active = false;
    }

    // Pull any display slot updates from display task
    int disp_slot;
    while (active_display_slot_stream.read_nb(disp_slot)) {
        fsm.set_active_display_slot(disp_slot);
    }

    out_ref_slot_base = fsm.get_ref_slot_base_addr();
    fault_out = DPB_FAULT_NONE;

    // F1 guard: if display claimed our queued write slot before MB 0, rotate to remaining free slot;
    // if mid-frame write already overlaps active display, report DPB_FAULT_SLOT_HAZARD.
    if (!write_active) {
        if (!fsm.reassign_write_slot_if_unsafe()) {
            fault_out = DPB_FAULT_SLOT_HAZARD;
        }
    } else if (!fsm.is_slot_safe_for_write(fsm.get_active_write_slot())) {
        fault_out = DPB_FAULT_SLOT_HAZARD;
    }

    // Process a single MB per invocation if available
    if (!deblock_stream.empty()) {
        DeblockedMb mb;
        deblock_stream.read(mb);
        write_active = !mb.is_last_mb;

        uint32_t write_base = fsm.get_write_slot_base_addr();
        wb_engine.write_macroblock(mb, write_base, m_axi_wb);

        if (mb.is_last_mb) {
            DpbFaultCode comp_fault = fsm.on_frame_deblock_completed(mb.frame_num, mb.frame_num == 0);
            if (comp_fault != DPB_FAULT_NONE) {
                fault_out = comp_fault;
            }
            // Notify display task of a new available frame
            if (!new_display_slot_stream.full()) {
                new_display_slot_stream.write(fsm.get_locked_ref_slot());
            }
        }
    }
}

// ---------------------------------------------------------
// Sub-task: Display Read
// ---------------------------------------------------------
void dpb_display_task(
    hls::stream<DpbVsyncToken>& vsync_stream,
    hls::stream<int>& new_display_slot_stream,
    hls::stream<int>& active_display_slot_stream,
    hls::stream<DpbPixelBeat>& display_stream,
    ap_uint<128>* m_axi_disp
) {
    static DpbDisplayReadEngine disp_engine;
    static int current_display_slot = -1;
    static int next_display_slot = -1;

    // Pull any new slots from WB task
    while (!new_display_slot_stream.empty()) {
        next_display_slot = new_display_slot_stream.read();
    }

    // Process VSYNC token
    if (!vsync_stream.empty()) {
        DpbVsyncToken vsync;
        vsync_stream.read(vsync);

        if (vsync.vsync_active) {
            if (next_display_slot != -1) {
                current_display_slot = next_display_slot;
                next_display_slot = -1; // consumed
            }

            if (current_display_slot != -1) {
                if (!active_display_slot_stream.full()) {
                    active_display_slot_stream.write(current_display_slot);
                }
                uint32_t base_addr = DPB_SLOT_BASE_ADDR[current_display_slot];
                disp_engine.scan_frame(base_addr, vsync.frame_num, current_display_slot, m_axi_disp, display_stream);
            }
        }
    }
}

// ---------------------------------------------------------
// Top-Level IP Wrapper
// ---------------------------------------------------------
void dpb_memsys_ip_top(
    hls::stream<DeblockedMb>& deblock_stream,
    hls::stream<DpbPixelBeat>& display_stream,
    hls::stream<DpbVsyncToken>& vsync_stream,
    hls::burst_maxi<ap_uint<128>> m_axi_wb,
    ap_uint<128>* m_axi_disp,
    uint32_t& out_ref_slot_base,
    DpbFaultCode& fault_out
) {
#pragma HLS INTERFACE axis port=deblock_stream
#pragma HLS INTERFACE axis port=display_stream
#pragma HLS INTERFACE axis port=vsync_stream
#pragma HLS INTERFACE m_axi port=m_axi_wb depth=4096 offset=direct bundle=gmem_wb max_write_burst_length=16 num_write_outstanding=16
#pragma HLS INTERFACE m_axi port=m_axi_disp depth=4096 offset=direct bundle=gmem_disp max_read_burst_length=16 num_read_outstanding=16
#pragma HLS INTERFACE ap_none port=out_ref_slot_base
#pragma HLS INTERFACE ap_none port=fault_out
// In real hardware, `ap_ctrl_none` (free-running continuously-clocked multi-master) is the 
// architecturally correct protocol for this block, because `dpb_write_back_task` accepts streaming 
// MBs while `dpb_display_task` continuously streams out video raster lines. They run as independent 
// concurrent streaming processes without an external start/done handshake controller.
// Outer cosim harness (axi_cosim_top.cpp) retains ap_ctrl_hs solely for bounded Vitis HLS cosimulation boundaries.
#pragma HLS INTERFACE mode=ap_ctrl_none port=return

#pragma HLS DATAFLOW

    static hls::stream<int> new_display_slot_stream("new_disp_slot");
#pragma HLS STREAM variable=new_display_slot_stream depth=4
    static hls::stream<int> active_display_slot_stream("act_disp_slot");
#pragma HLS STREAM variable=active_display_slot_stream depth=4

    dpb_write_back_task(deblock_stream, new_display_slot_stream, active_display_slot_stream, m_axi_wb, out_ref_slot_base, fault_out);
    
    dpb_display_task(vsync_stream, new_display_slot_stream, active_display_slot_stream, display_stream, m_axi_disp);
}
