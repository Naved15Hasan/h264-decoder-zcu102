#include "dpb_fsm.h"

DpbSlotFsm::DpbSlotFsm() {
    reset();
}

void DpbSlotFsm::reset() {
    for (int i = 0; i < 3; i++) {
        slots_[i].role = SLOT_ROLE_FREE;
        slots_[i].frame_num = 0;
        slots_[i].is_idr = false;
        slots_[i].valid = false;
    }

    // Cold-Start IDR initialization (§6.3)
    // Frame 0 writes to Slot 0.
    // No locked reference exists (IDR needs no reference).
    // No active display slot exists yet.
    current_write_slot_   = 0;
    current_ref_slot_     = -1;
    current_display_slot_ = -1;
    next_display_slot_    = -1;
    new_display_frame_available_ = false;

    slots_[0].role = SLOT_ROLE_ACTIVE_WRITE;
    slots_[0].valid = true;
}

bool DpbSlotFsm::is_slot_safe_for_write(int slot_id) const {
    if (slot_id < 0 || slot_id >= 3) return false;
    // Hazard rule (§6.3): Must never be selected as write target while locked for ref or display
    if (slot_id == current_ref_slot_) return false;
    if (slot_id == current_display_slot_) return false;
    return true;
}

bool DpbSlotFsm::reassign_write_slot_if_unsafe() {
    if (is_slot_safe_for_write(current_write_slot_)) {
        return true;
    }
    int base = (current_write_slot_ >= 0 && current_write_slot_ < 3) ? current_write_slot_ : 0;
    for (int offset = 1; offset <= 3; offset++) {
        int s = (base + offset) % 3;
        if (is_slot_safe_for_write(s)) {
            current_write_slot_ = s;
            slots_[s].role = SLOT_ROLE_ACTIVE_WRITE;
            return true;
        }
    }
    return false;
}

DpbFaultCode DpbSlotFsm::on_frame_deblock_completed(uint32_t frame_num, bool is_idr) {
    if (current_write_slot_ < 0 || current_write_slot_ >= 3) {
        return DPB_FAULT_SLOT_HAZARD;
    }

    int completed_slot = current_write_slot_;
    slots_[completed_slot].frame_num = frame_num;
    slots_[completed_slot].is_idr    = is_idr;
    slots_[completed_slot].valid     = true;

    // Role rotation (§6.3):
    // 1. The just-completed write slot becomes the new locked reference
    current_ref_slot_ = completed_slot;
    slots_[completed_slot].role = SLOT_ROLE_LOCKED_REF;

    // 2. It also becomes eligible for display at the next VSYNC boundary
    next_display_slot_ = completed_slot;
    new_display_frame_available_ = true;

    // 3. Find next safe write slot S in {0, 1, 2} such that S != ref_slot && S != display_slot
    // Advance cyclically from completed_slot: (completed_slot + offset) % 3 to cycle through all 3 slots
    int candidate_slot = -1;
    for (int offset = 1; offset <= 3; offset++) {
        int s = (completed_slot + offset) % 3;
        if (s != current_ref_slot_ && s != current_display_slot_) {
            candidate_slot = s;
            break;
        }
    }

    if (candidate_slot < 0) {
        return DPB_FAULT_SLOT_HAZARD;
    }

    current_write_slot_ = candidate_slot;
    slots_[current_write_slot_].role = SLOT_ROLE_ACTIVE_WRITE;
    return DPB_FAULT_NONE;
}

void DpbSlotFsm::on_vsync_boundary(bool& frame_repeat) {
    if (new_display_frame_available_) {
        // Advance to newly decoded frame at vertical blanking boundary
        current_display_slot_ = next_display_slot_;
        slots_[current_display_slot_].role = SLOT_ROLE_ACTIVE_DISPLAY;
        new_display_frame_available_ = false;
        frame_repeat = false;
    } else {
        // No new completed frame ready at VSYNC -> Graceful Frame Repeat (§7.2)
        frame_repeat = true;
    }
}

DpbFaultCode DpbSlotFsm::inject_hazard_write(int target_slot) {
    if (!is_slot_safe_for_write(target_slot)) {
        return DPB_FAULT_SLOT_HAZARD;
    }
    current_write_slot_ = target_slot;
    slots_[target_slot].role = SLOT_ROLE_ACTIVE_WRITE;
    return DPB_FAULT_NONE;
}
