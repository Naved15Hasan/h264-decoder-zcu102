#include <iostream>
#include <cassert>
#include "../src/dpb_fsm.h"

int main() {
    std::cout << "\n=======================================================\n";
    std::cout << "GATE B VERIFICATION: DPB TRIPLE-BUFFER SLOT ROTATION FSM\n";
    std::cout << "=======================================================\n";

    DpbSlotFsm fsm;

    // -------------------------------------------------------------
    // Test 1: Cold Start / IDR Initialization
    // -------------------------------------------------------------
    std::cout << "Test 1: Cold Start / IDR Initial State...\n";
    assert(fsm.get_active_write_slot() == 0);
    assert(fsm.get_locked_ref_slot() == -1);
    assert(fsm.get_write_slot_base_addr() == DPB_SLOT_BASE_ADDR[0]);
    std::cout << "  [PASS] Cold start targets Slot 0, ref slot unlocked (-1).\n";

    // -------------------------------------------------------------
    // Test 2: Frame 0 Completion (IDR)
    // -------------------------------------------------------------
    std::cout << "Test 2: Frame 0 Completion (IDR)...\n";
    DpbFaultCode err = fsm.on_frame_deblock_completed(0, true);
    assert(err == DPB_FAULT_NONE);
    assert(fsm.get_locked_ref_slot() == 0); // Slot 0 is now locked reference for next P-slice
    assert(fsm.get_active_write_slot() != 0); // Write slot advanced to Slot 1 or 2
    int write_slot_f1 = fsm.get_active_write_slot();
    std::cout << "  [PASS] Frame 0 completed. Ref locked to Slot 0, next write target = Slot "
              << write_slot_f1 << ".\n";

    // -------------------------------------------------------------
    // Test 3: VSYNC Display Boundary Transition
    // -------------------------------------------------------------
    std::cout << "Test 3: VSYNC Display Transition...\n";
    bool repeat = false;
    fsm.on_vsync_boundary(repeat);
    assert(!repeat);
    assert(fsm.get_active_display_slot() == 0); // Display now scanning out Slot 0
    std::cout << "  [PASS] Display advanced to Slot 0 (Frame 0). No repeat.\n";

    // -------------------------------------------------------------
    // Test 4: Frame 1 Completion (P-slice)
    // -------------------------------------------------------------
    std::cout << "Test 4: Frame 1 Completion (P-slice)...\n";
    err = fsm.on_frame_deblock_completed(1, false);
    assert(err == DPB_FAULT_NONE);
    assert(fsm.get_locked_ref_slot() == write_slot_f1); // Slot 1 is now locked reference
    int write_slot_f2 = fsm.get_active_write_slot();
    // Hazard rule check: write slot must not be ref slot and must not be display slot!
    assert(write_slot_f2 != fsm.get_locked_ref_slot());
    assert(write_slot_f2 != fsm.get_active_display_slot());
    std::cout << "  [PASS] Frame 1 completed. Ref locked to Slot " << write_slot_f1
              << ", next write target = Slot " << write_slot_f2 << ".\n";

    // -------------------------------------------------------------
    // Test 5: VSYNC Display Transition to Frame 1
    // -------------------------------------------------------------
    std::cout << "Test 5: VSYNC Display Transition to Frame 1...\n";
    fsm.on_vsync_boundary(repeat);
    assert(!repeat);
    assert(fsm.get_active_display_slot() == write_slot_f1);
    std::cout << "  [PASS] Display advanced to Slot " << write_slot_f1 << ".\n";

    // -------------------------------------------------------------
    // Test 6: Frame 2 Completion & Rotation Wrap
    // -------------------------------------------------------------
    std::cout << "Test 6: Frame 2 Completion and Slot Wrap...\n";
    err = fsm.on_frame_deblock_completed(2, false);
    assert(err == DPB_FAULT_NONE);
    assert(fsm.get_locked_ref_slot() == write_slot_f2);
    int write_slot_f3 = fsm.get_active_write_slot();
    assert(write_slot_f3 != fsm.get_locked_ref_slot());
    assert(write_slot_f3 != fsm.get_active_display_slot());

    // Advance display to frame 2
    fsm.on_vsync_boundary(repeat);
    assert(!repeat);
    assert(fsm.get_active_display_slot() == write_slot_f2);
    std::cout << "  [PASS] Full 3-slot rotation verified cleanly. Write slot = " << write_slot_f3 << ".\n";

    // -------------------------------------------------------------
    // Test 7: Adversarial Hazard Injection (§6.3)
    // -------------------------------------------------------------
    std::cout << "\n-------------------------------------------------------\n";
    std::cout << "Adversarial Hazard Injection Tests...\n";
    std::cout << "-------------------------------------------------------\n";

    // Attempt to write to currently locked reference slot
    int locked_ref = fsm.get_locked_ref_slot();
    std::cout << "Injecting write to locked reference Slot " << locked_ref << "...\n";
    DpbFaultCode hazard1 = fsm.inject_hazard_write(locked_ref);
    assert(hazard1 == DPB_FAULT_SLOT_HAZARD);
    std::cout << "  [PASS] FSM successfully blocked write and flagged DPB_FAULT_SLOT_HAZARD (1)!\n";

    // Attempt to write to active display slot
    int active_disp = fsm.get_active_display_slot();
    std::cout << "Injecting write to active display Slot " << active_disp << "...\n";
    DpbFaultCode hazard2 = fsm.inject_hazard_write(active_disp);
    assert(hazard2 == DPB_FAULT_SLOT_HAZARD);
    std::cout << "  [PASS] FSM successfully blocked write and flagged DPB_FAULT_SLOT_HAZARD (1)!\n";

    // Graceful frame repeat on display underrun (no new frame completed)
    std::cout << "Testing Graceful Frame Repeat on VSYNC...\n";
    fsm.on_vsync_boundary(repeat);
    // Since no new frame was completed, repeat should be asserted true
    assert(repeat == true);
    std::cout << "  [PASS] Graceful Frame Repeat asserted on missed frame deadline (§7.2).\n";

    std::cout << "\n=======================================================\n";
    std::cout << "GATE B DPB SLOT ROTATION FSM VERIFICATION: ALL PASSED!\n";
    std::cout << "=======================================================\n";
    return 0;
}
