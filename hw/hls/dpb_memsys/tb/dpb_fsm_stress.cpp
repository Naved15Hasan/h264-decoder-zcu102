#include <iostream>
#include <iomanip>
#include <cassert>
#include <cstdlib>
#include <vector>
#include <deque>
#include <climits>
#include <sstream>
#include "../src/dpb_fsm.h"

// ============================================================================
// STRESS TEST: DPB FSM & INVARIANTS
// ============================================================================

static int g_assert_passed = 0;
static int g_assert_failed = 0;

#define CHALLENGE_ASSERT(cond, msg) \
    do { \
        if (!(cond)) { \
            std::cerr << "\033[31m[CHALLENGE FAIL] " << msg \
                      << " (" << __FILE__ << ":" << __LINE__ << ")\033[0m\n"; \
            g_assert_failed++; \
        } else { \
            g_assert_passed++; \
        } \
    } while(0)

// ============================================================================
// CHALLENGE 1: Triple-Buffer Slot Rotation Invariants Across 30 Frames
// Strict Disjointness Verification: W(t) ∩ R(t) = ∅, W(t) ∩ D(t) = ∅, R(t) ∩ D(t) = ∅
// during steady-state 3-way concurrent pipelining.
// ============================================================================
void challenge_1_steady_state_disjointness() {
    std::cout << "\n=======================================================\n"
              << "CHALLENGE 1: Triple-Buffer 3-Way Concurrent Disjointness\n"
              << "=======================================================\n";

    DpbSlotFsm fsm;
    fsm.reset();

    // In steady-state 3-way pipelining:
    // Frame N is being written to W(t)
    // Frame N-1 is locked as Reference R(t)
    // Frame N-2 is actively being scanned to Display D(t)
    // All three slots must be strictly disjoint:
    // W(t) != R(t), W(t) != D(t), R(t) != D(t)

    // Cold start progression:
    // Step 0: IDR Frame 0 decode starts
    CHALLENGE_ASSERT(fsm.get_active_write_slot() == 0, "Cold start W = 0");
    CHALLENGE_ASSERT(fsm.get_locked_ref_slot() == -1, "Cold start R = -1");
    CHALLENGE_ASSERT(fsm.get_active_display_slot() == -1, "Cold start D = -1");

    // Frame 0 decode completes
    DpbFaultCode err = fsm.on_frame_deblock_completed(0, true);
    CHALLENGE_ASSERT(err == DPB_FAULT_NONE, "Frame 0 deblock ok");
    CHALLENGE_ASSERT(fsm.get_locked_ref_slot() == 0, "Post-F0 Ref = 0");
    CHALLENGE_ASSERT(fsm.get_active_write_slot() == 1, "Post-F0 Next Write = 1");

    // VSYNC 0 boundary: Frame 0 begins display
    bool repeat = false;
    fsm.on_vsync_boundary(repeat);
    CHALLENGE_ASSERT(!repeat, "VSYNC 0 no repeat");
    CHALLENGE_ASSERT(fsm.get_active_display_slot() == 0, "Disp 0 active on Slot 0");
    fsm.set_active_display_slot(0);

    // Frame 1 decode starts: W = 1, R = 0, D = 0 (2-way overlap: W={1}, R=D={0})
    CHALLENGE_ASSERT(fsm.get_active_write_slot() == 1, "F1 W = 1");
    CHALLENGE_ASSERT(fsm.get_locked_ref_slot() == 0, "F1 R = 0");
    CHALLENGE_ASSERT(fsm.get_active_display_slot() == 0, "F1 D = 0");
    CHALLENGE_ASSERT(fsm.get_active_write_slot() != fsm.get_locked_ref_slot(), "F1 W != R");
    CHALLENGE_ASSERT(fsm.get_active_write_slot() != fsm.get_active_display_slot(), "F1 W != D");

    // Frame 1 decode completes
    err = fsm.on_frame_deblock_completed(1, false);
    CHALLENGE_ASSERT(err == DPB_FAULT_NONE, "Frame 1 deblock ok");
    CHALLENGE_ASSERT(fsm.get_locked_ref_slot() == 1, "Post-F1 Ref = 1");
    // Write slot for Frame 2 must avoid R(1) and D(0) -> MUST BE SLOT 2!
    CHALLENGE_ASSERT(fsm.get_active_write_slot() == 2, "Post-F1 Write = 2");

    // Now, before VSYNC 1 arrives, Frame 0 is STILL actively displaying on Slot 0!
    // At this moment:
    // Write-back is starting on Frame 2 (Slot 2)
    // Reference is Frame 1 (Slot 1)
    // Display is Frame 0 (Slot 0)
    int w = fsm.get_active_write_slot();
    int r = fsm.get_locked_ref_slot();
    int d = fsm.get_active_display_slot();

    CHALLENGE_ASSERT(w == 2, "3-way concurrent W = 2");
    CHALLENGE_ASSERT(r == 1, "3-way concurrent R = 1");
    CHALLENGE_ASSERT(d == 0, "3-way concurrent D = 0");
    CHALLENGE_ASSERT(w != r, "3-way disjoint W != R");
    CHALLENGE_ASSERT(w != d, "3-way disjoint W != D");
    CHALLENGE_ASSERT(r != d, "3-way disjoint R != D");
    std::cout << "  [PASS] Initial 3-way concurrent state verified: W=" << w 
              << ", R=" << r << ", D=" << d << " (Pairwise Disjoint!)\n";

    // Now loop across all 30 frames maintaining 3-way concurrent pipelining
    std::cout << "  Tracing 30 frames under continuous 3-way concurrent pipeline...\n";
    for (uint32_t f = 2; f < 30; f++) {
        // Frame f is being written to W = f % 3
        // Frame f-1 is R = (f-1) % 3
        // Frame f-2 is D = (f-2) % 3
        int expected_w = f % 3;
        int expected_r = (f - 1) % 3;
        int expected_d = (f - 2) % 3;

        w = fsm.get_active_write_slot();
        r = fsm.get_locked_ref_slot();
        d = fsm.get_active_display_slot();

        CHALLENGE_ASSERT(w == expected_w, "Frame " + std::to_string(f) + " W == expected");
        CHALLENGE_ASSERT(r == expected_r, "Frame " + std::to_string(f) + " R == expected");
        CHALLENGE_ASSERT(d == expected_d, "Frame " + std::to_string(f) + " D == expected");

        // PAIRWISE DISJOINTNESS CHECK
        CHALLENGE_ASSERT(w != r, "Invariant W(t) != R(t) on Frame " + std::to_string(f));
        CHALLENGE_ASSERT(w != d, "Invariant W(t) != D(t) on Frame " + std::to_string(f));
        CHALLENGE_ASSERT(r != d, "Invariant R(t) != D(t) on Frame " + std::to_string(f));

        // Advance display: VSYNC boundary consumes Frame f-1
        fsm.on_vsync_boundary(repeat);
        CHALLENGE_ASSERT(!repeat, "VSYNC boundary for Frame " + std::to_string(f-1));
        CHALLENGE_ASSERT(fsm.get_active_display_slot() == expected_r, "Display advanced to Frame f-1");
        fsm.set_active_display_slot(expected_r);

        // Frame f finishes deblocking
        err = fsm.on_frame_deblock_completed(f, false);
        CHALLENGE_ASSERT(err == DPB_FAULT_NONE, "Deblock complete Frame " + std::to_string(f));
    }
    std::cout << "  [PASS] 30 frames verified with strict pairwise disjointness across all cycles.\n";
}

