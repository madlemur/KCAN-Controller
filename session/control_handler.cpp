/*
 * KCAN Controller session control event handling implementation.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "session/control_handler.h"

#include "can_controller.h"
#include "session/vessel_session.h"

#include <cstdio>

namespace kcan {

void apply_control_event(VesselSession& session,
                         const ::CanControlEvent& event,
                         RpcCallSender send_calls) {
    ControlBridge& control = session.control_bridge;
    if (!session.is_flight_scene() || control.control_object_id == 0) {
        std::printf("Ignoring CAN control without an active Flight control\n");
        return;
    }

    if (event.type == ::CanControlEventType::Button) {
        const ButtonEvent& button = event.payload.button;
        if (button.button_id >= control.button_sequences.size()) {
            std::printf("Unsupported vessel control ID %u\n",
                        static_cast<unsigned>(button.button_id));
            return;
        }
        if (!control.accept_button(button.button_id, button.sequence)) {
            return;
        }
        if (button.button_id ==
                static_cast<std::uint8_t>(VesselControl::Parachutes) &&
            button.state == ButtonState::Released) {
            return;
        }

        std::vector<std::uint8_t> call;
        if (!control.make_button_call(button, call) ||
            send_calls == nullptr || !send_calls({call})) {
            std::printf("Failed to apply vessel control ID %u\n",
                        static_cast<unsigned>(button.button_id));
        }
        return;
    }

    if (event.type == ::CanControlEventType::ActionGroup) {
        const ActionGroupEvent& action_group = event.payload.action_group;
        if (action_group.group_id >= control.action_group_sequences.size()) {
            std::printf("Invalid action group ID %u\n",
                        static_cast<unsigned>(action_group.group_id));
            return;
        }
        if (!control.accept_action_group(
                action_group.group_id, action_group.sequence)) {
            return;
        }
        if (action_group.state != ButtonState::Pressed) {
            return;
        }
        if (action_group.group_id > 9 &&
            !control.extended_action_groups_available) {
            std::printf(
                "Action group %u requires Extended Action Groups\n",
                static_cast<unsigned>(action_group.group_id));
            return;
        }

        std::vector<std::uint8_t> call;
        if (!control.make_action_group_call(action_group, call) ||
            send_calls == nullptr || !send_calls({call})) {
            std::printf("Failed to toggle action group %u\n",
                        static_cast<unsigned>(action_group.group_id));
        }
    }
}

void apply_joystick_event(VesselSession& session,
                          const JoystickEvent& event,
                          std::uint32_t now_ms,
                          RpcCallSender send_calls) {
    ControlBridge& control = session.control_bridge;
    if (!session.is_flight_scene() || control.control_object_id == 0) {
        return;
    }
    if (!control.accept_joystick(event.joystick, event.sequence)) {
        return;
    }
    std::vector<std::vector<std::uint8_t>> calls;
    if (!control.make_joystick_calls(
            event.joystick, event.x, event.y, event.z, calls) ||
        send_calls == nullptr || !send_calls(calls)) {
        std::printf("Failed to apply %s joystick axes\n",
                    event.joystick == Joystick::Rotation
                        ? "rotation"
                        : "translation");
        return;
    }
    control.record_joystick(
        event.joystick, now_ms, event.x, event.y, event.z);
}

void clear_stale_joystick_axes(VesselSession& session,
                               std::uint32_t now_ms,
                               std::uint32_t timeout_ms,
                               RpcCallSender send_calls) {
    ControlBridge& control = session.control_bridge;
    if (!session.is_flight_scene() || control.control_object_id == 0) {
        return;
    }

    for (std::size_t index = 0;
         index < control.joystick_input_active.size();
         ++index) {
        if (!control.joystick_is_stale(index, now_ms, timeout_ms)) {
            continue;
        }
        const Joystick joystick = static_cast<Joystick>(index);
        std::vector<std::vector<std::uint8_t>> calls;
        if (control.make_joystick_calls(
                joystick, 0.0f, 0.0f, 0.0f, calls) &&
            send_calls != nullptr && send_calls(calls)) {
            control.mark_joystick_cleared(index);
        } else {
            control.mark_joystick_update_failed(index, now_ms);
            std::printf("Failed to clear stale joystick axes\n");
        }
    }
}

}  // namespace kcan
