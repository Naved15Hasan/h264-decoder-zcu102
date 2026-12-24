#ifndef DPB_FSM_H
#define DPB_FSM_H

#include "dpb_types.h"

class DpbSlotFsm {
public:
    DpbSlotFsm();

    // Reset to cold-start initial state
    void reset();

    // Query active slot IDs
    int get_active_write_slot() const { return current_write_slot_; }
    int get_locked_ref_slot() const   { return current_ref_slot_; }
    int get_active_display_slot() const { return current_display_slot_; }

    // Update active display slot from display scanout feedback
    void set_active_display_slot(int slot) {
        if (slot >= 0 && slot < 3) {
            current_display_slot_ = slot;
            slots_[slot].role = SLOT_ROLE_ACTIVE_DISPLAY;
            if (new_display_frame_available_ && next_display_slot_ == slot) {
                new_display_frame_available_ = false;
                next_display_slot_ = -1;
            }
        } else if (slot == -1) {
            current_display_slot_ = -1;
        }
    }

    // Query base memory address of active write slot
    uint32_t get_write_slot_base_addr() const {
        if (current_write_slot_ >= 0 && current_write_slot_ < 3) {
            return DPB_SLOT_BASE_ADDR[current_write_slot_];
        }
        return 0;
    }

    // Query base memory address of locked reference slot
    uint32_t get_ref_slot_base_addr() const {
        if (current_ref_slot_ >= 0 && current_ref_slot_ < 3) {
            return DPB_SLOT_BASE_ADDR[current_ref_slot_];
        }
        return 0;
    }

    // Query base memory address of active display slot
    uint32_t get_display_slot_base_addr() const {
        if (current_display_slot_ >= 0 && current_display_slot_ < 3) {
            return DPB_SLOT_BASE_ADDR[current_display_slot_];
        }
        return 0;
    }

    // Frame completion event (from Deblock Done token)
    DpbFaultCode on_frame_deblock_completed(uint32_t frame_num, bool is_idr);

    // Display VSYNC event (from VTC / display scan-out)
    void on_vsync_boundary(bool& frame_repeat);

    // Adversarial validation: check if a slot is safe to write
    bool is_slot_safe_for_write(int slot_id) const;

    // Re-pick write slot before first MB of a frame if display grabbed it at VSYNC
    bool reassign_write_slot_if_unsafe();

    // Direct hazard injection for verification
    DpbFaultCode inject_hazard_write(int target_slot);

    // Slot state accessor
    DpbSlotState get_slot_state(int slot_id) const {
        if (slot_id >= 0 && slot_id < 3) return slots_[slot_id];
        DpbSlotState invalid{};
        return invalid;
    }

private:
    DpbSlotState slots_[3];
    int current_write_slot_;
    int current_ref_slot_;
    int current_display_slot_;
    int next_display_slot_;
    bool new_display_frame_available_;
};

#endif // DPB_FSM_H