// ============================================================================
// CHALLENGE 2: Modulo-3 Slot Wrap-Around & 10 Full Rotation Cycles
// ============================================================================
void challenge_2_modulo3_wrap_around() {
    std::cout << "\n=======================================================\n"
              << "CHALLENGE 2: Modulo-3 Slot Wrap-Around (10 Full Cycles / 30 Frames)\n"
              << "=======================================================\n";

    DpbSlotFsm fsm;
    fsm.reset();

    std::vector<int> write_sequence;
    std::vector<int> ref_sequence;
    std::vector<int> disp_sequence;

    for (uint32_t f = 0; f < 30; f++) {
        write_sequence.push_back(fsm.get_active_write_slot());

        DpbFaultCode err = fsm.on_frame_deblock_completed(f, f == 0);
        CHALLENGE_ASSERT(err == DPB_FAULT_NONE, "Frame deblock completed");
        ref_sequence.push_back(fsm.get_locked_ref_slot());

        bool repeat = false;
        fsm.on_vsync_boundary(repeat);
        fsm.set_active_display_slot(fsm.get_locked_ref_slot());
        disp_sequence.push_back(fsm.get_active_display_slot());
    }

    CHALLENGE_ASSERT(write_sequence.size() == 30, "30 frames tracked");

    // Verify 10 complete modulo-3 cycles: 0 -> 1 -> 2 -> 0 -> 1 -> 2 ...
    int cycle_count = 0;
    for (int cycle = 0; cycle < 10; cycle++) {
        int idx = cycle * 3;
        bool cycle_match = (write_sequence[idx] == 0 &&
                            write_sequence[idx + 1] == 1 &&
                            write_sequence[idx + 2] == 2);
        CHALLENGE_ASSERT(cycle_match, "Modulo-3 Cycle " + std::to_string(cycle) + " strictly [0, 1, 2]");
        if (cycle_match) cycle_count++;
    }

    CHALLENGE_ASSERT(cycle_count == 10, "Exactly 10 complete 3-slot rotation cycles");
    std::cout << "  [PASS] Verified exactly " << cycle_count << " full modulo-3 rotation cycles without drift or stall.\n";

    // Verify slot distribution uniformity: each slot written exactly 10 times
    int slot_write_count[3] = {0};
    for (int s : write_sequence) slot_write_count[s]++;

    CHALLENGE_ASSERT(slot_write_count[0] == 10, "Slot 0 written exactly 10 times");
    CHALLENGE_ASSERT(slot_write_count[1] == 10, "Slot 1 written exactly 10 times");
    CHALLENGE_ASSERT(slot_write_count[2] == 10, "Slot 2 written exactly 10 times");
    std::cout << "  [PASS] Perfect slot uniformity: Slot 0: " << slot_write_count[0]
              << ", Slot 1: " << slot_write_count[1]
              << ", Slot 2: " << slot_write_count[2] << " (No starvation!)\n";
}

