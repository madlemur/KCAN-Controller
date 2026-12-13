/*
 * KCAN Controller CAN control sequence and joystick state.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "kcan/protocol.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace kcan {

struct SequenceTracker {
    std::uint16_t last_sequence = 0;
    bool initialized = false;

    /// Accepts the first sequence or one 1..32767 steps ahead modulo 65536.
    /// Accepted sequences replace the previous value; duplicates and older
    /// or half-range-ambiguous sequences are rejected.
    bool accept(std::uint16_t sequence) {
        if (!initialized) {
            last_sequence = sequence;
            initialized = true;
            return true;
        }

        const std::uint16_t distance =
            static_cast<std::uint16_t>(sequence - last_sequence);
        if (distance == 0 || distance >= 0x8000) {
            return false;
        }
        last_sequence = sequence;
        return true;
    }
};

class ControlBridge {
public:
    /// Returns the kRPC setter name for a vessel control ID, or nullptr.
    static const char* button_setter(std::uint8_t control_id);

    /// Encodes a boolean setter call for a supported button into call.
    /// Uses the stored control ID without checking that it is nonzero.
    bool make_button_call(const ButtonEvent& event,
                          std::vector<std::uint8_t>& call) const;
    /// Encodes an action-group toggle, irrespective of the event's button state.
    /// Does not check group availability or validate the stored control ID.
    bool make_action_group_call(const ActionGroupEvent& event,
                                std::vector<std::uint8_t>& call) const;
    /// Replaces calls with three axis setters for a rotation or translation joystick.
    /// Clears calls and returns false for an unsupported joystick; axes are not validated.
    bool make_joystick_calls(
        Joystick joystick, float x, float y, float z,
        std::vector<std::vector<std::uint8_t>>& calls) const;

    /// Clears sequence and joystick state, control ID, and extended-group availability.
    void reset() {
        button_sequences = {};
        action_group_sequences = {};
        joystick_sequences = {};
        joystick_last_update_ms = {};
        joystick_input_active = {};
        control_object_id = 0;
        extended_action_groups_available = false;
    }

    /// Accepts and records a newer sequence for an in-range button ID.
    bool accept_button(std::uint16_t button_id,
                       std::uint16_t sequence) {
        if (button_id >= button_sequences.size()) {
            return false;
        }
        return button_sequences[button_id].accept(sequence);
    }

    /// Accepts and records a newer sequence for an in-range action-group ID.
    bool accept_action_group(std::uint16_t group_id,
                             std::uint16_t sequence) {
        if (group_id >= action_group_sequences.size()) {
            return false;
        }
        return action_group_sequences[group_id].accept(sequence);
    }

    /// Accepts and records a newer sequence for a supported joystick.
    bool accept_joystick(Joystick joystick,
                         std::uint16_t sequence) {
        const std::size_t index =
            static_cast<std::size_t>(joystick);
        if (index >= joystick_sequences.size()) {
            return false;
        }
        return joystick_sequences[index].accept(sequence);
    }

    /// Records joystick time and whether any axis is nonzero; ignores invalid IDs.
    void record_joystick(Joystick joystick,
                         std::uint32_t now_ms,
                         float x, float y, float z) {
        const std::size_t index =
            static_cast<std::size_t>(joystick);
        if (index >= joystick_sequences.size()) {
            return;
        }
        joystick_last_update_ms[index] = now_ms;
        joystick_input_active[index] =
            x != 0.0f || y != 0.0f || z != 0.0f;
    }

    /// Reports whether an active joystick has reached its timeout.
    /// Uses unsigned elapsed-time arithmetic so the millisecond counter may wrap.
    bool joystick_is_stale(std::size_t index,
                           std::uint32_t now_ms,
                           std::uint32_t timeout_ms) const {
        return index < joystick_input_active.size() &&
               joystick_input_active[index] &&
               now_ms - joystick_last_update_ms[index] >= timeout_ms;
    }

    /// Marks an in-range joystick inactive after its axes have been cleared.
    void mark_joystick_cleared(std::size_t index) {
        if (index < joystick_input_active.size()) {
            joystick_input_active[index] = false;
        }
    }

    /// Restarts the stale timeout after a failed clear without marking input inactive.
    void mark_joystick_update_failed(std::size_t index,
                                     std::uint32_t now_ms) {
        if (index < joystick_last_update_ms.size()) {
            joystick_last_update_ms[index] = now_ms;
        }
    }

    std::array<SequenceTracker, 16> button_sequences{};
    std::array<SequenceTracker, 251> action_group_sequences{};
    std::array<SequenceTracker, 2> joystick_sequences{};
    std::array<std::uint32_t, 2> joystick_last_update_ms{};
    std::array<bool, 2> joystick_input_active{};
    std::uint64_t control_object_id = 0;
    bool extended_action_groups_available = false;
};

}  // namespace kcan