// ============================================================================
// CHALLENGE 3: Active Display Slot Feedback & Protection Against Overwrite
// ============================================================================
void challenge_3_display_slot_protection() {
    std::cout << "\n=======================================================\n"
              << "CHALLENGE 3: Active Display Slot Feedback & Overwrite Protection\n"
              << "=======================================================\n";

    DpbSlotFsm fsm;
    fsm.reset();

    // Decode Frame 0 to Slot 0
    fsm.on_frame_deblock_completed(0, true);
    // VSYNC latches Slot 0 as active display
    bool repeat = false;
    fsm.on_vsync_boundary(repeat);
    fsm.set_active_display_slot(0);

    CHALLENGE_ASSERT(fsm.get_active_display_slot() == 0, "Display slot is 0");
    CHALLENGE_ASSERT(fsm.get_slot_state(0).role == SLOT_ROLE_ACTIVE_DISPLAY, 
                     "Slot 0 marked as SLOT_ROLE_ACTIVE_DISPLAY");

    // Write-back engine starts Frame 1 into Slot 1
    CHALLENGE_ASSERT(fsm.get_active_write_slot() == 1, "Write slot is 1");
    // Verify slot 0 is NOT safe for write while displaying
    CHALLENGE_ASSERT(!fsm.is_slot_safe_for_write(0), "Slot 0 rejected by is_slot_safe_for_write");

    // Frame 1 completes
    fsm.on_frame_deblock_completed(1, false);
    // Write slot advances to Slot 2
    CHALLENGE_ASSERT(fsm.get_active_write_slot() == 2, "Write slot is 2");
    // Frame 0 is STILL displaying!
    CHALLENGE_ASSERT(fsm.get_active_display_slot() == 0, "Display slot is STILL 0");
    CHALLENGE_ASSERT(!fsm.is_slot_safe_for_write(0), "Slot 0 STILL protected");

    // Frame 2 completes while Frame 0 is STILL displaying!
    fsm.on_frame_deblock_completed(2, false);
    // Ref is now 2. Display is 0. Next write candidate MUST BE 1!
    CHALLENGE_ASSERT(fsm.get_active_write_slot() == 1, "Write slot wraps to 1 (avoids 0 and 2)");
    CHALLENGE_ASSERT(fsm.get_active_write_slot() != 0, "Write slot strictly avoided active display slot 0");

    // Rapid burst: decode 20 frames while Slot 0 remains locked as display!
    std::cout << "  Stress-testing 20 rapid frames while Slot 0 display is pinned...\n";
    for (int i = 3; i < 23; i++) {
        fsm.on_frame_deblock_completed(i, false);
        int cur_w = fsm.get_active_write_slot();
        CHALLENGE_ASSERT(cur_w != 0, "Burst Frame " + std::to_string(i) + " NEVER touched Slot 0");
        CHALLENGE_ASSERT(cur_w == 1 || cur_w == 2, "Burst Frame toggles strictly between Slot 1 and Slot 2");
    }
    std::cout << "  [PASS] Active display slot 0 completely immune to write-back clobbering across 20 frames!\n";

    // Now release Slot 0 by setting active display slot to 1
    fsm.set_active_display_slot(1);
    CHALLENGE_ASSERT(fsm.get_active_display_slot() == 1, "Display slot updated to 1");
    // Slot 0 is no longer display, and current ref is either 1 or 2
    // Decode another frame: Slot 0 should now be eligible for write!
    fsm.on_frame_deblock_completed(100, false);
    int new_w = fsm.get_active_write_slot();
    std::cout << "  After display moved to 1, next write slot is: " << new_w << "\n";
    CHALLENGE_ASSERT(new_w != 1, "Write slot avoids new display slot 1");
    std::cout << "  [PASS] Display slot switch successfully released Slot 0 and protected Slot 1.\n";
}

// ============================================================================
// CHALLENGE 4: Extreme Corner Cases (VSYNC Jitter, Rapid Bursts, Hazards)
// ============================================================================
void challenge_4_corner_cases() {
    std::cout << "\n=======================================================\n"
              << "CHALLENGE 4: Adversarial Corner Cases (VSYNC Jitter, Hazards, Reset)\n"
              << "=======================================================\n";

    DpbSlotFsm fsm;

    // 4A. Jitter: VSYNC arriving with wild random patterns (0 to 10 VSYNCs per frame)
    std::cout << "Subtest 4A: Random VSYNC Jitter (1,000 frames with 0..10 VSYNCs each)...\n";
    fsm.reset();
    srand(42);

    for (uint32_t f = 0; f < 1000; f++) {
        int vsyncs = rand() % 11;
        for (int v = 0; v < vsyncs; v++) {
            bool rep = false;
            fsm.on_vsync_boundary(rep);
            if (fsm.get_active_display_slot() >= 0) {
                fsm.set_active_display_slot(fsm.get_active_display_slot());
            }
        }
        DpbFaultCode err = fsm.on_frame_deblock_completed(f, f == 0);
        CHALLENGE_ASSERT(err == DPB_FAULT_NONE, "Frame completed during jitter");

        int w = fsm.get_active_write_slot();
        int r = fsm.get_locked_ref_slot();
        int d = fsm.get_active_display_slot();
        CHALLENGE_ASSERT(w != r, "W != R under jitter");
        if (d >= 0) {
            CHALLENGE_ASSERT(w != d, "W != D under jitter");
        }
    }
    std::cout << "  [PASS] 1,000 frames under heavy VSYNC jitter survived with zero hazard faults.\n";

    // 4B. Direct Hazard Injections
    std::cout << "Subtest 4B: Exhaustive Hazard Injection across all valid/invalid slot IDs...\n";
    fsm.reset();
    fsm.on_frame_deblock_completed(0, true);
    bool rep = false;
    fsm.on_vsync_boundary(rep);
    fsm.set_active_display_slot(0);
    fsm.on_frame_deblock_completed(1, false);

    // Current state: W = 2, R = 1, D = 0
    CHALLENGE_ASSERT(fsm.get_active_write_slot() == 2, "W = 2");
    CHALLENGE_ASSERT(fsm.get_locked_ref_slot() == 1, "R = 1");
    CHALLENGE_ASSERT(fsm.get_active_display_slot() == 0, "D = 0");

    // Inject write to R (1) -> Must fail
    CHALLENGE_ASSERT(fsm.inject_hazard_write(1) == DPB_FAULT_SLOT_HAZARD, "Inject to R blocked");
    // Inject write to D (0) -> Must fail
    CHALLENGE_ASSERT(fsm.inject_hazard_write(0) == DPB_FAULT_SLOT_HAZARD, "Inject to D blocked");
    // Inject write to -1 -> Must fail
    CHALLENGE_ASSERT(fsm.inject_hazard_write(-1) == DPB_FAULT_SLOT_HAZARD, "Inject to -1 blocked");
    // Inject write to 3 -> Must fail
    CHALLENGE_ASSERT(fsm.inject_hazard_write(3) == DPB_FAULT_SLOT_HAZARD, "Inject to 3 blocked");
    // Inject write to W (2) -> Safe
    CHALLENGE_ASSERT(fsm.inject_hazard_write(2) == DPB_FAULT_NONE, "Inject to W permitted");
    std::cout << "  [PASS] All hazard injections correctly trapped.\n";

    // 4C. Reset Recovery Stress
    std::cout << "Subtest 4C: Mid-stream Reset Recovery (100 random resets)...\n";
    for (int trial = 0; trial < 100; trial++) {
        fsm.reset();
        int frames = (rand() % 15) + 1;
        for (int f = 0; f < frames; f++) {
            fsm.on_frame_deblock_completed(f, f == 0);
            bool r = false;
            fsm.on_vsync_boundary(r);
            fsm.set_active_display_slot(fsm.get_locked_ref_slot());
        }
        // Fire sudden reset
        fsm.reset();
        CHALLENGE_ASSERT(fsm.get_active_write_slot() == 0, "Post-reset W = 0");
        CHALLENGE_ASSERT(fsm.get_locked_ref_slot() == -1, "Post-reset R = -1");
        CHALLENGE_ASSERT(fsm.get_active_display_slot() == -1, "Post-reset D = -1");
        CHALLENGE_ASSERT(fsm.get_write_slot_base_addr() == 0x00000000, "Post-reset write base = 0");
        CHALLENGE_ASSERT(fsm.get_ref_slot_base_addr() == 0, "Post-reset ref base = 0");
        CHALLENGE_ASSERT(fsm.get_display_slot_base_addr() == 0, "Post-reset disp base = 0");
    }
    std::cout << "  [PASS] 100 random mid-stream resets returned cleanly to cold-start initial state.\n";
}

// ============================================================================
// MAIN RUNNER
// ============================================================================
int main() {
    std::cout << "\033[36m=======================================================\n"
              << "GATE 3 EMPIRICAL CHALLENGER TEST SUITE EXECUTION\n"
              << "=======================================================\033[0m\n";

    challenge_1_steady_state_disjointness();
    challenge_2_modulo3_wrap_around();
    challenge_3_display_slot_protection();
    challenge_4_corner_cases();

    std::cout << "\n=======================================================\n"
              << "CHALLENGE SUMMARY:\n"
              << "  Total assertions tested : " << (g_assert_passed + g_assert_failed) << "\n"
              << "  Passed assertions       : \033[32m" << g_assert_passed << "\033[0m\n"
              << "  Failed assertions       : " << (g_assert_failed > 0 ? "\033[31m" : "\033[32m")
              << g_assert_failed << "\033[0m\n"
              << "=======================================================\n";

    if (g_assert_failed == 0) {
        std::cout << "\033[32m>>> ALL GATE 3 EMPIRICAL CHALLENGES PASSED! <<<\033[0m\n\n";
        return 0;
    } else {
        std::cout << "\033[31m>>> GATE 3 CHALLENGE FAILURES DETECTED! <<<\033[0m\n\n";
        return 1;
    }
}
